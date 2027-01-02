#include "deluq_instance.h"
#include "export_command_engine.h"
#include <filesystem>
#include "definitions.h"
#include "engine_status.h"
#include "freeze_wait.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "headless_env.h"
#include "host_card.h"
#include "host_flash.h"
#include "host_realtime.h"
#include "host_stop.h"
#include "usb_midi_alsa.h"
#include "usb_midi_link.h"
#include "io/midi/midi_engine.h"
#include "model/song/song.h"
#include "model/voice/voice.h"
#include "timers_interrupts/timers_interrupts.h"
#include "no_card_timer.h"
#include "note_repeat_engine.h"
#include "share_sync_engine.h"
#include "song_clock.h"
#include "command_path_engine.h"
#include "output_meters.h"
#include "playback/playback_handler.h"
#include "popup_text.h"
#include "track_outputs.h"
#include "push2_rawmidi.h"
#include "replace_file.h"
#include "processing/engines/audio_engine.h"
#include "scheduler_api.h"
#include "storage/storage_manager.h"
extern "C" {
#include "ff.h"
}
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <thread>
#include <utility>

// The firmware's headers rename these to its own (lib/printf.h); the report and the log want the host's.
#undef printf
#undef snprintf
#undef vsnprintf

extern Song* currentSong;

namespace deluq {
namespace {
double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// The sound card for the log and the report.
std::string soundCardName(std::string const& device) {
	return device == host_audio::kAnyInterface ? "(any USB interface)" : device;
}

/// An interface at the wrong rate, in words for the HDMI screen's banner: the firmware's thread puts, the runner's reads.
/// A slot of its own: the firmware's popups go before it.
popup_text::Slot wrongRateNotice;

/// host_audio's sound card, for the keeper. A failed open's reason goes to the instance's log, not to stderr.
SoundCardKeeper::Card hostCard(std::string const& device) {
	return {.open = [device](std::string& whyNot) { return host_audio::start(device.c_str(), &whyNot); },
	        .lost = [] { return host_audio::lost(); },
	        .close = [] { host_audio::stop(); },
	        .again = &host_audio::openAgain};
}

// The surface runner's options, with its readers of the engine (surface_runner.h): the card's levels, the engine's
// state and each track's peak, and the firmware's popup, for the HDMI dashboard and the Push 2's Mix page. All on the
// runner's thread, never the song itself; the meters' peaks start again when taken, so EngineFeed (engine_feed.h) is
// their one reader.
surface::Runner::Options runnerOptions(Config const& config) {
	surface::Runner::Options options{.repeatSeconds = config.push2RefreshFps > 0 ? 1 / config.push2RefreshFps : 1.0,
	                                 .push2Display = config.push2Display,
	                                 .hdmiMirror = config.hdmiMirror,
	                                 .push2Midi = config.push2Midi,
	                                 .logPush2Midi = config.logPush2Midi,
	                                 .pushPaletteFile = config.pushPaletteFile,
	                                 .lookAgainSeconds = config.push2LookAgainSeconds,
	                                 .startBuild = config.startBuild};
	options.levels = [] {
		const auto levels = host_audio::takeLevels();
		return surface::hdmi::EngineLevels{.underruns = levels.underruns,
		                                   .outputPeak = levels.peak,
		                                   .audioSeconds = host_main::audioRoutineSeconds()};
	};
	options.dashboard = [](surface::hdmi::DashboardData& data) {
		static_assert(engine_status::kMaxTracks == output_meters::kMaxOutputs);
		data.statusRead = engine_status::read(data.status) || data.statusRead;
		for (int32_t i = 0; i < engine_status::kMaxTracks; i++) {
			data.peaks[i] = output_meters::meters().take(i).peak;
		}
		data.popup = popup_text::slot().read(); // for the HDMI screen's banner (SharedMirror version 4)
		if (data.popup.kind == popup_text::Kind::none) {
			data.popup = wrongRateNotice.read();
		}
	};
	options.popup = [] { return popup_text::slot().read(); };
	return options;
}

/// The master recorder as the surface's WAV take drives it (wav_take.h). master_record::Stop and take::Error number
/// their reasons alike.
class RecorderControl : public surface::take::Control {
public:
	explicit RecorderControl(master_record::Recorder& recorder) : recorder_(recorder) {}
	bool start() override {
		// On the surface runner's thread: only the firmware's thread may read the song itself.
		engine_status::Status status{};
		engine_status::read(status);
		return recorder_.start(status.songName);
	}
	void stop() override { recorder_.requestStop(); }
	Status status() override {
		master_record::Recorder::Status const s = recorder_.status();
		return {.recording = s.recording,
		        .stopped = surface::take::Error(uint8_t(s.stopped)),
		        .frames = s.frames,
		        .dropped = s.dropped,
		        .lastGapAt = s.lastGapAt,
		        .left = s.left};
	}
	std::string name() override { return recorder_.name(); }

private:
	master_record::Recorder& recorder_;
};
static_assert(uint8_t(master_record::Stop::sizeCap) == uint8_t(surface::take::Error::sizeCap));
static_assert(uint8_t(master_record::Stop::cantFinish) == uint8_t(surface::take::Error::cantFinish));
static_assert(uint8_t(master_record::Stop::noRoom) == uint8_t(surface::take::Error::noRoom));

/// printf onto the end of a string.
void add(std::string& text, char const* format, ...) {
	char line[1024];
	va_list arguments;
	va_start(arguments, format);
	std::vsnprintf(line, sizeof(line), format, arguments);
	va_end(arguments);
	text += line;
}
} // namespace

void bootOnce() {
	static bool booted = false;
	if (!booted) {
		host_main::boot();
		booted = true;
	}
}

namespace {
bool loadMounted(char const* path) {
	currentSong->setSongFullPath(path);
	if (!openUI(&loadSongUI)) {
		return false;
	}
	loadSongUI.performLoad();
	if (getCurrentUI() == &loadSongUI) { // The file is no song (engine patch 0063): the blank one stays, but not under its name
		loadSongUI.close();
		currentSong->name.clear();
	}
	return true;
}

std::optional<bool> startSongLoaded; ///< loadStartSong()'s, once its task has run
} // namespace

bool loadCardSong() {
	return StorageManager::initSD() == Error::NONE && loadMounted("SONGS/HEADLESS.XML");
}

bool loadCardSong(char const* path) {
	return StorageManager::initSD() == Error::NONE && f_stat(path, nullptr) == FR_OK && loadMounted(path);
}

/// The song at start, loaded in a task of the firmware's scheduler, as the firmware loads its own (deluge.cpp's
/// setupStartupSong()). The load waits for the starts of the song's samples to be read, which another of the
/// scheduler's tasks does: loaded before there are any tasks, it waited in vain, for all the 5 s it gives them. In a
/// task of its own, its time isn't counted as another task's. Whether it loaded; false too if a stop is asked for
/// before it could begin.
static bool loadStartSong(bool padLatency) {
	static bool measuring = false;
	measuring = padLatency;
	host_main::run(0); // The scheduler's tasks, if they aren't there yet
	startSongLoaded.reset();
	TaskID const task = addOnceTask(
	    [] { startSongLoaded = measuring ? loadCardSong(pad_latency::kSong) : loadCardSong(); }, 100, 0, "load start song",
	    RESOURCE_SD | RESOURCE_SD_ROUTINE);
	while (!startSongLoaded && !host_stop::requested()) {
		host_main::run(0.01);
	}
	if (!startSongLoaded) {
		removeTask(task);
	}
	return startSongLoaded.value_or(false);
}

Config Config::fromEnvironment() {
	Config config;
	if (char const* device = std::getenv("HEADLESS_AUDIO"); device != nullptr && device[0] != '\0') {
		config.audioDevice = device;
	}
	if (double const seconds = envSeconds("HEADLESS_PLAY_SECONDS", 0); seconds > 0) {
		config.seconds = seconds;
	}
	if (double const every = envSeconds("HEADLESS_LOG_SECONDS", 0); every > 0) {
		config.logEverySeconds = every;
	}
	config.push2Display = envFlag("HEADLESS_PUSH2_DISPLAY");
	config.push2Midi = push2MidiWanted();
	config.hdmiMirror = hdmiMirrorWanted();
	config.logPush2Midi = envFlag("HEADLESS_PUSH2_LOG");
	config.push2RefreshFps = envSeconds("HEADLESS_PUSH2_REFRESH_FPS", 0);
	config.usbMidi = envFlagOr("HEADLESS_USB_MIDI", true);
	if (char const* share = std::getenv("DELUQ_SHARE"); share != nullptr) {
		config.share = share;
	}
	config.freezeAfterSeconds = envSeconds("HEADLESS_FREEZE_AFTER", 0);
	if (char const* settings = std::getenv("DELUQ_SETTINGS"); settings != nullptr) {
		config.settingsFile = settings;
	}
	if (char const* palette = std::getenv("DELUQ_PUSH_PALETTE"); palette != nullptr) {
		config.pushPaletteFile = palette;
	}
	config.notesSoundAtOnce = envFlagOr("DELUQ_NOTES_AT_ONCE", config.notesSoundAtOnce);
	if (char const* frames = std::getenv("DELUQ_CARD_FRAMES"); frames != nullptr && frames[0] != '\0') {
		config.cardFrames = host_audio::cardFramesFrom(frames, config.cardFramesRefused);
	}
	config.timeCardReads = envFlag("DELUQ_CARD_READS");
	config.padLatencyHits = unsigned(std::max(envSeconds("DELUQ_PAD_LATENCY", 0), 0.0));
	if (char const* csv = std::getenv("DELUQ_PAD_LATENCY_CSV"); csv != nullptr) {
		config.padLatencyCsv = csv;
	}
	config.recordingsFolder = master_record::Recorder::folderFromEnvironment();
	if (char const* bounce = std::getenv("DELUQ_BOUNCE"); bounce != nullptr) {
		config.exporter = bounce;
	}
	else {
		std::error_code error;
		auto const beside = std::filesystem::read_symlink("/proc/self/exe", error).parent_path() / "deluq-bounce";
		if (!error && std::filesystem::exists(beside, error)) {
			config.exporter = beside.string();
		}
	}
	if (char const* temp = std::getenv("DELUQ_EXPORT_TEMP"); temp != nullptr && temp[0] != '\0') {
		config.exportTemp = temp;
	}
	char const* cores = std::getenv("DELUQ_EXPORT_CORES");
	for (char const* at = cores != nullptr ? cores : "3"; *at != '\0';) {
		char* end = nullptr;
		long const core = std::strtol(at, &end, 10);
		if (end == at) {
			break;
		}
		config.exportCores.push_back(int(core));
		at = *end == ',' ? end + 1 : end;
	}
	return config;
}

/// The config as an instance runs it. A pad latency measurement has the Push 2's MIDI, whether or not the Push 2 is there,
/// and nothing of the user's: no share, no settings file and no recordings.
static Config prepared(Config config) {
	if (config.padLatencyHits > 0) {
		config.push2Midi = true;
		config.share.clear();
		config.settingsFile.clear();
		config.recordingsFolder.clear();
		config.exporter.clear();
	}
	return config;
}

Instance::Instance(Config config)
    : report_{.config = prepared(std::move(config))},
      card_(report_.config.soundCard.open ? report_.config.soundCard : hostCard(report_.config.audioDevice)),
      keeper_(soundCardName(report_.config.audioDevice), card_, report_.config.soundCardRetrySeconds,
              [this](std::string const& line) { log(line); }) {
	if (!config_.settingsFile.empty()) { // before the boot, which reads them
		host_flash::flash().open(
		    {.file = config_.settingsFile, .log = [this](std::string const& line) { log(line); }});
	}
	host_card::timeReads(config_.timeCardReads); // before the boot, so the first line has the song's loading too
	bootOnce();
	soundedAtOnce_ = std::exchange(Voice::soundsAtOnce, config_.notesSoundAtOnce);
	if (!config_.notesSoundAtOnce) {
		log("notes sound a render after they start, as upstream (DELUQ_NOTES_AT_ONCE=0)");
	}
	host_audio::setCardFrames(config_.cardFrames);
	if (!config_.cardFramesRefused.empty()) {
		log("DELUQ_CARD_FRAMES refused: " + config_.cardFramesRefused);
	}
	else if (config_.cardFrames != host_audio::kCardFrames) {
		log("sound card buffer: " + std::to_string(config_.cardFrames)
		    + " frames asked for (DELUQ_CARD_FRAMES), for a test only: a card may not keep its rate with it");
	}
	// The Push 2's display shows the firmware's OLED (surface_runner.h) from before the song loads, so the frames its
	// loading draws reach it. The same frames, and the card's levels, go to the HDMI kiosk's shared memory
	// (hdmi_shm.h). With the Push 2 as the surface it talks MIDI too (its User Port: pads, buttons and encoders in, pad
	// colors and LEDs out).
	// Boot guard (docs/push2-ux-spec.md 2.8): bootOnce() above has run start-up's PIC read loop, the one that
	// factory-resets on RESET_SETTINGS (byte 175, the select encoder's press: the Push 2's Master button), to its end
	// before the runner plugs the link into the PIC: no Push 2 press can reach that loop here.
	// The WAV take (docs/ux/master-record.md): its recorder made (its ring allocated) before the player sees it, and fed
	// by every card the keeper opens from now on.
	if (config_.push2Midi && !config_.recordingsFolder.empty()) {
		freeRoom_ = std::make_unique<free_room::Reader>(free_room::Reader::Options{
		    .folder = config_.recordingsFolder, .log = [this](std::string const& line) { log(line); }});
		recorder_ = std::make_unique<master_record::Recorder>(master_record::Recorder::Options{
		    .folder = config_.recordingsFolder, .log = [this](std::string const& line) { log(line); }, .room = freeRoom_.get()});
		wavControl_ = std::make_unique<RecorderControl>(*recorder_);
		host_audio::setSink(recorder_.get());
	}
	if (config_.padLatencyHits > 0) {
		padLatency_ = std::make_unique<pad_latency::Run>(config_.padLatencyHits, config_.padLatencyCsv);
	}
	if (config_.push2Display || config_.hdmiMirror || padLatency_) {
		surface::Runner::Options options = runnerOptions(config_);
		if (padLatency_) {
			options.openPush2Midi = [this] { return padLatency_->port(surface::openPush2UserPort(true)); };
		}
		options.wav = wavControl_.get();
		surfaceRunner_.start(std::move(options));
		runnerStarted_ = true;
		if (config_.resumeFreezes && config_.push2Midi) {
			freeze_wait::enable(&host_audio::silence); // from now on the runner brings the select encoder's presses
		}
	}
	// Before anything else is written to the card
	if (StorageManager::initSD() == Error::NONE) {
		if (int const moves = hosted::finishMoves("SAMPLES/CLIPS/TEMP", "SAMPLES/CLIPS"); moves > 0) {
			log("recordings left with two names by a cut as they were moved, put right: " + std::to_string(moves));
		}
	}
	// The share folder and the card in step before the song loads, so a new SONGS/HEADLESS.XML in the share is the one
	// that loads (share_sync_engine.h). With no share, the share sync is off.
	share_sync_engine::configure({.shareRoot = config_.share, .log = [this](std::string const& line) { log(line); }});
	if (share_sync_engine::configured() && StorageManager::initSD() == Error::NONE) {
		share_sync_engine::atStart();
	}
	// The export from the Push: what a power cut left of one is cleared now, as the engine starts (export_job.h)
	if (char const* const card = std::getenv("HEADLESS_CARD");
	    config_.push2Midi && !config_.exporter.empty() && !config_.share.empty() && card != nullptr) {
		// The exporter's copy of the whole card needs a disk, and /tmp may be memory: beside the shared folder, unless a place is named
		std::string const temp = !config_.exportTemp.empty()
		                             ? config_.exportTemp
		                             : (std::filesystem::path(config_.share).parent_path() / "deluq-export-temp").string();
		std::error_code ignored;
		std::filesystem::create_directories(temp, ignored);
		export_command::configure({.places = {.exporter = config_.exporter,
		                                      .card = card,
		                                      .exports = config_.share + "/EXPORTS",
		                                      .temp = temp},
		                           .limits = {.cores = config_.exportCores,
		                                      .ended = freeRoom_ ? std::function<void()>([this] { freeRoom_->look(); })
		                                                         : std::function<void()>()},
		                           .songs = temp + "/deluq-export-songs",
		                           .take = recorder_ ? std::function<bool()>([this] { return recorder_->status().recording; })
		                                             : std::function<bool()>(),
		                           .log = [this](std::string const& line) { log(line); }});
		exportConfigured_ = true;
	}
	report_.songLoaded = loadStartSong(config_.padLatencyHits > 0);
	if (!report_.songLoaded && !host_stop::requested()) {
		log(padLatency_ ? "pad latency: the card has no SONGS/PADTEST.XML, the measurement's own song: it needs a card of its own "
		                  "(docs/benchmarks/pad-latency.md)"
		                : "the card's song SONGS/HEADLESS.XML didn't load (HEADLESS_CARD names the card image)");
		return;
	}
	if (host_stop::requested()) { // asked to stop while the song loaded: nothing to play
		report_.stoppedBeforePlaying = true;
		return;
	}
	if (config_.push2Display || config_.hdmiMirror) { // the HDMI dashboard and the Push 2's Mix page read them
		output_meters::install();
		engine_status::trackOutputOf = track_outputs::firstOutputOf; // each track's outputs, for the screens to show
		engine_status::install(); // it says why if it can't: the song plays on
	}
	if (!config_.waitForSoundCard) {
		std::string whyNot;
		cardOpen_ = card_.open(whyNot);
		if (!cardOpen_) {
			log("sound card " + soundCardName(config_.audioDevice) + " not there (" + whyNot + ")");
			return;
		}
	}
	if (config_.push2Midi) {
		note_repeat::install(); // The Push 2's note repeat
		command_path::install(); // What the Push 2 asks of the engine: the Mix page's volumes, the touch strip (command_path.h)
		noteRepeat_ = true;
	}
	if (config_.usbMidi) {
		// The MIDI writer on its own thread, real-time below the firmware's where allowed (host_realtime.h); the
		// engine's side on this one, the firmware's (usb_midi_link.h).
		usbMidi_ = std::make_unique<usb_midi::Out>(usb_midi::Out::Options{
		    .list = usb_midi::listAlsaPorts,
		    .open = usb_midi::openAlsaPort,
		    .log = [this](std::string const& line) { log(line); },
		    .lookEverySeconds = 1.0,
		    .realtime = host_realtime::becomeMidiWriter});
		usb_midi_link::install(*usbMidi_);
		usbMidi_->start();
	}
	ready_ = true;
	startedAt_ = periodStartedAt_ = nowSeconds();
	engine_late::read(lateAtPeriodStart_);
	engine_late::mark(); // the status line's direness max is its period's
	host_main::watchForLate([this] { // inside the audio routine: only what is there to be read
		double const began = nowSeconds() - host_main::firstLate()->ago;
		firstLate_ = FirstLate{
		    .upSeconds = began - startedAt_,
		    .cardSeconds = cardOpenedAt_ > 0 ? std::optional(began - cardOpenedAt_) : std::nullopt,
		    .songSeconds = playStarted_ ? std::optional(began - playStartedAt_) : std::nullopt,
		    .songPlaying = playbackHandler.isEitherClockActive(),
		    .voices = AudioEngine::getNumVoices(),
		    .syncing = share_sync_engine::busy(),
		    .songLoading = isUIModeActive(UI_MODE_LOADING_SONG_ESSENTIAL_SAMPLES)
		                   || isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED)
		                   || isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_UNARMED),
		    .cardInUse = currentlyAccessingCard != 0,
		    .timesSpun = host_realtime::stats().timesGivenUp};
	});
	host_main::hurry(true); // the sound card is looked for after the main loop's first slice, a short one
}

Instance::~Instance() {
	stop();
	Voice::soundsAtOnce = soundedAtOnce_;
}

void Instance::log(std::string const& line) const {
	if (config_.log) {
		config_.log(line);
	}
	else {
		std::printf("%s\n", line.c_str());
	}
}

void Instance::sayFirstLate() {
	if (firstLate_ && !saidFirstLate_) {
		saidFirstLate_ = true;
		firstLate_->moment = *host_main::firstLate(); // with the late periods that followed
		log(lateLine(*firstLate_));
	}
}

host_main::AudioRoutineTiming Instance::addTiming() {
	auto const timing = host_main::audioRoutineTiming();
	report_.timing.calls += timing.calls;
	report_.timing.seconds += timing.seconds;
	report_.timing.worstSeconds = std::max(report_.timing.worstSeconds, timing.worstSeconds);
	if (timing.longestGapSeconds > report_.timing.longestGapSeconds) {
		report_.timing.longestGapSeconds = timing.longestGapSeconds;
		report_.timing.longestGapCpuSeconds = timing.longestGapCpuSeconds;
	}
	host_main::resetAudioRoutineTiming();
	return timing;
}

void Instance::count() {
	if (playStarted_) {
		uint32_t const sample = no_card_timer::rendered();
		report_.rendered += uint32_t(sample - lastSample_); // the timer wraps (27 hours at 44.1 kHz)
		lastSample_ = sample;
	}
	if (config_.waitForSoundCard && keeper_.opens() != lastOpens_) { // opened again: its count starts again at 0
		lastOpens_ = keeper_.opens();
		lastUnderruns_ = 0;
	}
	uint64_t const underruns = host_audio::underruns();
	uint64_t const more = underruns >= lastUnderruns_ ? underruns - lastUnderruns_ : underruns;
	lastUnderruns_ = underruns;
	report_.underruns += more;
	periodUnderruns_ += more;
}

// An interface at the wrong rate: on the HDMI screen for as long as it is, and in the log once (the keeper's line says it
// when no card plays).
void Instance::showWrongRate(bool cardPlaying) {
	std::string const& words = host_audio::wrongRate();
	if (words == wrongRate_) {
		return;
	}
	wrongRate_ = words;
	popup_text::State notice;
	if (!words.empty()) {
		notice.kind = popup_text::Kind::popup;
		notice.persistent = true;
		notice.append(words);
	}
	wrongRateNotice.put(notice);
	if (cardPlaying) {
		log(words.empty() ? "sound card: at the engine's rate again"
		                  : "sound card: " + words + " (until then the song plays at the wrong speed)");
	}
}

// Between two slices of the main loop, on the firmware's thread: the sound card looked for, the song started once it
// is there, and the status line when its period is over. Or in a wait of one of the firmware's tasks.
void Instance::housekeeping(When when) {
	if (when == When::inAWait) {
		// The scheduler is past the slice's end, and runs the status's own task only once that is past its longest
		// interval, a second
		engine_status::publishNow();
	}
	double const now = nowSeconds();
	bool const cardPlaying = config_.waitForSoundCard ? keeper_.tick(now) : cardOpen_;
	no_card_timer::tick(cardPlaying); // the firmware's UI timers go on without one
	showWrongRate(cardPlaying);
	track_outputs::follow(host_audio::trackPairs()); // before the first render for a card just opened
	cardFilled_ = cardFilled_ && cardPlaying && keeper_.opens() == filledAtOpen_; // a card opened again starts empty too
	if (cardPlaying && !cardFilled_) {
		cardOpenedAt_ = nowSeconds(); // after the opening, which takes its time
		// Just opened: the card has taken the whole ring at once, and wants the next period in 0.73 ms. The engine fills
		// the ring again before anything else is done, or the song would start with its first periods late (Dex
		// ea1nswib). It sees the room a period at a time (ring_position.h), so it takes a few goes. The song starts after
		// the next slice.
		for (int i = 0; i < 15; i++) {
			host_main::audioRoutineNow();
			std::this_thread::sleep_for(std::chrono::microseconds(100));
		}
		cardFilled_ = true;
		filledAtOpen_ = keeper_.opens();
		if (!playStarted_) {
			// The engine's first renders are now: with none to go by, it took this one for as long as it lasts, and itself for
			// overloaded (direness 14, which takes 1.75 s to fall). Nothing has played yet, so the song starts without it.
			AudioEngine::cpuDireness = 0;
			engine_late::mark(); // the first status line's highest is the song's
		}
		return;
	}
	if (cardPlaying && !playStarted_) {
		// The card's song plays by itself, from the firmware's own play button's code, as at every boot; unless Play was
		// pressed while the card was looked for: the song then plays on as it was started, not again from the top.
		if (!playbackHandler.isEitherClockActive()) {
			if (when == When::inAWait) {
				return; // not in the middle of a stem export
			}
			playbackHandler.setupPlaybackUsingInternalClock();
		}
		lastSample_ = no_card_timer::rendered();
		host_main::resetAudioRoutineTiming();
		playStarted_ = true;
		playStartedAt_ = now;
		report_.soundCardStarted = true;
		return; // the song's first notes before the share sync's first step: that is for the next slice
	}
	if (padLatency_ && playStarted_ && now - playStartedAt_ >= 1) { // the song's start is over
		padLatency_->probe().begin();
		if (padLatency_->probe().done()) {
			host_stop::request();
		}
	}
	if (config_.freezeAfterSeconds > 0 && !testFroze_ && now - startedAt_ >= config_.freezeAfterSeconds) {
		testFroze_ = true;
		freezeWithError("TEST");
	}
	if (auto const latency = song_clock::latency()) { // the audio routine has just run (host_main::run())
		latency_.seconds += *latency;
		latency_.most = std::max(latency_.most, *latency);
		latency_.count++;
	}
	count();
	if (when == When::betweenSlices) {
		share_sync_engine::tick(); // a sync asked for from the Push 2, saves to copy into the share
		host_main::hurry(share_sync_engine::busy() || !cardPlaying); // without a card its timers move only here
	}
	if (now - periodStartedAt_ >= config_.logEverySeconds) {
		auto const timing = addTiming();
		engine_late::Counts late = lateAtPeriodStart_;
		engine_late::read(late);
		static_assert(std::is_same_v<decltype(AudioEngine::renderLengths), decltype(rendersAtPeriodStart_)>);
		auto renders = AudioEngine::renderLengths;
		for (size_t i = 0; i < renders.size(); i++) {
			renders[i] -= rendersAtPeriodStart_[i];
		}
		host_audio::CardLine line;
		log(statusLine({.upSeconds = now - startedAt_,
		                .periodSeconds = now - periodStartedAt_,
		                .songPlaying = playbackHandler.isEitherClockActive(),
		                .soundCardPlaying = cardPlaying,
		                .underruns = report_.underruns,
		                .newUnderruns = periodUnderruns_,
		                .worstCallSeconds = timing.worstSeconds,
		                .audioSeconds = timing.seconds,
		                .longestGapSeconds = timing.longestGapSeconds,
		                .longestGapCpuSeconds = timing.longestGapCpuSeconds,
		                .late = late,
		                .lateBefore = lateAtPeriodStart_,
		                .renders = renders,
		                .latencySeconds = latency_.count > 0 ? std::optional(latency_.seconds / latency_.count) : std::nullopt,
		                .longestLatencySeconds = latency_.most,
		                .cardPpm = host_audio::cardLine(line) && line.rateKnown ? std::optional(line.ppm()) : std::nullopt,
		                .wrongRate = cardPlaying ? wrongRate_ : "",
		                .cardFrames = host_audio::cardFrames(),
		                .cardWatch = host_audio::takeCardWatch(),
		                .cardReads = host_card::takeReadTimes(),
		                .commands = command_times::times,
		                .dividedByZero = host_divide::byZero()}));
		sayFirstLate();
		report_.statusLines++;
		periodStartedAt_ = now;
		rendersAtPeriodStart_ = AudioEngine::renderLengths;
		periodUnderruns_ = 0;
		latency_ = {};
		lateAtPeriodStart_ = late;
		engine_late::mark();
	}
}

double Instance::run() {
	return run(config_.seconds);
}

double Instance::run(double seconds) {
	if (!ready_ || stopped_) {
		return 0;
	}
	// A stop asked for (host_stop.h) ends the loop; stop() then ends the instance as it does at the end of its time.
	double const ran = host_main::run(
	    seconds, [this] { housekeeping(When::betweenSlices); }, [this] { housekeeping(When::inAWait); });
	report_.ran += ran;
	return ran;
}

// The stop's order, and how long each step takes at worst. Each step is done before the next begins, so the times add up.
// "No limit" is a wait for a disk or the kernel, which nothing here cuts short.
//   0. The main loop ends, at the end of its slice: 0.1 s (host_main::run()), and what the firmware is in the middle of.
//   1. An export under way is canceled: 10 s for its helper to end by itself (export_job.h), then it is killed; and its
//      folder is removed: the disk, no limit. With no export: nothing.
//   2. The pads that the repeater holds are released, then the song ends: no wait.
//   3. USB MIDI: the keys and pads still held let go, what the engine queued sent, all notes off: no wait. Then the writer
//      and the finder end (a pass; a look at the ports), and what waits goes out: 0.1 s. The ports are closed: the kernel
//      may take 0.05 s for each (push2_rawmidi_tests.cpp), 0.3 s for six. 0.4 s.
//   4. The sound card: 0.1 s for a period that it is asked to take, 0.1 s to play out what it has (host_audio_alsa.cpp): 0.2 s.
//   5. The share, if it is set up: a save just made is copied. 45 s in all, or 10 s of a share that doesn't answer, and 10 s
//      more for the files of a sync dropped (share_sync_engine.h): 55 s.
//   6. The Push 2, its two waits beside each other: 0.7 s for its MIDI (the colors, dark, Live mode; surface_runner.cpp), and
//      1.15 s for its display (0.15 s for the frame under way and a last transfer of 1 s at most; push_screen.h). Then its
//      MIDI port is closed, 0.05 s: 1.2 s. Factory colors just learned are saved: the disk, no limit.
//   7. A WAV take under way is finished, and settings just changed are saved: the disk, no limit.
// With nothing to copy or save, and no export: 0.1 + 0.4 + 0.2 + 1.2 = 1.9 s. That is within the 2 s after which the run
// scripts' guard kills a run (board-pause.sh); and with an export's 10 s and the share's 55 s, 66.9 s, within the 90 s that
// systemd gives the engine service by default. Added up from the limits in the code: no stop was timed.
// The note offs (2, 3) come before the sound and the Push go: they need the engine whole. The Push comes after the sound, so
// that it goes dark when nothing plays any more; the recorder and the settings after the Push, whose buttons could still
// change them.
Report const& Instance::stop() {
	if (stopped_) {
		return report_;
	}
	stopped_ = true;
	report_.stopSignal = host_stop::signalNumber();
	if (ready_) {
		addTiming();
		report_.playing = playbackHandler.isEitherClockActive();
		engine_late::read(report_.late);
	}
	if (std::exchange(exportConfigured_, false)) {
		export_command::shutDown(); // an export under way is canceled first, and its folder is gone
	}
	sayFirstLate(); // unless a status line had it
	host_main::watchForLate(nullptr);
	if (noteRepeat_) {
		note_repeat::uninstall(); // Every pad it holds released
		command_path::uninstall();
	}
	if (report_.playing) {
		playbackHandler.endPlayback();
	}
	if (usbMidi_) {
		// The main loop has ended, so its timer sends nothing more: what the engine queued (the stop's note offs and
		// MIDI Stop) sent now, all notes off for any note still held, the writer stopped, what waits written out
		// (within 100 ms), then the ports closed.
		usb_midi_link::letGo(); // first the keys still down on a port, and the pads
		{
			CriticalSectionGuard guard;
			midiEngine.flushAllQueuedMIDI(guard);
		}
		usb_midi_link::service();
		usbMidi_->allNotesOff();
		usbMidi_->stop();
		usbMidi_->drain(0.1);
		usb_midi_link::uninstall();
		report_.usbMidiFound = usbMidi_->stats().found;
		report_.usbMidiGone = usbMidi_->stats().gone;
		report_.usbMidiDropped = usbMidi_->stats().dropped;
		report_.usbMidiWriter = usbMidi_->writerPolicy();
		report_.usbMidiWriterGivenUp = host_realtime::stats().midiWriterGivenUp;
		report_.usbMidiIn = usbMidi_->stats().inBytes;
		usbMidi_.reset();
	}
	if (ready_) {
		count();
	}
	report_.soundCardOpens = config_.waitForSoundCard ? keeper_.opens() : cardOpen_ ? 1 : 0;
	no_card_timer::tick(true); // the time from here to another instance is nobody's
	keeper_.stop();
	share_sync_engine::finishWaiting(); // a save just made reaches the share before the engine goes
	if (cardOpen_) {
		card_.close();
		cardOpen_ = false;
	}
	report_.audio = host_audio::getStats();
	report_.dividedByZero = host_divide::byZero();
	if (runnerStarted_) {
		report_.shown = surfaceRunner_.stop(); // no combo after this
	}
	if (padLatency_) {
		report_.padLatency = padLatency_->report();
		padLatency_.reset();
	}
	freeze_wait::disable(); // nobody to press the select encoder any more
	if (recorder_) {
		// The card and the surface have stopped: a take running is saved whole (its line logged), and none starts.
		recorder_->shutdown();
		host_audio::setSink(nullptr);
	}
	host_flash::flash().close(); // settings just changed are in their file before the engine goes
	track_outputs::follow(0); // before the meters, whose tap it goes on to
	output_meters::uninstall();
	engine_status::uninstall();
	engine_status::trackOutputOf = nullptr;
	share_sync_engine::configure({}); // its saves no longer noted
	host_main::hurry(false);
	return report_;
}

std::string Report::text() const {
	std::string text;
	if (!songLoaded && !stoppedBeforePlaying) {
		return "the card's song didn't load: nothing played\n";
	}
	if (stoppedBeforePlaying) {
		add(text, "stopped before the song played (%s)\n", host_stop::signalName());
		return text;
	}
	if (config.push2Display) {
		add(text,
		    "push 2 display: %s (opened %u times); %llu frames sent whole in %.1f s (%.2f fps), %llu failed, %llu OLED "
		    "frames from the firmware (%llu replaced while the display was busy), "
		    "%llu PIC bytes lost\n",
		    shown.pushFound ? "found" : "NOT found", shown.displayOpens, (unsigned long long)shown.framesSent,
		    shown.seconds, shown.seconds > 0 ? shown.framesSent / shown.seconds : 0.0,
		    (unsigned long long)shown.framesFailed, (unsigned long long)shown.firmwareFrames,
		    (unsigned long long)shown.framesReplaced, (unsigned long long)shown.picBytesLost);
		add(text,
		    "push 2 midi: %s (opened %u times); in %llu messages, %llu sysex (%llu sysex dropped); out %llu messages, "
		    "%llu sysex, %llu dropped (queue full; shown everything again %llu times), %llu unsent at the stop\n",
		    !config.push2Midi ? "off" : shown.midiFound ? "User Port open" : "NOT found", shown.midiOpens,
		    (unsigned long long)shown.midiIn, (unsigned long long)shown.sysexIn,
		    (unsigned long long)shown.midiInDropped, (unsigned long long)shown.midiOut,
		    (unsigned long long)shown.sysexOut, (unsigned long long)shown.midiOutDropped,
		    (unsigned long long)shown.shownAgain, (unsigned long long)shown.midiOutUnsent);
		add(text,
		    "surface pump: %llu pumps (%.1f per s), worst gap between pumps %.1f ms; woken by the Push between them %llu "
		    "times (%.1f per s)\n",
		    (unsigned long long)shown.pumps, shown.seconds > 0 ? shown.pumps / shown.seconds : 0.0,
		    shown.worstPumpGapSeconds * 1e3, (unsigned long long)shown.readsBetweenPumps,
		    shown.seconds > 0 ? shown.readsBetweenPumps / shown.seconds : 0.0);
	}
	if (config.usbMidi) {
		add(text,
		    "usb midi out: %llu ports found, %llu gone, %llu messages dropped (a port's buffer full); MIDI writer %s, "
		    "given up by the spin guard %u times\n",
		    (unsigned long long)usbMidiFound, (unsigned long long)usbMidiGone, (unsigned long long)usbMidiDropped,
		    usbMidiWriter.empty() ? "never asked" : usbMidiWriter.c_str(), unsigned(usbMidiWriterGivenUp));
		add(text, "usb midi in: %llu bytes read from the ports\n", (unsigned long long)usbMidiIn);
	}
	if (config.hdmiMirror) {
		add(text,
		    "hdmi mirror: shared memory %s; %llu OLED frames from the firmware; the kiosk drew %u pictures in %.1f s "
		    "(%.2f fps)\n",
		    shown.mirrorOpen ? "open" : "NOT open", (unsigned long long)shown.firmwareFrames, shown.kioskDraws,
		    shown.seconds, shown.seconds > 0 ? shown.kioskDraws / shown.seconds : 0.0);
	}
	if (!soundCardStarted) {
		add(text, "sound card %s: never played\n", soundCardName(config.audioDevice).c_str());
	}
	double const peakDB = 20 * std::log10(std::max(audio.peak, 1) / 2147483647.0);
	add(text,
	    "song played %.1f s: engine rendered %llu samples (%.1f s), card played %zu periods, %llu underruns, peak %.1f "
	    "dBFS%s\n",
	    ran, (unsigned long long)rendered, rendered / 44100.0, audio.periods, (unsigned long long)underruns, peakDB,
	    playing ? "" : "; the song was stopped at the end");
	if (soundCardOpens > 1) {
		add(text, "sound card: opened %u times (it went away, or was opened again another way); the periods and the peak are since the last\n",
		    soundCardOpens);
	}
	add(text,
	    "audio routine: %llu calls, %.1f %% of real time, worst call %.0f us, longest gap between calls %.0f us (%.0f "
	    "us on CPU)\n",
	    (unsigned long long)timing.calls, ran > 0 ? 100 * timing.seconds / ran : 0.0, timing.worstSeconds * 1e6,
	    timing.longestGapSeconds * 1e6, timing.longestGapCpuSeconds * 1e6);
	add(text,
	    "engine late: %llu of %llu renders started after the codec had played all that was queued, %llu periods played "
	    "before the engine rendered them, fewest queued %u of %u, %llu near misses; direness max %d, risen from 0 %llu "
	    "times\n",
	    (unsigned long long)late.engineUnderruns, (unsigned long long)late.renders,
	    (unsigned long long)late.latePeriods, (unsigned)late.fewestQueued, (unsigned)engine_late::kRingFrames,
	    (unsigned long long)late.nearMisses, (int)late.direnessMax, (unsigned long long)late.direnessRises);
	add(text,
	    "culls: %llu (%llu hard, %llu soft, %llu under min voices), %llu skipped (culling bypassed); voices culled %llu "
	    "(%llu killed, %llu terminated, %llu released), %llu tried on an audio clip\n",
	    (unsigned long long)late.culls.all(), (unsigned long long)late.culls.hard,
	    (unsigned long long)late.culls.soft, (unsigned long long)late.culls.underMin,
	    (unsigned long long)late.culls.skipped, (unsigned long long)late.culls.voices(),
	    (unsigned long long)late.culls.killed, (unsigned long long)late.culls.terminated,
	    (unsigned long long)late.culls.released, (unsigned long long)late.culls.audioClips);
	if (auto const realtime = host_realtime::stats(); realtime.realtime) {
		add(text,
		    "firmware thread: SCHED_FIFO %d, gave it up %u times (spinning); other real-time threads made ordinary: "
		    "%u\n",
		    host_realtime::kFirmwarePriority, (unsigned)realtime.timesGivenUp, (unsigned)realtime.othersGivenUp);
	}
	else {
		add(text, "firmware thread: ordinary, NOT real-time\n");
	}
	if (dividedByZero.count > 0) {
		add(text, "%u integer divisions by zero, the first at 0x%x\n", (unsigned)dividedByZero.count,
		    (unsigned)dividedByZero.firstAt);
	}
	text += padLatency;
	if (stopSignal != 0) {
		if (std::isfinite(config.seconds)) {
			add(text, "stopped early after %.1f s of %.0f (%s)\n", ran, config.seconds, host_stop::signalName());
		}
		else {
			add(text, "stopped after %.1f s (%s)\n", ran, host_stop::signalName());
		}
	}
	return text;
}

int Report::exitStatus() const {
	if (!songLoaded && !stoppedBeforePlaying) {
		return 1;
	}
	if (!config.waitForSoundCard && !soundCardStarted && !stoppedBeforePlaying) {
		return 1;
	}
	return 0;
}

std::string lateLine(FirstLate const& late) {
	late_moment::Moment const& moment = late.moment;
	std::string line;
	add(line, "first late moment: %.3f s after the start, ", late.upSeconds);
	if (late.cardSeconds) {
		add(line, "%.3f s after the sound card opened, ", *late.cardSeconds);
	}
	if (late.songSeconds) {
		add(line, "%.3f s after the song started", *late.songSeconds);
	}
	else {
		add(line, "before the song started");
	}
	add(line,
	    ": an audio call of %.0f us, %.0f us after the one before it, %.0f us of the two on the CPU; the sound card took "
	    "%u frames meanwhile; %llu late periods; in the %.1f ms up to its end %u page faults (%u from storage), preempted "
	    "%u times; song %s, %d voices",
	    moment.took * 1e6, moment.gap * 1e6, moment.onCpu * 1e6, (unsigned)moment.framesTaken,
	    (unsigned long long)moment.latePeriods, moment.usedOver * 1e3, (unsigned)moment.used.pageFaults,
	    (unsigned)moment.used.fromStorage, (unsigned)moment.used.preempted, late.songPlaying ? "playing" : "stopped",
	    late.voices);
	if (late.syncing) {
		line += ", share sync running";
	}
	if (late.songLoading) {
		line += ", a song loading";
	}
	if (late.cardInUse) {
		line += ", the card in use";
	}
	if (late.timesSpun > 0) {
		add(line, ", the engine's thread made ordinary %u times (spinning)", (unsigned)late.timesSpun);
	}
	return line;
}

std::string statusLine(Figures const& figures) {
	engine_late::Counts const& late = figures.late;
	engine_late::Counts const& before = figures.lateBefore;
	char text[600];
	std::snprintf(text, sizeof(text),
	              "engine up %.0f s: song %s, %s%llu underruns (%llu new), worst audio call %.0f us, audio load %.1f %%; "
	              "engine late %llu (%llu new), late periods %llu (%llu new), fewest queued %u, near misses %llu, "
	              "direness max %d, culls %llu (%llu new: %llu hard, %llu soft, %llu under min), voices culled %llu; "
	              "longest gap between audio calls %.0f us (%.0f us on CPU)",
	              figures.upSeconds, figures.songPlaying ? "playing" : "stopped",
	              figures.soundCardPlaying ? "" : "no sound card, ", (unsigned long long)figures.underruns,
	              (unsigned long long)figures.newUnderruns, figures.worstCallSeconds * 1e6,
	              figures.periodSeconds > 0 ? 100 * figures.audioSeconds / figures.periodSeconds : 0.0,
	              (unsigned long long)late.engineUnderruns,
	              (unsigned long long)(late.engineUnderruns - before.engineUnderruns),
	              (unsigned long long)late.latePeriods, (unsigned long long)(late.latePeriods - before.latePeriods),
	              (unsigned)late.fewestQueued, (unsigned long long)late.nearMisses, (int)late.direnessMaxSinceMark,
	              (unsigned long long)late.culls.all(), (unsigned long long)(late.culls.all() - before.culls.all()),
	              (unsigned long long)(late.culls.hard - before.culls.hard),
	              (unsigned long long)(late.culls.soft - before.culls.soft),
	              (unsigned long long)(late.culls.underMin - before.culls.underMin),
	              (unsigned long long)late.culls.voices(), figures.longestGapSeconds * 1e6,
	              figures.longestGapCpuSeconds * 1e6);
	std::string line = text;
	char const* separator = "; renders of";
	for (size_t i = 0; i < figures.renders.size(); i++) {
		if (figures.renders[i] != 0) {
			bool const last = i + 1 == figures.renders.size(); // 128, the most there are
			add(line, "%s %u-%u%s %u", separator, (unsigned)(i * 16), (unsigned)(i * 16 + (last ? 0 : 15)),
			    *separator == ';' ? " frames" : "", (unsigned)figures.renders[i]);
			separator = ",";
		}
	}
	if (figures.latencySeconds) {
		add(line, "; output latency %.1f ms (%.1f at most)", *figures.latencySeconds * 1e3, figures.longestLatencySeconds * 1e3);
		if (figures.cardPpm) {
			add(line, ", sound card clock %+.1f ppm", *figures.cardPpm);
		}
	}
	if (!figures.wrongRate.empty()) {
		add(line, "; SOUND CARD: %s", figures.wrongRate.c_str());
	}
	if (figures.cardFrames != 0) {
		host_audio::CardWatch::Figures const& watch = figures.cardWatch;
		add(line, "; card buffer %u frames, longest wait %.2f ms (%u over %.2f ms, %u over %.2f)", figures.cardFrames,
		    watch.longestUs * 1e-3, (unsigned)watch.overTwo, host_audio::CardWatch::kLongUs * 1e-3, (unsigned)watch.overThree,
		    host_audio::CardWatch::kVeryLongUs * 1e-3);
		if (watch.leastHeld != host_audio::CardWatch::Figures::kUnknown) {
			add(line, ", at least %d frames left", (int)watch.leastHeld);
		}
	}
	if (figures.cardReads) {
		using host_card::ReadTimes;
		ReadTimes::Figures const& reads = *figures.cardReads;
		if (reads.count == 0) {
			line += "; no card reads";
		}
		else {
			add(line, "; %u card reads, mean %.2f ms, longest %.2f ms", (unsigned)reads.count,
			    reads.totalUs * 1e-3 / reads.count, reads.longestUs * 1e-3);
			separator = " (";
			for (size_t i = 0; i < reads.spread.size(); i++) {
				if (reads.spread[i] != 0) {
					bool const over = i == ReadTimes::kUpToUs.size();
					add(line, "%s%u %s %g%s", separator, (unsigned)reads.spread[i], over ? "over" : "up to",
					    ReadTimes::kUpToUs[over ? i - 1 : i] * 1e-3, *separator == ' ' ? " ms" : "");
					separator = ", ";
				}
			}
			add(line, "), %u waited for", (unsigned)reads.waitedFor);
		}
	}
	separator = "; the longest a command held the engine's thread:";
	for (size_t i = 0; i < figures.commands.size(); i++) {
		command_times::Time const& time = figures.commands[i];
		if (time.count != 0) {
			add(line, "%s %s %.0f us (%u, mean %.0f us)", separator, command_times::nameOf(command_times::What(i)),
			    time.longest * 1e6, (unsigned)time.count, time.seconds / time.count * 1e6);
			separator = ",";
		}
	}
	if (figures.dividedByZero.count > 0) {
		add(line, "; %u integer divisions by zero, the first at 0x%x", (unsigned)figures.dividedByZero.count,
		    (unsigned)figures.dividedByZero.firstAt);
	}
	return line;
}

} // namespace deluq
