// The firmware's start-up on a Linux host, headless (host_main.h): deluge_main() (deluge.cpp, which is built) in the
// same order, without what sets up the Deluge's hardware: the PIC, pins, SPI, the OLED's link, the codec's SSI, the
// encoders' interrupts, the external RAM's bus, the caches and USB. The timers are set up as main.c sets them up, on
// the host clock (host_time.h). The PIC's start-up handshake is answered by the serial ports module (serial_ports.h).
// The display is the firmware's own OLED, whose frames go to whatever is plugged into the PIC (nowhere if nothing is).
#include "host_main.h"
#include "codec_ring.h"
#include "engine_late.h"
#include "freeze_wait.h"
#include "host_realtime.h"
#include "host_stop.h"
#include "host_time.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "deluge.h"
#include "drivers/pic/pic.h"
#include "extern.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/ui.h"
#include "gui/ui_timer_manager.h"
#include "hid/display/oled.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_follow.h"
#include "hid/mic_velocity/mic_velocity.h"
#include "hid/led/pad_leds.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "model/sample/sample_recorder.h"
#include "playback/playback_handler.h"
#include "popup_display.h"
#include "ring_position.h"
#include "processing/engines/audio_engine.h"
#include "processing/stem_export/stem_export.h"
#include "serial_ports.h"
#include "scheduler_api.h"
#include "task_scheduler/task_scheduler.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/flash_storage.h"
#include "storage/storage_manager.h"
#include "util/functions.h"
#include "timers_interrupts/timers_interrupts.h"
#include <algorithm>
#include <chrono>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <malloc.h>
#include <string_view>
#include <sys/resource.h>
#include <ctime>
#include <utility>
extern "C" {
#include "deluge/drivers/mtu/mtu.h"
}

// deluge.cpp's, which it doesn't declare in a header.
void setupBlankSong();
void registerTasks();
extern bool sdRoutineLock;
extern "C" void init_crc_table();
extern TaskManager taskManager;
extern "C" void midiAndGateTimerGoneOff();
extern bool picSaysOLEDPresent;

namespace host_main {
namespace {
AudioRoutineTiming timing{};
double lastCallEnd = 0;    // the last audio routine call's end, hostSeconds(); 0: none yet
double lastCallEndFrozen = 0; // and how long freezes had waited in all (freeze_wait.h): no timing counts that
double lastCallEndCpu = 0; // and the firmware thread's CPU time then, threadCpuSeconds()
// The calling thread's CPU time, in seconds.
double threadCpuSeconds() {
	timespec now{};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}
// The first late moment (late_moment.h): what the kernel has counted for the calling thread, and the watch.
late_moment::Usage threadUsage() {
	rusage now{};
	getrusage(RUSAGE_THREAD, &now);
	return {.pageFaults = uint32_t(now.ru_minflt + now.ru_majflt),
	        .fromStorage = uint32_t(now.ru_majflt),
	        .preempted = uint32_t(now.ru_nivcsw)};
}
late_moment::Watch lateWatch{&threadUsage};
std::function<void()> lateNoticed;
double audioRoutineEndedAt = 0; // its last call's end by the scheduler's clock, which a test may simulate
bool hurried = false; // hurry()'s: slices of kHurriedSlice, not kSlice
std::atomic<uint64_t> routineNanoseconds{0}; // audioRoutineSeconds()'s, written only by the scheduler's thread
void (*hookBefore)() = nullptr;            // setAudioRoutineHooks()'s
void (*hookAfter)(double) = nullptr;
// The host clock (host_time.h) in seconds: on the UNO Q the ARM counter, read in user space, where a CLOCK_MONOTONIC
// read is a system call (two of them on every audio routine call, Dex r6a0eulo).
double hostSeconds() {
	return double(host_time::now()) / DELUGE_CLOCKS_PERf;
}
// main.c's MIDI and gate output timer interrupt: stop the timer and its interrupt, clear the compare match, then send
// what's due (midiAndGateTimerGoneOff(), which arms the timer again for what's still to come).
void midiAndGateOutputTimerInterrupt(uint32_t /*intSense*/) {
	disableTimer(TIMER_MIDI_GATE_OUTPUT);
	R_INTC_Disable(INTC_ID_TGIA[TIMER_MIDI_GATE_OUTPUT]);
	timerClearCompareMatchTGRA(TIMER_MIDI_GATE_OUTPUT);
	midiAndGateTimerGoneOff();
}
// Every freed block goes back to the C library's heap at once. Otherwise glibc sets small ones aside (its fastbins), and
// joins all of them to their neighbors in one go when a big block is next freed or asked for, on whichever thread does
// so. After a share sync of a card of 1900 files that was the longest gap between two audio calls of a whole start, 0.3 to
// 0.6 ms on a PC (Dex 1uctup8s).
void freeInSmallPieces() {
	mallopt(M_MXFAST, 0);
}
// The timers, as main.c sets them up before deluge_main(), on the host clock (host_time.h).
void setUpTimers() {
	setupTimerWithInterruptHandler(TIMER_MIDI_GATE_OUTPUT, 64, midiAndGateOutputTimerInterrupt, 5);
	setupRunningClock(TIMER_SYSTEM_SLOW, 1024);
	setupRunningClock(TIMER_SYSTEM_FAST, 64);
	setupRunningClock(TIMER_SYSTEM_SUPERFAST, 1);
}
// The audio routine as the scheduler runs it, timed, then the engine-late counters collected: the scheduler's task,
// and routineWithClusterLoading()'s runTask(), call this in its place.
void timedAudioRoutineTask() {
	// The routine can be entered again from inside itself (an allocation in a render reaching
	// routineWithClusterLoading()): only the outermost call is timed, or the inner one would count the outer one's
	// render so far as a gap, and the call twice.
	static int depth = 0;
	if (depth > 0) {
		AudioEngine::routine_task();
		engine_late::collect();
		return;
	}
	depth++;
	if (hookBefore != nullptr) {
		hookBefore();
	}
	const double frozen = freeze_wait::secondsWaited();
	const double start = hostSeconds();
	const double gap = start - lastCallEnd - (frozen - lastCallEndFrozen);
	if (lastCallEnd > 0 && gap > timing.longestGapSeconds) {
		timing.longestGapSeconds = gap;
		// Never more than the gap: the CPU clock is read a moment after the host clock at each end, and the two needn't
		// tick at quite the same rate (NTP slews the monotonic clock, not the CPU's), so a gap worked right through
		// could read as a few microseconds more CPU time than it lasted. Nor what a freeze's wait, left out of the gap,
		// spent on the CPU.
		timing.longestGapCpuSeconds = std::min(threadCpuSeconds() - lastCallEndCpu, gap);
	}
	AudioEngine::routine_task();
	const double end = hostSeconds();
	lastCallEndFrozen = freeze_wait::secondsWaited();
	const double took = std::max(end - start - (lastCallEndFrozen - frozen), 0.0);
	if (hookAfter != nullptr) {
		hookAfter(took);
	}
	timing.calls++;
	timing.seconds += took;
	timing.worstSeconds = std::max(timing.worstSeconds, took);
	// The CPU time is read at each call's end (one system call: a thread's CPU clock has no vDSO), the gap's only
	// when it is the period's longest so far.
	const double cpu = threadCpuSeconds();
	const double sinceLastCall = lastCallEnd > 0 ? std::max(gap, 0.0) : 0.0;
	const bool lateNow = lateWatch.called({.end = end,
	                                       .gap = sinceLastCall,
	                                       .took = took,
	                                       .onCpu = std::min(cpu - lastCallEndCpu, sinceLastCall + took),
	                                       .framesTaken = host_audio::framesTaken(),
	                                       .latePeriods = engine_late::periodsPlayedLate()});
	if (lateNow && lateNoticed) {
		lateNoticed();
	}
	lastCallEnd = end;
	lastCallEndCpu = cpu;
	audioRoutineEndedAt = getSystemTime();
	depth--;
	routineNanoseconds.fetch_add(uint64_t(took * 1e9), std::memory_order_relaxed);
	// The engine-late counters: its headroom, direness and culls as this call left them (engine_late.h).
	engine_late::collect();
}
// The scheduler's idle hook (TaskManager::idleHook, engine patch 0006): with nothing due, the firmware's thread sleeps
// until the next task is due or the audio routine's back-off (8 samples) is over, for at most kLongestIdle, instead of
// running the routine again at once. On the Deluge that rerun is free: the CPU has nothing else to do. Here it kept one
// of the UNO Q's cores busy all the time. The routine still runs again after its back-off, which keeps the ring it
// renders ahead into (and the codec's player plays, codec_ring.cpp) full (Dex 469ya8a6). The cap keeps the
// loop polling what no due time covers (conditional tasks, such as the card being ready) and bounds what a late
// wake-up costs: a quarter of an ALSA period (32 frames, 0.73 ms).
constexpr double kLongestIdle = 0.000180;
// An ordinary thread's sleep runs up to 50 us over (the kernel's default timer slack), a real-time one's doesn't, and
// the loop then wakes about twice as often for the same work (ADR 0009): a real-time sleep has the 50 us added.
constexpr double kTimerSlack = 0.000050;
// The scheduler's poll floor (TaskManager::pollFloor, engine patch 0012): no task but the audio routine polls more often
// than every half a millisecond. Upstream polls the cluster loader every 0.1 ms, SysEx every 0.2 ms and the ui routine
// after a 0.1 ms back-off, which is free on the Deluge, but here was most of the scheduler's passes, about 10 % of the
// firmware's thread in chooseBestTask() alone (Dex r6a0eulo). Half a millisecond is the shortest interval upstream gives
// any other task (usb MIDI in, the playback routine), so those keep their timing. The MIDI/gate timer
// (usb_midi_link.cpp) keeps its 0.5 ms target and 1 ms maximum; only its 0.2 ms back-off rises, a few microseconds
// on each call. The card reader chains the card's reads itself, 32 at most in flight; the loader finishes them and
// restarts a stopped chain, now up to 0.5 ms later than upstream's 0.1.
constexpr double kPollFloor = 0.0005;
void idleUntilNextTaskIsDue(double secondsUntilDue) {
	double const wait = std::min(secondsUntilDue, kLongestIdle);
	if (wait <= 0) {
		return;
	}
	host_realtime::aboutToSleep();
	double const slack = host_realtime::stats().realtime ? kTimerSlack : 0;
	timespec const sleep{.tv_sec = 0, .tv_nsec = long((wait + slack) * 1e9)};
	clock_nanosleep(CLOCK_MONOTONIC, 0, &sleep, nullptr);
}

// run()'s slices: the most one lasts.
constexpr double kSlice = 0.1;
/// When run()'s slice under way is to end, or the host's work in a wait was last done, by the scheduler's clock. No wait is
/// looked for outside run().
constexpr double kNotRunning = std::numeric_limits<double>::infinity();
double workDueFrom = kNotRunning;
std::function<void()> const* workInAWait = nullptr; ///< run()'s inAWait
int stopsTried = 0; ///< How often endTheWait() has asked a recording to end in this slice

/// Recordings given up keep their files, as far as they are written: as after a stop between two slices, when the engine
/// runs no more. Running on it would delete them.
void keepFilesOfAbortedRecordings() {
	for (SampleRecorder* recorder = AudioEngine::firstRecorder; recorder != nullptr; recorder = recorder->next) {
		if (recorder->status == RecorderStatus::ABORTED) {
			recorder->filePathCreated.clear(); // which is all it goes by
		}
	}
}

/// A stop is asked for while one of the firmware's tasks waits: what it waits for is ended, the way the player would. The
/// task then ends by itself, and with it the slice.
void endTheWait() {
	if (isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED)
	    || isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_UNARMED)) {
		playbackHandler.endPlayback(); // As Play: the song loaded takes the other's place at once, stopped
		keepFilesOfAbortedRecordings(); // The old song's takes, which a stop ends in the middle
		return;
	}
	bool const samples = isUIOpen(&audioRecorder); // Into a synth or a drum
	if (!samples && !stemExport.processStarted) {
		return;
	}
	if (isUIModeActive(UI_MODE_STEM_EXPORT)) {
		stemExport.stopStemExportProcess(); // As Back and OK: the stem's file is ended, and no other begun
	}
	else if (samples) {
		audioRecorder.endRecordingSoon(); // As Record
	}
	// With no sound card none of the last samples it wants may be rendered: a second is enough
	SampleRecorder* const recorder = audioRecorder.recorder;
	if (++stopsTried > 10 && recorder != nullptr && recorder->status < RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING) {
		recorder->abort();
		keepFilesOfAbortedRecordings();
	}
}

// The popups' text, and the host's own work in a wait of the firmware's. One task for both: the scheduler's list has room
// for one or two more.
//
// A task that waits (yield(): a loaded song for the other's loop to end, a stem export for each stem) goes on with the
// scheduler inside itself, for as long as it takes, and the slice around it doesn't end. The scheduler then runs only
// what is past its longest interval, this task among them.
void popupTextAndWaits() {
	popup_display::update();
	static bool working = false;
	double const now = getSystemTime();
	if (now < workDueFrom + kSlice || working || sdRoutineLock || currentlyAccessingCard != 0) {
		return;
	}
	working = true;
	if (workInAWait != nullptr) {
		audioRoutineNow(); // around it, as in run()
		(*workInAWait)();
		audioRoutineNow();
	}
	if (host_stop::requested()) {
		endTheWait();
	}
	workDueFrom = getSystemTime();
	working = false;
}
} // namespace

void boot() {
	freeInSmallPieces();
	setUpTimers();
	functionsInit();
	currentPlaybackMode = &session;

	popup_display::install(); // the firmware's own OLED, with its popups' text for the drawing threads to read
	deluge::hid::display::have_oled_screen = true;

	init_crc_table();
	// Not cvEngine.init(): it sets up the CV outputs' DAC and the gate pins, which the host hasn't got.

	AudioEngine::init();
	audioFileManager.init();

	// The PIC's start-up handshake, as deluge_main() has it, answered by the serial ports module (serial_ports.h). Not
	// PIC::waitForFlush() before it: there's no DMA to wait for.
	PIC::requestFirmwareVersion(); // Request PIC firmware version
	PIC::resendButtonStates();     // Tell PIC to re-send button states
	PIC::flush();
	// The module answers at once, so its answer must be waiting. If it weren't (a PIC message left half-framed, say),
	// PIC::read() below would give up after its timeout (63 ms of the fast timer) and start up with PIC version 0
	// unnoticed: fail loudly instead.
	if (serial_ports::picRepliesWaiting() < 3) {
		std::fputs("Start-up: the PIC chip's answer to its version request isn't waiting (serial_ports.h)\n", stderr);
		std::abort();
	}

	// Check if the user is holding down the select knob to do a factory reset
	bool readingFirmwareVersion = false;
	bool otherButtonsOrEvents = false;

	PIC::read(0x8000, [&readingFirmwareVersion, &otherButtonsOrEvents](auto response) {
		if (readingFirmwareVersion) {
			readingFirmwareVersion = false;
			uint8_t value = util::to_underlying(response);
			picFirmwareVersion = value & 127;
			picSaysOLEDPresent = value & 128;
			return 0;
		}

		using enum PIC::Response;
		switch (response) {
		case FIRMWARE_VERSION_NEXT:
			readingFirmwareVersion = true;
			return 0;

		case RESET_SETTINGS:
			if (!otherButtonsOrEvents) {
				Deluge::factoryReset();
			}
			return 0;

		case UNKNOWN_BREAK:
			return 1;

		case UNKNOWN_BOOT_RESPONSE: // value 129. Happens every boot. If you know what this is, please rename!
			return 0;

		default:
			if (response >= UNKNOWN_OLED_RELATED_COMMAND && response <= SET_DC_HIGH) {
				// OLED D/C low ack
				return 0;
			}
			// If any hint of another button being held, don't do anything.
			otherButtonsOrEvents = true;
			return 0;
		}
	});

	// The settings, from the flash (host_flash.h: blank, unless a file keeps it). Every one has its default first:
	// readSettings() leaves some alone (the color of ONCE), which on the Deluge then keep what the program starts with.
	FlashStorage::resetSettings();
	FlashStorage::readSettings();
	runtimeFeatureSettings.init();

	runtimeFeatureSettings.readSettingsFromFile();
	deluge::mic_velocity::readSettings();
	MIDIDeviceManager::readDevicesFromFile();
	midiFollow.readDefaultsFromFile();
	PadLEDs::setBrightnessLevel(FlashStorage::defaultPadBrightness);
	setupBlankSong(); // we always need to do this
	// Not setupStartupSong(), which deluge_main() has the scheduler run once the card is ready: the song at start is the
	// host's to load (deluq's is the card's SONGS/HEADLESS.XML). With the STARTUP SONG setting saved as anything but a
	// new song, that task would load another in its place.

	uiTimerManager.setTimer(TimerName::GRAPHICS_ROUTINE, 50);
	sdRoutineLock = false; // Allow SD routine to start happening
}

// deluge_main() registers the tasks and starts the scheduler, which never returns; the host runs it for a while, with
// the scheduler's own end time for testing (TaskManager::start(duration)), and registers the tasks only the first time.
// A stop asked for meanwhile (host_stop.h: SIGTERM, SIGINT, SIGHUP) ends it early; it returns how long it ran.
// The audio routine's task is then registered again, timed (timedAudioRoutineTask()), at the priority and intervals
// registerTasks() gives it; it takes the same slot back, the first free one. With nothing due, the scheduler sleeps
// (idleUntilNextTaskIsDue()). While it runs, this thread is real-time where the host allows it (host_realtime.h).
double run(double seconds, std::function<void()> const& betweenSlices, std::function<void()> const& inAWait) {
	host_realtime::FirmwareThread const realtime;
	static bool registered = false;
	if (!registered) {
		registerTasks();
		removeTask(AudioEngine::routine_task_id);
		AudioEngine::routine_task_id = addRepeatingTask(&timedAudioRoutineTask, 0, 8 / 44100., 64 / 44100.,
		                                                128 / 44100., "audio  routine", RESOURCE_NONE);
		// Less important than all of the firmware's own repeating tasks, whose priorities stop short of 50: popup_display.h.
		addRepeatingTask(&popupTextAndWaits, 50, popup_display::kUpdateEvery / 2, popup_display::kUpdateEvery,
		                 popup_display::kUpdateEvery * 2, "popup text", RESOURCE_NONE);
		taskManager.idleHook = &idleUntilNextTaskIsDue;
		taskManager.pollFloor = Time(kPollFloor);
		// Renders end where the Codec ring's periods do (engine patch 0025, ring_position.h), 64 frames each: 23 % less audio
		// load on the board (docs/benchmarks/render-lengths.md). DELUQ_WHOLE_PERIODS=0: upstream's lengths, which with room
		// that comes 32 frames at a time are 60 and 4 in turns.
		char const* const wholePeriods = std::getenv("DELUQ_WHOLE_PERIODS");
		bool const upstreams = wholePeriods != nullptr && std::string_view(wholePeriods) == "0";
		AudioEngine::codecPeriod = upstreams ? 0 : host_audio::RingPosition::kPeriod;
		registered = true;
	}
	// In short slices, so a stop asked for (host_stop.h) ends the run within one: the scheduler's own end time is its
	// only way out, and each slice starts it again where its clock left off (TaskManager::getSecondsFromStart()).
	constexpr double kHurriedSlice = 0.005;
	auto const started = std::chrono::steady_clock::now();
	auto ran = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); };
	// A slice under a millisecond could be Time(0) to the scheduler, which means "run forever": never run one.
	constexpr double kShortestSlice = 0.001;
	for (double done = 0; seconds - done >= kShortestSlice && !host_stop::requested(); done = ran()) {
		double const slice = std::min(hurried ? kHurriedSlice : kSlice, seconds - done);
		workDueFrom = getSystemTime() + slice;
		workInAWait = inAWait ? &inAWait : nullptr;
		stopsTried = 0;
		taskManager.start(Time(slice));
		workDueFrom = kNotRunning;
		if (betweenSlices) {
			// After the host's work the scheduler would first run every task that went past its longest interval meanwhile,
			// and the audio routine only once that is past its own, 2.9 ms, all the ring holds (chooseBestTask()'s
			// mandatoryTask): the engine was then a lap behind, 4 periods late (Dex ea1nswib). The Deluge never leaves its
			// scheduler, so there no such crowd gathers.
			audioRoutineNow();
			betweenSlices();
			audioRoutineNow();
		}
	}
	return ran();
}

void audioRoutineNow() {
	if (AudioEngine::routine_task_id >= 0) { // None yet, in a test that runs before the firmware's tasks are there
		runTask(AudioEngine::routine_task_id);
	}
}

void audioRoutineIfDue() {
	constexpr double kDueAfter = 0.0002;
	if (getSystemTime() - audioRoutineEndedAt >= kDueAfter) {
		audioRoutineNow();
	}
}

void hurry(bool often) {
	hurried = often;
}

AudioRoutineTiming audioRoutineTiming() {
	return timing;
}
void resetAudioRoutineTiming() {
	timing = {};
}
void watchForLate(std::function<void()> noticed) {
	lateNoticed = std::move(noticed);
	if (lateNoticed) {
		lateWatch.start(engine_late::periodsPlayedLate(), host_audio::framesTaken());
	}
	else {
		lateWatch.stop();
	}
}
std::optional<late_moment::Moment> const& firstLate() {
	return lateWatch.first();
}
void setAudioRoutineHooks(void (*before)(), void (*after)(double tookSeconds)) {
	hookBefore = before;
	hookAfter = after;
}
AudioRoutineHooks audioRoutineHooks() {
	return {.before = hookBefore, .after = hookAfter};
}
double audioRoutineSeconds() {
	return double(routineNanoseconds.load(std::memory_order_relaxed)) * 1e-9;
}
} // namespace host_main
