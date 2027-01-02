// The firmware run headless on a Linux host (the headless profile): its start-up, its task scheduler, its card and
// its songs, through the firmware's own interfaces.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "CppUTest/TestRegistry.h"
#include "board_only.h"
#include "boot_once.h"
#include "engine_status.h"
#include "headless_song.h"
#include "host_main.h"
#include "host_realtime.h"
#include "note_repeat_engine.h"
#include "host_stop.h"
#include "leak_checks.h"
#include "output_meters.h"
#include "host_audio.h"
#include "known_start.h"
#include "host_time.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "held_off.h"
#include "host_encoder_pins.h"
#include "push_on_link.h"
#include "midi_port.h"
#include "surface_runner.h"
#include "hid/encoders.h"
#include "hid/encoder_input.h"
#include "gui/views/session_view.h"
#include "model/song/song.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/storage_manager.h"
#include <string>
#include <string_view>
#include <atomic>
#include <thread>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <climits>
#include <ctime>
#include <vector>
#include "definitions.h"
extern "C" {
#include "deluge/drivers/mtu/mtu.h"
#include "drivers/oled/oled.h"
}
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <span>

extern Song* currentSong;
// util/cfunctions.c's.
extern "C" void delayMS(uint32_t ms);

TEST_GROUP(HeadlessBoot){};

// Start-up completes with no hardware, and leaves the firmware a song to work on.
TEST(HeadlessBoot, LeavesACurrentSong) {
	bootOnce();
	CHECK(currentSong != nullptr);
}

// Start-up sets the timers up as main.c does, on the real host clock: the slow system timer, which delayMS() and the
// OLED's waits poll, counts in real time, about 33 a millisecond, even while no host code runs.
TEST_GROUP(HeadlessTime){};

namespace {
uint64_t monotonicNanoseconds() {
	timespec at{};
	clock_gettime(CLOCK_MONOTONIC, &at);
	return (uint64_t)at.tv_sec * 1000000000ULL + (uint64_t)at.tv_nsec;
}
} // namespace

TEST(HeadlessTime, TheSlowTimerCountsInRealTime) {
	bootOnce();
	const uint64_t from = monotonicNanoseconds();
	const uint16_t start = *TCNT[TIMER_SYSTEM_SLOW];
	const timespec twentyMilliseconds{.tv_sec = 0, .tv_nsec = 20000000};
	uint16_t counted = 0;
	double due = 0; // the counts in the time that has really passed, however long the machine held this thread off
	do {
		nanosleep(&twentyMilliseconds, nullptr);
		counted = *TCNT[TIMER_SYSTEM_SLOW] - start;
		due = (double)(monotonicNanoseconds() - from) * 1e-9 * DELUGE_CLOCKS_PER / 1024;
	} while (due < 0.1 * DELUGE_CLOCKS_PER / 1024);
	// Read a moment before due: a hold-off between the two reads makes it less, by at most 100 ms (3,255 counts) here.
	CHECK(counted + 3255 >= due);
	CHECK(counted <= due + 2);
}

// The host clock, whichever counter it reads (on the UNO Q the ARM counter, host_clock_real.cpp), never goes back from
// one read to the next, and keeps the monotonic clock's time: over 50 ms of reads, its ticks are the monotonic clock's
// nanoseconds at 33.33 MHz within 0.1%. Each end's read lies between two monotonic reads, so the ticks are held to the
// time between them, however long the thread was held off there. Prints what a read costs.
TEST(HeadlessTime, TheHostClockNeverGoesBackAndKeepsTheMonotonicClocksTime) {
	const uint64_t beforeFirst = monotonicNanoseconds();
	const uint64_t fromTicks = host_time::now();
	const uint64_t afterFirst = monotonicNanoseconds();
	uint64_t last = fromTicks;
	uint64_t reads = 0;
	uint64_t wentBack = 0;
	uint64_t ns = 0;
	do {
		for (int i = 0; i < 1000; i++) {
			const uint64_t at = host_time::now();
			wentBack += at < last ? 1 : 0;
			last = at;
		}
		reads += 1000;
		ns = monotonicNanoseconds() - afterFirst;
	} while (ns < 50000000);
	const uint64_t beforeLast = monotonicNanoseconds();
	const uint64_t ticks = host_time::now() - fromTicks;
	const uint64_t afterLast = monotonicNanoseconds();
	printf("host clock: %llu reads in %.1f ms, %.1f ns a read (with the loop and a monotonic read every 1,000)\n",
	       (unsigned long long)reads, (double)ns / 1e6, (double)ns / (double)reads);
	CHECK_EQUAL(0, wentBack);
	const double leastTicks = (double)(beforeLast - afterFirst) * 0.03333;
	const double mostTicks = (double)(afterLast - beforeFirst) * 0.03333;
	CHECK((double)ticks >= leastTicks * 0.999 - 1);
	CHECK((double)ticks <= mostTicks * 1.001 + 1);
}

// delayMS() on the real host clock (host_time.cpp): never early, and late only by as long as the machine holds this
// thread off. It reads the clock until the time has come, so in a wait that wasn't held off the thread was on the CPU all
// along: only such waits are held to their time, the best of five of them. On a machine so busy that there aren't five in
// 500, it isn't checked, and says so: no pass for pc-suites.sh, which runs it with nothing beside it. None takes the 2 s that upstream's own waits
// when its thread is held off as it should end (Dex r9n03gd8; host_time_tests.cpp makes that happen).
TEST(HeadlessTime, DelayMSWaitsItsTime) {
	bootOnce();
	auto const cpuNanoseconds = [] {
		timespec at{};
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &at);
		return (uint64_t)at.tv_sec * 1000000000ULL + (uint64_t)at.tv_nsec;
	};
	constexpr int kWanted = 5;
	double shortest = 1e9;
	int waits = 0;
	int undisturbed = 0;
	for (; undisturbed < kWanted && waits < 500; waits++) {
		const uint64_t from = monotonicNanoseconds();
		const uint64_t cpuFrom = cpuNanoseconds();
		delayMS(10);
		const double cpu = (double)(cpuNanoseconds() - cpuFrom) / 1e6;
		const double took = (double)(monotonicNanoseconds() - from) / 1e6;
		CHECK(took >= 9.99); // the ARM counter and the monotonic clock may differ by 0.1%
		CHECK(took < 1000);
		if (took - cpu < 0.5) {
			undisturbed++;
			shortest = std::min(shortest, took);
		}
	}
	printf("delayMS(10) %d times, %d of them on the CPU all along: the shortest of these took %.3f ms\n", waits, undisturbed,
	       undisturbed > 0 ? shortest : 0.0);
	if (undisturbed < kWanted) {
		printf("NOT CHECKED: HeadlessTime.DelayMSWaitsItsTime: this machine held its thread off in %d of %d waits\n",
		       waits - undisturbed, waits);
		return;
	}
	CHECK(shortest < 11);
}

// The firmware's scheduler runs its tasks, the audio routine among them, while the sound card (HEADLESS_AUDIO, e.g.
// hw:EVO4) plays what it renders: for HEADLESS_SECONDS (default 10), the engine renders every sample the card plays,
// and the card never runs dry.
TEST_GROUP(HeadlessScheduler){};

TEST(HeadlessScheduler, RunsTheAudioRoutineWithNoUnderruns) {
	if (board_only::skipped("HeadlessScheduler.RunsTheAudioRoutineWithNoUnderruns")) {
		return;
	}
	char const* device = std::getenv("HEADLESS_AUDIO");
	const double seconds = envSeconds("HEADLESS_SECONDS", 10);
	bootOnce();
	CHECK(host_audio::start(device));
	const uint32_t samplesBefore = AudioEngine::audioSampleTimer;
	const double ran = host_main::run(seconds); // less than asked for if a stop was (host_stop.h)
	const uint32_t rendered = AudioEngine::audioSampleTimer - samplesBefore;
	host_audio::stop();
	auto const stats = host_audio::getStats();
	printf("\nscheduler ran %.1f s: engine rendered %u samples (%.1f s), card played %zu periods, %zu underruns\n",
	            ran, rendered, rendered / 44100.0, stats.periods, stats.underruns);
	CHECK(rendered >= (uint32_t)(0.95 * ran * 44100));
	CHECK_EQUAL(0, stats.underruns);
}

// The card is the folder headless/card, made into a disk image (HEADLESS_CARD, e.g. card.img) as the run scripts make
// it: the firmware mounts it as it does the SD card, and FatFs reads its files.
TEST_GROUP(HeadlessCard){};

TEST(HeadlessCard, ReadsAFileFromTheCardFolder) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	CHECK(StorageManager::initSD() == Error::NONE);
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, "/HEADLESS.TXT", FA_READ));
	char text[64] = {};
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text, sizeof(text) - 1, &read));
	f_close(&file);
	STRCMP_EQUAL("The card folder, read through FatFs.\n", text);
}

// A flag with a default (envFlagOr): unset or empty, the default; 1 on, 0 off. The headless session publishes to the
// HDMI kiosk unless HEADLESS_HDMI_MIRROR=0 (Eric, 2026-12-13: on by default, 1eik2uul).
TEST_GROUP(HeadlessEnv){};

namespace {
// Runs check() with the variable set to value (unset if null), then puts back what was there.
template <typename Check>
void withEnv(char const* name, char const* value, Check check) {
	char const* was = std::getenv(name);
	std::string const saved = was != nullptr ? was : "";
	if (value != nullptr) {
		setenv(name, value, 1);
	}
	else {
		unsetenv(name);
	}
	check();
	if (was != nullptr) {
		setenv(name, saved.c_str(), 1);
	}
	else {
		unsetenv(name);
	}
}
} // namespace

TEST(HeadlessEnv, AFlagWithADefaultIsTheDefaultUnlessSetTo1Or0) {
	withEnv("DELUQ_ENV_TEST_FLAG", nullptr, [] {
		CHECK(envFlagOr("DELUQ_ENV_TEST_FLAG", true));
		CHECK_FALSE(envFlagOr("DELUQ_ENV_TEST_FLAG", false));
	});
	withEnv("DELUQ_ENV_TEST_FLAG", "", [] {
		CHECK(envFlagOr("DELUQ_ENV_TEST_FLAG", true));
		CHECK_FALSE(envFlagOr("DELUQ_ENV_TEST_FLAG", false));
	});
	withEnv("DELUQ_ENV_TEST_FLAG", "0", [] { CHECK_FALSE(envFlagOr("DELUQ_ENV_TEST_FLAG", true)); });
	withEnv("DELUQ_ENV_TEST_FLAG", "1", [] { CHECK(envFlagOr("DELUQ_ENV_TEST_FLAG", false)); });
}

TEST(HeadlessEnv, TheHeadlessSessionPublishesToTheHdmiKioskUnlessTurnedOff) {
	withEnv("HEADLESS_HDMI_MIRROR", nullptr, [] { CHECK(hdmiMirrorWanted()); });
	withEnv("HEADLESS_HDMI_MIRROR", "1", [] { CHECK(hdmiMirrorWanted()); });
	withEnv("HEADLESS_HDMI_MIRROR", "0", [] { CHECK_FALSE(hdmiMirrorWanted()); });
}

// Notes sound from the render they start in, unless DELUQ_NOTES_AT_ONCE=0 (docs/benchmarks/note-starts.md).
TEST(HeadlessEnv, NotesSoundAtOnceUnlessTurnedOff) {
	withEnv("DELUQ_NOTES_AT_ONCE", nullptr, [] { CHECK(deluq::Config::fromEnvironment().notesSoundAtOnce); });
	withEnv("DELUQ_NOTES_AT_ONCE", "1", [] { CHECK(deluq::Config::fromEnvironment().notesSoundAtOnce); });
	withEnv("DELUQ_NOTES_AT_ONCE", "0", [] { CHECK_FALSE(deluq::Config::fromEnvironment().notesSoundAtOnce); });
}

// The sound card's buffer (docs/benchmarks/card-buffer.md): 128 frames unless DELUQ_CARD_FRAMES names another it may be.
TEST(HeadlessEnv, TheCardsBufferIsWhatTheEnvironmentAllows) {
	auto const with = [](char const* setting, unsigned frames, bool refused) {
		withEnv("DELUQ_CARD_FRAMES", setting, [&] {
			deluq::Config const config = deluq::Config::fromEnvironment();
			CHECK_EQUAL(frames, config.cardFrames);
			CHECK_EQUAL(refused, !config.cardFramesRefused.empty());
		});
	};
	with(nullptr, 128, false);
	with("", 128, false);
	with("96", 96, false);
	with("256", 128, true);
}

// The Push 2 as the surface (HEADLESS_PUSH2_DISPLAY=1) talks MIDI too (quut810b), unless HEADLESS_PUSH2_MIDI=0.
TEST(HeadlessEnv, ThePush2TalksMidiWhenItIsTheSurfaceUnlessTurnedOff) {
	withEnv("HEADLESS_PUSH2_DISPLAY", "1", [] {
		withEnv("HEADLESS_PUSH2_MIDI", nullptr, [] { CHECK(push2MidiWanted()); });
		withEnv("HEADLESS_PUSH2_MIDI", "0", [] { CHECK_FALSE(push2MidiWanted()); });
	});
	withEnv("HEADLESS_PUSH2_DISPLAY", nullptr, [] {
		withEnv("HEADLESS_PUSH2_MIDI", nullptr, [] { CHECK_FALSE(push2MidiWanted()); });
	});
}

// The card's song SONGS/HEADLESS.XML (made from the firmware's own blank song, saved) is at 100 BPM, with two clips.
// The firmware loads it as it does a song chosen in its load-song UI, which, as on the Deluge, opens on the card's song
// nearest the name asked for.
TEST_GROUP(HeadlessSong){};

TEST(HeadlessSong, LoadsTheSongsTempoAndClips) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	STRCMP_EQUAL("HEADLESS", currentSong->name.get());
	DOUBLES_EQUAL(100.0, currentSong->calculateBPM(), 0.01);
	CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
}

// The card's song plays, from the firmware's own play button's code, for HEADLESS_PLAY_SECONDS (default 60) through
// the sound card: what reaches the card is audible (peaks above -40 dBFS), and the card never runs dry. Each audio
// routine the scheduler runs is timed: the run reports the routine's share of real time and its longest call.
// HOST_AUDIO_TAP keeps a raw copy (S32_LE, 4 channels, 44.1 kHz) to listen to.
TEST_GROUP(HeadlessPlayback){};

TEST(HeadlessPlayback, PlaysTheSongAudiblyWithNoUnderruns) {
	if (board_only::skipped("HeadlessPlayback.PlaysTheSongAudiblyWithNoUnderruns", true)) {
		return;
	}
	// A DeluQ instance (deluq_instance.h), as the engine service's program runs one, from the same environment
	// variables: HEADLESS_PUSH2_DISPLAY=1 for the Push 2 as the surface (its display and, unless HEADLESS_PUSH2_MIDI=0,
	// its MIDI; HEADLESS_PUSH2_LOG=1 prints each message from it; HEADLESS_PUSH2_REFRESH_FPS sends the last frame again
	// at that rate, to load the USB as a busy display would), the HDMI mirror unless HEADLESS_HDMI_MIRROR=0. Unlike the
	// service's, this one runs for a set time and must have its sound card: the card is what the test is of.
	auto config = deluq::Config::fromEnvironment();
	config.seconds = envSeconds("HEADLESS_PLAY_SECONDS", 60);
	config.waitForSoundCard = false;
	deluq::Instance instance(config);
	// A stop asked for (SIGTERM from the run scripts' board pause, Ctrl-C: host_stop.h) ends the song early; the
	// instance then stops as it does at the end of its time, and the checks below go by the time it ran.
	instance.run();
	auto const report = instance.stop();
	printf("\n%s", report.text().c_str());
	CHECK(report.songLoaded);
	if (report.stoppedBeforePlaying) {
		return;
	}
	CHECK(report.soundCardStarted);
	CHECK(report.playing);
	CHECK(report.timing.calls > 0);
	CHECK(report.rendered >= (uint64_t)(0.95 * report.ran * 44100));
	CHECK_EQUAL(0, (int)report.underruns);
	CHECK(20 * std::log10(std::max(report.audio.peak, 1) / 2147483647.0) > -40);
}

// A Push 2 encoder turn, through the surface link (surface_link.h: the surface core and the front panel, which turns
// the encoders' pins, host_encoder_pins.h), reaches the firmware as it reads its encoders: the firmware's own poll of
// the pins (hid/encoders.cpp poll_encoder_pins(), which its encoder task runs every millisecond) turns the pin changes
// into detents on its encoder objects. No card or sound card needed. Each test first takes what an earlier test left,
// so it sees only its own turn.
namespace {
namespace encoders = deluge::hid::encoders;
// Push 2 doc, Encoders: a turn is control change (0xB0) on the encoder's CC, value 7-bit two's complement: 1-63
// right (clockwise), 127-64 left. Each message goes through the link, and the pump plays the turns it asks for.
void turnPush2Encoder(PushOnLink& link, uint8_t cc, int steps) {
	link.fromPush({0xB0, cc, uint8_t(steps & 0x7f)});
	link.pump();
}
// Polls the pins as often as the encoder task would in a while: one pin change a poll, four a detent, so this sees
// a turn of up to 15 detents through.
void pollPins() {
	for (int i = 0; i < 64; i++) {
		encoders::poll_encoder_pins();
	}
}
} // namespace

// What an earlier test left of turns is more than the count that take() clears: a turn it asked for and the firmware
// hasn't read (a swipe on the touch strip, say, which turns the vertical encoder, as the surface runner plays it) waits
// in the pins until the next poll, and would be counted as this test's. So each test starts with those dropped, the
// pins read to rest, and the counts taken.
TEST_GROUP(HeadlessEncoders) {
	void setup() override {
		host_encoder_pins::forget();
		pollPins();
		encoders::scrollX.take();
		encoders::scrollY.take();
		encoders::tempo.take();
		encoders::select.take();
		encoders::mod0.take();
		encoders::mod1.take();
	}
};

// Push 2 doc, MIDI Implementation Chart: CC 14 is the tempo encoder, which is detented: one step is one detent
// (surface_mapping.cpp). Two steps clockwise are two detents clockwise of the Deluge's tempo encoder.
TEST(HeadlessEncoders, ATempoEncoderTurnClockwiseIsThatManyDetentsClockwise) {
	PushOnLink link;
	encoders::tempo.take();
	turnPush2Encoder(link, 14, 1);
	turnPush2Encoder(link, 14, 1);
	pollPins();
	LONGS_EQUAL(2, encoders::tempo.take());
}

// Push 2 doc, Encoders: 127 is one step left (counterclockwise). Three of them are three detents counterclockwise.
TEST(HeadlessEncoders, ATempoEncoderTurnCounterclockwiseIsThatManyDetentsCounterclockwise) {
	PushOnLink link;
	encoders::tempo.take();
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, -1);
	}
	pollPins();
	LONGS_EQUAL(-3, encoders::tempo.take());
}

// MIDI Implementation Chart: CC 77 is track encoder 7, which turns the Deluge's horizontal (scroll X) encoder, 8 steps
// a detent. 8 steps right are 1 detent clockwise; 32 steps left (value 96) are 4 counterclockwise.
TEST(HeadlessEncoders, ATrack7EncoderTurnIsThatManyDetentsOfScrollXEitherWay) {
	PushOnLink link;
	encoders::scrollX.take();
	turnPush2Encoder(link, 77, 8);
	pollPins();
	LONGS_EQUAL(1, encoders::scrollX.take());
	turnPush2Encoder(link, 77, -32);
	pollPins();
	LONGS_EQUAL(-4, encoders::scrollX.take());
}

// MIDI Implementation Chart: CC 78 is track encoder 8, which turns the Deluge's vertical (scroll Y) encoder, 8 steps
// a detent. 24 steps right are 3 detents clockwise; 8 steps left (value 120) are 1 counterclockwise.
TEST(HeadlessEncoders, ATrack8EncoderTurnIsThatManyDetentsOfScrollYEitherWay) {
	PushOnLink link;
	encoders::scrollY.take();
	turnPush2Encoder(link, 78, 24);
	pollPins();
	LONGS_EQUAL(3, encoders::scrollY.take());
	turnPush2Encoder(link, 78, -8);
	pollPins();
	LONGS_EQUAL(-1, encoders::scrollY.take());
}

// MIDI Implementation Chart: CC 71 is track encoder 1, which turns the Deluge's upper gold knob (mod 1), 8 steps a
// detent. A gold knob has no detents: the firmware counts each pin change, 4 a detent (ContinuousEncoder). 2 detents
// (16 steps) clockwise are 8 edges, and 2 counterclockwise (value 112) are -8. The knob is first let go of any hold at
// a parameter's center, which would spend an edge.
TEST(HeadlessEncoders, ATrack1EncoderTurnIsFourEdgesADetentOfTheUpperGoldKnobEitherWay) {
	PushOnLink link;
	encoders::mod1.clearCenterHold();
	encoders::mod1.take();
	turnPush2Encoder(link, 71, 16);
	pollPins();
	LONGS_EQUAL(8, encoders::mod1.take());
	turnPush2Encoder(link, 71, -16);
	pollPins();
	LONGS_EQUAL(-8, encoders::mod1.take());
}

// MIDI Implementation Chart: CC 72 is track encoder 2, which turns the Deluge's lower gold knob (mod 0), 8 steps a
// detent, counted as the upper one is: 3 detents (24 steps) clockwise are 12 edges, and 1 counterclockwise (value
// 120) is -4.
TEST(HeadlessEncoders, ATrack2EncoderTurnIsFourEdgesADetentOfTheLowerGoldKnobEitherWay) {
	PushOnLink link;
	encoders::mod0.clearCenterHold();
	encoders::mod0.take();
	turnPush2Encoder(link, 72, 24);
	pollPins();
	LONGS_EQUAL(12, encoders::mod0.take());
	turnPush2Encoder(link, 72, -8);
	pollPins();
	LONGS_EQUAL(-4, encoders::mod0.take());
}

// Story 16: each turn reaches the Deluge as a matching number of detents. A Push 2 turn arrives whole, so a gold knob
// counts every one of its edges at once, 4 a detent, with no later turn to confirm the last: the lower gold knob's
// first turn, 2 detents (16 steps) clockwise, is 8 edges; 1 detent back (value 120) is -4, 2 more (value 112) -8, and
// 3 clockwise again (24 steps) 12. (CppUTest runs a file's tests last first, so this is the knob's first turn.)
// LONGS_EQUAL, not CHECK_EQUAL: CHECK_EQUAL evaluates a failing actual again to print it, and take() is 0 by then.
TEST(HeadlessEncoders, EveryGoldKnobTurnIsFourEdgesADetentFromTheFirstAndAfterReversing) {
	PushOnLink link;
	encoders::mod0.clearCenterHold();
	encoders::mod0.take();
	turnPush2Encoder(link, 72, 16);
	pollPins();
	LONGS_EQUAL(8, encoders::mod0.take());
	turnPush2Encoder(link, 72, -8);
	pollPins();
	LONGS_EQUAL(-4, encoders::mod0.take());
	turnPush2Encoder(link, 72, -16);
	pollPins();
	LONGS_EQUAL(-8, encoders::mod0.take());
	turnPush2Encoder(link, 72, 24);
	pollPins();
	LONGS_EQUAL(12, encoders::mod0.take());
}

// A turn asked for while the pins are partway through another, the other way, waits for that one to finish, as a
// hand turning the knob back would: the firmware sees both, and its count, which sums what it saw until taken, is
// their difference. Track encoder 8 (scroll Y): 3 detents clockwise (24 steps), 6 of their 12 pin changes polled,
// then 1 detent back (value 120): 2. The upper gold knob: 2 detents clockwise (16 steps, 8 edges), 3 changes polled,
// then 1 back (value 120, -4 edges): 4.
TEST(HeadlessEncoders, ATurnTheOtherWayMidTurnFollowsItAndTheFirmwareSumsThem) {
	PushOnLink link;
	encoders::scrollY.take();
	turnPush2Encoder(link, 78, 24);
	for (int i = 0; i < 6; i++) {
		encoders::poll_encoder_pins();
	}
	turnPush2Encoder(link, 78, -8);
	pollPins();
	LONGS_EQUAL(2, encoders::scrollY.take());
	encoders::mod1.clearCenterHold();
	encoders::mod1.take();
	turnPush2Encoder(link, 71, 16);
	for (int i = 0; i < 3; i++) {
		encoders::poll_encoder_pins();
	}
	turnPush2Encoder(link, 71, -8);
	pollPins();
	LONGS_EQUAL(4, encoders::mod1.take());
}

// Turns come from another thread (the surface link's, reading the Push 2) while the firmware's thread polls the pins:
// none is lost or counted twice. 30000 turns of the vertical encoder, 1 detent clockwise each, and 1 back after every
// fourth (7500), asked for while the pins are polled, are 22500 detents clockwise once the pins come to rest.
TEST(HeadlessEncoders, TurnsFromAnotherThreadAllReachTheFirmware) {
	constexpr int kTurns = 30000;
	encoders::scrollY.take();
	std::atomic<bool> done{false};
	std::thread surfaceThread([&done] {
		for (int i = 1; i <= kTurns; i++) {
			host_encoder_pins::turn(front_panel::Encoder::SCROLL_Y, 1);
			if (i % 4 == 0) {
				host_encoder_pins::turn(front_panel::Encoder::SCROLL_Y, -1);
			}
		}
		done = true;
	});
	while (!done) {
		encoders::poll_encoder_pins();
	}
	surfaceThread.join();
	// Enough polls for every turn still queued, at one pin change a poll.
	for (int i = 0; i < 4 * (kTurns + kTurns / 4) + 8; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(kTurns - kTurns / 4, encoders::scrollY.take());
}

// A turn is at most 1000 detents either way, far more than a Push 2 message asks for (63 steps): 5000 clockwise are
// 1000, and the most an int holds counterclockwise is -1000, not an overflow.
TEST(HeadlessEncoders, ATurnIsAtMostAThousandDetentsEitherWay) {
	encoders::scrollX.take();
	host_encoder_pins::turn(front_panel::Encoder::SCROLL_X, 5000);
	for (int i = 0; i < 4 * 1000 + 8; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(1000, encoders::scrollX.take());
	host_encoder_pins::turn(front_panel::Encoder::SCROLL_X, INT_MIN);
	for (int i = 0; i < 4 * 1000 + 8; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(-1000, encoders::scrollX.take());
}

// The tempo encoder changes the song's tempo, through the firmware's encoder task (interpretEncodersTask(): the pins'
// poll, then the detents actioned), run as the scheduler runs it, every millisecond. The expected change, from the
// firmware: interpretEncoders() hands the tempo detents to playbackHandler.tempoEncoderAction(), which takes at most one
// a call (it clamps the offset to -1..1); in song (session) view on the OLED, with the fine tempo knob feature on (its
// default: the card holds no settings) and the encoder not pushed, each is commandEditTempoFine(): the tempo rounded
// to a whole BPM, plus or minus 1. A detent's four pin changes take four runs of the task, so each detent is its own
// call, and 3 detents take the card's song from 100 BPM to 103, or to 97 the other way. Needs the card's song.
// The song opens in clip view (a Song's inClipMinderViewOnLoad starts on, and the file doesn't turn it off), where
// the tempo encoder quantizes notes instead, so each test first goes to song view, where the song button's transition
// ends (SessionView::finishedTransitioningHere(): changeRootUI()).
// Song view stays after these tests. No test relies on the order the tests run in: each that needs a view loads the
// song itself (loadHeadlessSong(), whose performLoad() sets the root UI: setUIForLoadedSong()), e.g.
// SurfaceLinkPadPress for clip view.
namespace {
void openTheCardsSongInSongView() {
	bootOnce();
	loadHeadlessSong();
	changeRootUI(&sessionView);
	DOUBLES_EQUAL(100.0, currentSong->calculateBPM(), 0.01);
}
void runEncoderTask() {
	for (int i = 0; i < 64; i++) {
		encoders::interpretEncodersTask();
	}
}
} // namespace

TEST(HeadlessEncoders, TempoEncoderTurnsClockwiseRaiseTheSongsTempoOneBPMADetent) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInSongView();
	PushOnLink link;
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, 1);
	}
	runEncoderTask();
	DOUBLES_EQUAL(103.0, currentSong->calculateBPM(), 0.01);
}

TEST(HeadlessEncoders, TempoEncoderTurnsCounterclockwiseLowerTheSongsTempoOneBPMADetent) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInSongView();
	PushOnLink link;
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, -1);
	}
	runEncoderTask();
	DOUBLES_EQUAL(97.0, currentSong->calculateBPM(), 0.01);
}

// The same turns, with the firmware's own scheduler running its tasks (host_main::run()), the encoder task among them
// (deluge.cpp's registerTasks(): every millisecond), for a fifth of a second: 3 detents clockwise take the card's song
// from 100 BPM to 103. The sound card isn't started, so the audio routine finds nothing to render.
TEST(HeadlessEncoders, TempoEncoderTurnsReachTheSongsTempoThroughTheFirmwaresScheduler) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInSongView();
	PushOnLink link;
	for (int i = 0; i < 3; i++) {
		turnPush2Encoder(link, 14, 1);
	}
	host_main::run(0.2);
	DOUBLES_EQUAL(103.0, currentSong->calculateBPM(), 0.01);
}

int main(int argc, char** argv) {
	host_stop::install(); // first, before any thread starts: SIGTERM, SIGINT and SIGHUP ask for a clean stop
	std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash must not swallow what was printed
	KnownStart knownStart;
	TestRegistry::getCurrentRegistry()->installPlugin(&knownStart);
	firmware_host::exitWithoutDestroyingTheFirmware(CommandLineTestRunner::RunAllTests(argc, argv));
}

// The surface runner on the Push 2 (HEADLESS_PUSH2_DISPLAY=1 only: it needs the Push 2 plugged in). start() returns
// once the link is plugged into the PIC link, so an OLED frame the firmware queues right after reaches the display:
// one frame from the firmware, sent whole.
TEST_GROUP(SurfaceRunner){};

TEST(SurfaceRunner, AnOledFrameQueuedRightAfterStartReachesThePush2) {
	if (!envFlag("HEADLESS_PUSH2_DISPLAY")) {
		return;
	}
	bootOnce();
	surface::Runner runner;
	runner.start({});
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	enqueueOLEDFrame(image.data());
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	const auto stats = runner.stop();
	CHECK(stats.pushFound);
	CHECK_EQUAL(1, stats.firmwareFrames);
	CHECK(stats.framesSent >= 1);
	CHECK_EQUAL(0, stats.framesFailed);
}

namespace {
// The surface runner's pumps, counted as it reads the Push 2's MIDI port, once in each: the port has nothing to say. Also
// the longest time between two of them, less what the machine held the thread off for (held_off.h).
struct Pumps {
	std::atomic<uint64_t> count{0};
	std::atomic<double> worstGap{0};
	std::atomic<double> worstGapByTheClock{0};
	std::atomic<bool> counted{true}; ///< The kernel counts what it holds a thread off for
};
class CountingPort : public surface::MidiPort {
public:
	explicit CountingPort(Pumps& pumps) : pumps_(pumps) {}
	size_t read(std::span<uint8_t> /*into*/) override {
		double const now = (double)monotonicNanoseconds() * 1e-9;
		std::optional<double> const heldOff = held_off::seconds();
		if (!heldOff) {
			pumps_.counted = false;
		}
		double const held = heldOff.value_or(0);
		if (pumps_.count > 0) {
			pumps_.worstGap = std::max(pumps_.worstGap.load(), now - last_ - (held - lastHeld_));
			pumps_.worstGapByTheClock = std::max(pumps_.worstGapByTheClock.load(), now - last_);
		}
		last_ = now;
		lastHeld_ = held;
		pumps_.count++;
		return 0;
	}
	size_t write(std::span<uint8_t const> bytes) override { return bytes.size(); }
	bool outputEmpty() override { return true; }

private:
	Pumps& pumps_;
	double last_ = 0;
	double lastHeld_ = 0;
};

// A Push 2 display that takes each frame only once the surface runner has pumped kPumps more times, as long as they take.
// If they don't come it is the frame that holds them up, and it gives up after kGivesUp. Once the test is over it takes all.
class SlowDisplaySink : public surface::DisplaySink {
public:
	static constexpr uint64_t kPumps = 40; // 200 ms, at a pump every 5 ms
	static constexpr std::chrono::seconds kGivesUp{10};
	SlowDisplaySink(Pumps const& pumps, std::atomic<int>& heldUp, std::atomic<bool> const& over)
	    : pumps_(pumps), heldUp_(heldUp), over_(over) {}
	bool write(std::span<uint8_t const> transfer) override {
		if (transfer.size() != surface::kDisplayFrameHeader.size() || heldUp_ > 0) {
			return true;
		}
		uint64_t const until = pumps_.count + kPumps;
		auto const end = std::chrono::steady_clock::now() + kGivesUp;
		while (pumps_.count < until && !over_) {
			if (std::chrono::steady_clock::now() > end) {
				heldUp_++;
				break;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}

private:
	Pumps const& pumps_;
	std::atomic<int>& heldUp_;
	std::atomic<bool> const& over_;
};
} // namespace

// Ticket l1efivvt: the Push screen on a thread of its own, so the surface runner's pump (presses, releases
// and turns to the firmware, and what the firmware sends back over the PIC link) never waits on a display frame's USB
// transfers. With a display that takes as long as 40 pumps for each frame, sent again as often as it can be (a forced 60 fps),
// the pumps go on, no two more than 50 ms apart but for what the machine holds the thread off; with the writer on the
// pump's thread, the frame would wait for pumps that wait for the frame. No Push 2 needed: display and port are the test's.
TEST(SurfaceRunner, ASlowPush2DisplayNeverHoldsUpThePump) {
	bootOnce();
	Pumps pumps;
	std::atomic<int> heldUp{0};
	std::atomic<bool> over{false};
	surface::Runner runner;
	runner.start({.repeatSeconds = 1.0 / 60,
	              .openPush2Display = [&]() -> std::unique_ptr<surface::DisplaySink> {
		              return std::make_unique<SlowDisplaySink>(pumps, heldUp, over);
	              },
	              .push2Midi = true,
	              .openPush2Midi = [&]() -> std::unique_ptr<surface::MidiPort> {
		              return std::make_unique<CountingPort>(pumps);
	              }});
	std::array<uint8_t, 768> image{};
	// Three frames' worth, with a new picture every 10 pumps, so that some come while a frame is sent. The wait ends by
	// itself: the sink gives up if the pumps stop.
	auto const end = std::chrono::steady_clock::now() + 4 * SlowDisplaySink::kGivesUp;
	uint64_t nextPicture = 0;
	while (pumps.count < 4 * SlowDisplaySink::kPumps && heldUp == 0 && std::chrono::steady_clock::now() < end) {
		if (pumps.count >= nextPicture) {
			nextPicture = pumps.count + 10;
			image[0]++;
			enqueueOLEDFrame(image.data());
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	over = true;
	const auto stats = runner.stop();
	printf("\nslow push 2 display: %llu frames sent whole, %llu pumps, worst gap between pumps %.1f ms, %.1f ms of them not the machine's\n",
	       (unsigned long long)stats.framesSent, (unsigned long long)stats.pumps, pumps.worstGapByTheClock * 1e3, pumps.worstGap * 1e3);
	CHECK(stats.pushFound);
	CHECK_EQUAL(0, heldUp);
	CHECK(stats.framesSent >= 2);
	CHECK(stats.framesReplaced >= 1);
	CHECK_TEXT(pumps.counted, "this kernel doesn't count how long it holds a thread off (schedstat)");
	CHECK(pumps.worstGap < 0.05);
}
