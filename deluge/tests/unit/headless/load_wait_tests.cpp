// While a loaded song waits for the playing one's loop to end, or a stem is recorded, the firmware waits inside one of its
// tasks (yield()), and the main loop's slices, between which the host does its own work, don't end. The host's work goes on
// all the same (host_main::run()'s inAWait): the sound card is looked for, a clean stop is heard, the engine's status is
// said; but no step of the share sync, which would read and write the card in the middle of a load.
#include "CppUTest/TestHarness.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "deluq_instance.h"
#include "engine_status.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "extern.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "host_audio.h"
#include "host_card.h"
#include "host_main.h"
#include "host_stop.h"
#include "model/action/action_logger.h"
#include "model/sample/sample_recorder.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/sound/sound_instrument.h"
#include "processing/stem_export/stem_export.h"
#include "sampled_song.h"
#include "scheduler_api.h"
#include "serial_ports.h"
#include "share_sync_engine.h"
#include "simulated_song_wait.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace sampled_song;

namespace {
char const* const kPlays = "SONGS/WAITA.XML";
char const* const kNext = "SONGS/WAITB.XML"; ///< The one after it in the folder

double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// What a test does on the firmware's thread while its task waits: called about every 10 ms, with the seconds since the wait
// began. SongWaitLoop limits a song's simulated waits. Real waits, and a stem export's, are stopped here after kTooLong.
constexpr double kTooLong = 6;
struct Watch {
	std::function<bool()> waiting;
	std::function<void(double)> step;
	double since = 0;
	bool scripted = false; ///< The commands and the song run in simulated time
	bool over = false;     ///< The wait has ended
	bool tooLong = false;  ///< It was ended here
} watch;

void look() {
	if (watch.over || !watch.waiting()) {
		return;
	}
	double const now = watch.scripted ? getSystemTime() : nowSeconds();
	if (watch.since == 0) {
		watch.since = now;
	}
	double const waited = now - watch.since;
	if ((!watch.scripted || stemExport.processStarted) && waited > kTooLong) {
		if (!watch.tooLong) {
			watch.tooLong = true;
			if (stemExport.processStarted) {
				stemExport.stopStemExportProcess();
			}
			else if (audioRecorder.recorder != nullptr) {
				audioRecorder.recorder->abort();
			}
			else {
				playbackHandler.endPlayback();
			}
			host_stop::request();
		}
		return;
	}
	watch.step(waited);
}

/// The scheduler's clock counts how often it is looked at, 20 us for each look: what a task does takes as long on any machine.
/// Not SimulatedTime, whose clock all but stands still inside a task: a stem rendered ahead is rendered until 0.7 ms have
/// passed. And what is written isn't put on the disk at once, as the firmware looks at the clock while it waits for that.
class TimeByLooks {
public:
	TimeByLooks() {
		looks_ = 0;
		host_os_timers::setClock([]() -> uint64_t { return ++looks_ * (DELUGE_CLOCKS_PER / 50000); });
		host_card::holdFlushes(true);
	}
	~TimeByLooks() {
		host_card::holdFlushes(false);
		host_os_timers::setClock(nullptr);
	}
	TimeByLooks(TimeByLooks const&) = delete;
	TimeByLooks& operator=(TimeByLooks const&) = delete;

private:
	static inline std::atomic<uint64_t> looks_{0};
};

bool armed() {
	return isUIModeActive(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED);
}

using command_path::SwitchTrack;
using What = SwitchTrack::What;

/// Asks for a track of the song's to be muted or soloed, as the Push does. Tracks are counted from the song's last output:
/// as the grid's columns are, and the strips.
void ask(int track, What what, int columns = SwitchTrack::kNotSaid) {
	auto& commands = command_path::queue();
	CHECK(commands.post(SwitchTrack{.window = 0, .strip = track, .what = what, .seen = {.columns = columns}},
	                    commands.song(), serial_ports::picBytesRead()));
}
Clip* clipOf(int track) {
	engine_status::Status status{};
	engine_status::collect(status);
	Output* output = currentSong->firstOutput;
	for (int i = 0; i < status.grid[track]; i++) {
		output = output->next;
	}
	return output->getActiveClip();
}
} // namespace

TEST_GROUP(LoadWait) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	bool there = true;  ///< The sound card is plugged in
	bool sound = false; ///< It plays, to nowhere; or it takes nothing, and the engine's time stands still
	int opens = 0;      ///< Tries to open it
	bool open = false;
	std::vector<std::string> said;
	std::filesystem::path share;
	int tracks = 1; ///< In each song

	void setup() override { watch = {}; }
	void teardown() override {
		host_stop::reset();
		command_path::uninstall();
		if (card && playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		if (!share.empty()) {
			std::filesystem::remove_all(share); // this test's own, from mkdtemp()
		}
	}
	deluq::Config config() {
		deluq::Config made;
		made.soundCard = {.open =
		                      [this](std::string& whyNot) {
			                      opens++;
			                      whyNot = "No such device";
			                      open = there && (!sound || host_audio::start("null"));
			                      return open;
		                      },
		                  .lost = [this] { return !there; },
		                  .close =
		                      [this] {
			                      open = false;
			                      if (sound) {
				                      host_audio::stop();
			                      }
		                      }};
		made.soundCardRetrySeconds = 0.2;
		made.log = [this](std::string const& line) { said.push_back(line); };
		return made;
	}
	/// Two songs on the card, a loop of 2 s, with this many tracks; the first loaded.
	void songs() {
		mountTheCard();
		SongFile file(120);
		for (int i = 0; i < tracks; i++) {
			file.synth("type=\"sine\"", "", SongFile::row(60 + i, {{0, 96}}), 384);
		}
		std::string const text = file.text();
		writeCardFile(kPlays, text.data(), text.size());
		writeCardFile(kNext, text.data(), text.size());
		loadSong(kPlays);
	}
	/// Keep the instance's housekeeping in the wait. Card removal and stop timing need the real clock.
	void runWait(deluq::Instance& instance, TaskID looker) {
		std::optional<SongWaitLoop> player;
		if (watch.scripted) {
			host_audio::stop();
			player.emplace();
		}
		instance.run(20);
		removeTask(looker);
		if (player) {
			player->checkWait();
			player.reset();
			CHECK(host_audio::start("null")); // the instance plays on after the swap
		}
	}
	/// The instance plays the first song, the MIDI command loads the next, and step is called while that waits. The run ends
	/// once the load has.
	void playIntoTheWait(deluq::Instance& instance, std::function<void(double)> step) {
		songs();
		command_path::install(); // as an instance with a Push does; this one has none
		instance.run(0.3); // the card found, and the song started
		CHECK(playbackHandler.isEitherClockActive());
		watch.waiting = &armed;
		watch.step = std::move(step);
		TaskID const looker = addRepeatingTask(&look, 45, 0.005, 0.01, 0.02, "look", RESOURCE_NONE);
		addOnceTask(
		    [] {
			    loadSongUI.queueLoadNextSongIfAvailable(1);
			    watch.over = true;
			    host_stop::request(); // the run has shown what it is to
		    },
		    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		runWait(instance, looker);
		CHECK(watch.since != 0); // it did wait
	}
};

// HAZE in the wait is the song's that plays on (docs/ux/push-haze.md section 7): a track turned up on the Mix page, a mode
// chosen, and a freeze, told to the screens as ever. The new song starts unfrozen and with none of it, and a hold of Convert
// that is let go only then changes nothing in it.
TEST(LoadWait, HazeInTheWaitIsTheOldSongs) {
	if (!card) {
		return;
	}
	watch.scripted = true;
	sound = true;
	auto options = config();
	options.push2Display = true; // which installs the status
	deluq::Instance instance(options);
	auto const ask = [](command_path::Command const& command) {
		auto& commands = command_path::queue();
		CHECK(commands.post(command, commands.song(), serial_ports::picBytesRead()));
	};
	static engine_status::Status status;
	int asked = 0;
	int number = -1;
	bool frozen = false;
	playIntoTheWait(instance, [&](double waited) {
		if (asked == 0) {
			asked = 1;
			command_path::install(); // as an instance with a Push does; this one has none
			ask(command_path::TurnParam{.window = 0, .strip = 0, .param = command_path::Param::haze, .steps = 500});
			ask(command_path::ChooseHaze{1});
		}
		else if (asked == 1 && waited > 0.15) {
			asked = 2;
			ask(command_path::FreezeHaze{true});
		}
		else if (asked == 2 && waited > 0.3 && engine_status::read(status)) {
			asked = 3;
			CHECK_EQUAL(128, int(status.haze.trackSends[0]));
			CHECK_EQUAL(1, int(status.haze.mode));
			frozen = status.haze.frozen;
			number = status.haze.songNumber;
		}
	});
	CHECK_EQUAL(3, asked);
	CHECK_TRUE(frozen);
	STRCMP_EQUAL("WAITB", currentSong->name.get());
	host_stop::reset();
	ask(command_path::FreezeHaze{false}); // Convert let go
	instance.run(0.2);
	engine_status::collect(status);
	CHECK_FALSE(status.haze.frozen);
	CHECK_FALSE(status.haze.sends);
	CHECK_EQUAL(0, int(status.haze.mode));
	CHECK(number != int(status.haze.songNumber));
	command_path::uninstall();
	instance.stop();
}

// The sound card is unplugged while the next song waits, and the engine's time stands still with it: that song could never
// start. The card is looked for all the same, and once it is back the song starts.
TEST(LoadWait, ACardThatGoesAwayInTheWaitIsFoundAgain) {
	if (!card) {
		return;
	}
	sound = true;
	deluq::Instance instance(config());
	bool closed = false;
	playIntoTheWait(instance, [&](double waited) {
		if (opens == 1) {
			there = false;
		}
		closed = closed || !open;
		there = there || waited > 0.8;
	});
	CHECK(closed);
	CHECK(opens >= 3); // not there twice, and then it was
	CHECK_FALSE(watch.tooLong);
	CHECK(watch.over);
	STRCMP_EQUAL("WAITB", currentSong->name.get());
	CHECK(playbackHandler.isEitherClockActive());
	instance.stop();
}

// A stop asked for while the next song waits ends the run at once, not at the loop's end, which here never comes. What a
// stop does otherwise is done: the sound card closed, the saves still waiting copied into the share. In the wait itself
// nothing was.
TEST(LoadWait, AStopInTheWaitIsHeardAndFinishesTheSaves) {
	if (!card) {
		return;
	}
	char name[] = "/tmp/deluq-wait-XXXXXX";
	CHECK(mkdtemp(name) != nullptr);
	share = name;
	auto options = config();
	options.share = share;
	deluq::Instance instance(options);
	for (int i = 0; i < 200 && (share_sync_engine::busy() || share_sync_engine::savesWaiting()); i++) {
		instance.run(0.05); // the card's files, copied into the share after the start
	}
	double askedAt = 0;
	bool keptWaiting = true;
	playIntoTheWait(instance, [&](double waited) {
		keptWaiting = keptWaiting && share_sync_engine::savesWaiting();
		if (waited > 1.5 && askedAt == 0) { // longer than the share sync waits for the card to be quiet
			askedAt = nowSeconds();
			host_stop::request();
		}
	});
	double const took = nowSeconds() - askedAt;
	CHECK_FALSE(watch.tooLong);
	CHECK(askedAt != 0);
	CHECK(took < 1);
	CHECK(keptWaiting);
	auto const result = instance.stop();
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK_FALSE(open);
	CHECK_EQUAL(0, result.exitStatus());
	CHECK(std::filesystem::exists(share / kNext));
}

// The horizontal encoder held adds its bit to the UI mode: the wait goes on, and a stop ends it all the same.
TEST(LoadWait, AStopInTheWaitIsHeardWithTheEncoderHeld) {
	if (!card) {
		return;
	}
	deluq::Instance instance(config());
	double askedAt = 0;
	playIntoTheWait(instance, [&](double waited) {
		if (askedAt == 0) {
			askedAt = nowSeconds();
			Buttons::buttonAction(deluge::hid::button::X_ENC, true, false);
			CHECK(isUIModeActive(UI_MODE_HOLDING_HORIZONTAL_ENCODER_BUTTON));
		}
		else if (waited > 0.3 && !host_stop::requested()) {
			askedAt = nowSeconds();
			host_stop::request();
		}
	});
	double const took = nowSeconds() - askedAt;
	Buttons::buttonAction(deluge::hid::button::X_ENC, false, false);
	CHECK_FALSE(watch.tooLong);
	CHECK(took < 1);
	STRCMP_EQUAL("WAITB", currentSong->name.get());
	CHECK_EQUAL(0, instance.stop().exitStatus());
}

// The engine's status is said ten times a second in the wait too, as it is otherwise, for the Push's and the HDMI screen's
// position. It was once a second.
TEST(LoadWait, TheStatusIsSaidAsOftenAsEver) {
	if (!card) {
		return;
	}
	auto options = config();
	options.push2Display = true; // which installs the status
	deluq::Instance instance(options);
	int seen = 0;
	int32_t last = -1;
	playIntoTheWait(instance, [&](double waited) {
		static engine_status::Status status;
		currentSong->songGridScrollX++; // what it says is new each time
		if (engine_status::read(status) && std::exchange(last, status.gridScroll) != status.gridScroll) {
			seen++;
		}
		if (waited > 2) {
			host_stop::request();
		}
	});
	instance.stop();
	CHECK_COMPARE(seen, >=, 15);
	CHECK_COMPARE(seen, <=, 25);
}

// A stop while the firmware exports its stems cancels the export, as Back does, and the stem under way is a whole file. Not
// by the clock: the seconds were the disk's. A stem's end is put on it in dozens of flushes, and with 50 ms for each, as a
// busy disk may take, the stop took 4 s and more.
TEST(LoadWait, AStopEndsAStemExport) {
	if (!card) {
		return;
	}
	for (bool const offline : {true, false}) { // rendered ahead, or as it plays: with no sound card that stands still
		watch = {};
		deluq::Instance instance(config());
		songs();
		instance.run(0.3);
		watch.scripted = true;
		std::optional<TimeByLooks> time(std::in_place);
		bool const was = std::exchange(stemExport.renderOffline, offline);
		watch.waiting = [] { return stemExport.processStarted && audioRecorder.recordingSource > AudioInputChannel::NONE; };
		double askedAt = 0;
		watch.step = [&](double /*waited*/) { // at once: rendered ahead, a stem doesn't take long
			if (askedAt == 0) {
				askedAt = getSystemTime();
				host_stop::request();
			}
		};
		TaskID const looker = addRepeatingTask(&look, 45, 0.005, 0.01, 0.02, "look", RESOURCE_NONE);
		addOnceTask(
		    [] {
			    stemExport.startStemExportProcess(StemExportType::CLIP);
			    watch.over = true;
		    },
		    100, 0, "export", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		instance.run(20);
		double const took = getSystemTime() - askedAt;
		printf("\na stop ended the export after %.2f s (%s)", took, offline ? "rendered ahead" : "as it plays");
		removeTask(looker);
		time.reset();
		stemExport.renderOffline = was;
		CHECK(askedAt != 0);
		CHECK_FALSE(watch.tooLong);
		CHECK(watch.over);
		CHECK(took < 4); // up to a second for samples that don't come, and what was recorded is written
		CHECK_FALSE(stemExport.processStarted);
		CHECK(audioRecorder.recorder == nullptr);
		CHECK(playbackHandler.recording == RecordingMode::OFF);
		CHECK_EQUAL(0, instance.stop().exitStatus());
		host_stop::reset();
	}
}

// A take is under way in the song that plays as the stop comes: its file is left on the card, as after any other stop. As
// a song's load goes on, the firmware deletes the file of a take given up.
TEST(LoadWait, AStopInTheWaitLeavesATakesFileAsAnyStopDoes) {
	if (noRealCard()) {
		return;
	}
	char const* const folder = "SAMPLES/CLIPS/TEMP/DELUQTST";
	auto const take = [folder] {
		DIR dir;
		FILINFO info;
		std::string found;
		if (f_opendir(&dir, folder) == FR_OK) {
			while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
				found = std::string(folder) + "/" + info.fname;
			}
			f_closedir(&dir);
		}
		return found;
	};
	sound = true;
	uint32_t const saves = std::exchange(SampleRecorder::millisecondsBetweenSaves, 200);
	for (bool const inTheWait : {false, true}) {
		watch = {};
		deluq::Instance instance(config());
		songs(); // one for the MIDI command
		loadSong(SongFile(120)
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 384 * 8}}), 384 * 8)
		             .audioClip("", 0, 0, 384 * 8, "isArmedForRecording=\"1\"",
		                        "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
		instance.run(0.3);
		playbackHandler.endPlayback();
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		instance.run(1.5);
		auto const recording = [] {
			auto& clips = currentSong->sessionClips;
			return clips.getClipAtIndex(clips.getNumElements() - 1)->getCurrentlyRecordingLinearly();
		};
		CHECK(recording());
		bool stillRecording = !inTheWait;
		watch.waiting = &armed;
		command_path::install();
		int64_t startsAt = 0;
		bool moved = false;
		watch.step = [&](double waited) {
			if (startsAt == 0) { // Mute leaves a take alone here: to end it takes a launch, and the next is the new song's
				startsAt = session.launchEventAtSwungTickCount;
				for (int i = 0; i < int(currentSong->sessionClips.getNumElements()); i++) {
					if (clipOf(i)->getCurrentlyRecordingLinearly()) {
						ask(i, What::mute);
					}
				}
			}
			moved = moved || session.launchEventAtSwungTickCount != startsAt;
			if (waited > 0.3 && !host_stop::requested()) {
				stillRecording = recording();
				host_stop::request();
			}
		};
		TaskID const looker = addRepeatingTask(&look, 45, 0.005, 0.01, 0.02, "look", RESOURCE_NONE);
		if (inTheWait) {
			addOnceTask(
			    [] {
				    loadSongUI.queueLoadNextSongIfAvailable(1);
				    watch.over = true;
				    host_stop::request();
			    },
			    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		}
		instance.run(inTheWait ? 20 : 0.3);
		removeTask(looker);
		CHECK_EQUAL(inTheWait, watch.over);
		CHECK_FALSE(watch.tooLong);
		CHECK(stillRecording);
		CHECK_FALSE(moved);
		instance.stop();
		host_stop::reset();
		playbackHandler.recording = RecordingMode::OFF;
		std::string const file = take();
		CHECK(!file.empty());
		std::string const wav = readCardFile(file);
		CHECK(wav.starts_with("RIFF"));
		CHECK(wav.size() > 44100 * 3); // a second of it, at 24 bits, at the least
		host_main::run(0.2); // the engine of the next test goes on, and lets go of the recording
		loadSong(kNext);
		host_main::run(0.2);
		f_unlink(file.c_str());
	}
	SampleRecorder::millisecondsBetweenSaves = saves;
}

// A sample being recorded into a synth (the sample browser's Record), which waits in the same way: a stop ends it as Record
// does, and its file is whole. With no sound card too, where nothing more is recorded. (Not on a card of small clusters: in
// a wait the firmware writes a cluster every 50 ms, which of 512 bytes takes ten seconds for this one.)
TEST(LoadWait, AStopEndsASampleBeingRecorded) {
	if (noRealCard()) {
		return;
	}
	for (bool const withSound : {true, false}) {
		watch = {};
		opens = 0;
		sound = true;
		there = true;
		deluq::Instance instance(config());
		songs();
		instance.run(0.3);
		playbackHandler.endPlayback();
		watch.waiting = [] { return isUIOpen(&audioRecorder); };
		double askedAt = 0;
		watch.step = [&](double waited) {
			there = withSound || waited < 0.3;
			if (waited > 0.6 && askedAt == 0) {
				askedAt = nowSeconds();
				host_stop::request();
			}
		};
		TaskID const looker = addRepeatingTask(&look, 45, 0.005, 0.01, 0.02, "look", RESOURCE_NONE);
		addOnceTask(
		    [] {
			    Clip* const clip = currentSong->sessionClips.getClipAtIndex(0);
			    auto* const synth = static_cast<SoundInstrument*>(clip->output);
			    currentSong->setCurrentClip(clip);
			    changeRootUI(&instrumentClipView);
			    soundEditor.currentSound = synth;
			    soundEditor.currentSourceIndex = 0;
			    soundEditor.currentSource = &synth->sources[0];
			    soundEditor.currentMultiRange = synth->sources[0].getOrCreateFirstRange();
			    if (openUI(&audioRecorder)) {
				    audioRecorder.process();
			    }
			    watch.over = true;
			    host_stop::request();
		    },
		    100, 0, "sample", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		instance.run(20);
		double const took = nowSeconds() - askedAt;
		removeTask(looker);
		CHECK(askedAt != 0);
		CHECK_FALSE(watch.tooLong);
		CHECK(watch.over);
		CHECK(took < 4); // up to a second for samples that don't come, and the emulated board is slow
		CHECK(audioRecorder.recorder == nullptr);
		instance.stop();
		host_stop::reset();
	}
}

namespace {
/// The tracks that play, one character each: "101" with the middle one silent.
std::string playing() {
	engine_status::Status status{};
	engine_status::collect(status);
	std::string all;
	for (int i = 0; i < status.gridCount; i++) {
		all += currentSong->isClipActive(clipOf(i)) ? '1' : '0';
	}
	return all;
}
/// What the Push's lights and the HDMI strips are drawn from, as last published: a letter a track, - on, m off, s soloed.
std::string told() {
	engine_status::Status status{};
	std::string all;
	if (engine_status::read(status)) {
		for (int i = 0; i < status.gridCount; i++) {
			auto const& track = status.tracks[status.grid[i]];
			all += track.soloed ? 's' : track.off ? 'm' : '-';
		}
	}
	return all;
}
/// How far two places in the loop are apart, in ticks.
int apart(int a, int b) {
	int const d = std::abs(a - b) % 384;
	return std::min(d, 384 - d);
}

/// Does one thing after another in the wait, 60 ms apart: long enough for a command to be done, and published.
struct Script {
	std::vector<std::function<void()>> steps;
	size_t next = 0;
	void operator()(double waited) {
		if (next < steps.size() && waited >= 0.06 * double(next + 1)) {
			steps[next++]();
		}
	}
	[[nodiscard]] bool finished() const { return next == steps.size(); }
};

/// The song that came after the wait, as its file has it.
void checkTheNewSongIsUntouched(int tracks) {
	STRCMP_EQUAL("WAITB", currentSong->name.get());
	LONGS_EQUAL(tracks, currentSong->sessionClips.getNumElements());
	CHECK_FALSE(currentSong->getAnyClipsSoloing());
	for (int i = 0; i < tracks; i++) {
		Clip const* const clip = currentSong->sessionClips.getClipAtIndex(i);
		CHECK_TRUE(clip->activeIfNoSolo);
		CHECK_FALSE(clip->soloingInSessionMode);
		CHECK(clip->armState == ArmState::OFF);
	}
	POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
	POINTERS_EQUAL(nullptr, actionLogger.firstAction[AFTER]);
}
} // namespace

// Mute and Solo in the wait are the old song's, which plays on: at once, told to the Push and the HDMI screen, and as they
// are outside the wait. The new song starts when it was to, and has none of it: not at the loop's end, nor by a stop.
TEST(LoadWait, MuteAndSoloInTheWaitAreTheOldSongs) {
	if (!card) {
		return;
	}
	for (bool const stopped : {false, true}) {
		watch = {};
		watch.scripted = true;
		sound = true;
		tracks = 3;
		auto options = config();
		options.push2Display = true; // which installs the status
		deluq::Instance instance(options);
		std::vector<std::string> seen;
		int64_t startsAt = 0;
		bool moved = false;
		int off = 0;
		auto const look = [&] {
			seen.push_back(playing() + told());
			moved = moved || session.launchEventAtSwungTickCount != startsAt;
			off = std::max(off, playing()[0] == '1' && playing()[1] == '1'
			                        ? apart(clipOf(0)->getLivePos(), clipOf(1)->getLivePos())
			                        : 0);
		};
		uint32_t oldSong = 0;
		Script script{{
		    [&] {
			    oldSong = command_path::queue().song();
			    startsAt = session.launchEventAtSwungTickCount;
			    ask(0, What::mute);
		    },
		    [&] { look(), ask(0, What::mute); },
		    [&] { look(), ask(1, What::solo); },
		    [&] { look(), ask(1, What::mute); }, // ends the solo
		    [&] { look(), ask(2, What::mute); },
		    [&] { look(), ask(0, What::solo); },
		    [&] { look(), ask(1, What::solo); }, // both
		    [&] { look(), ask(0, What::solo); },
		    [&] { look(), ask(0, What::mute); }, // behind the other's solo: nothing to hear yet
		    [&] {
			    look();
			    if (stopped) {
				    host_stop::request();
			    }
		    },
		}};
		playIntoTheWait(instance, [&](double waited) { script(waited); });
		CHECK(script.finished());
		CHECK_FALSE(watch.tooLong);
		std::vector<std::string> const expected{"011m--", "111---", "010-s-", "111---", "110--m",
		                                        "100s-m", "110ssm", "010-sm", "010msm"};
		LONGS_EQUAL(expected.size(), seen.size());
		for (size_t i = 0; i < expected.size(); i++) {
			STRCMP_EQUAL(expected[i].c_str(), seen[i].c_str());
		}
		CHECK_FALSE(moved);
		CHECK_COMPARE(off, <=, 1); // in step
		CHECK_EQUAL(!stopped, playbackHandler.isEitherClockActive());
		checkTheNewSongIsUntouched(3);
		// One asked for on the old song that comes only now is forgotten
		host_stop::reset();
		CHECK(command_path::queue().post(SwitchTrack{.window = 0, .strip = 0, .what = What::solo}, oldSong,
		                                 serial_ports::picBytesRead()));
		instance.run(0.1);
		checkTheNewSongIsUntouched(3);
		instance.stop();
		host_stop::reset();
	}
}

// Every track muted, the wait goes on in silence, and one switched on again, or soloed, plays at once, from where it would be:
// its loop ends as the new song starts. The firmware's own code would swap the songs in the middle of it, or have the track
// wait for the launch, which is the new song's.
TEST(LoadWait, ATrackComesBackInTheWaitWhereNothingPlays) {
	if (!card) {
		return;
	}
	watch.scripted = true;
	sound = true;
	tracks = 2;
	deluq::Instance instance(config());
	std::vector<std::string> seen;
	int64_t startsAt = 0;
	bool moved = false;
	int off = 0;
	auto const look = [&](int track) {
		seen.push_back(playing());
		moved = moved || session.launchEventAtSwungTickCount != startsAt;
		if (track >= 0) {
			int const left = int(startsAt - playbackHandler.getActualSwungTickCount());
			off = std::max(off, apart(clipOf(track)->getLivePos() + left, 384));
		}
	};
	Script script{{
	    [&] {
		    startsAt = session.launchEventAtSwungTickCount;
		    ask(0, What::mute);
		    ask(1, What::mute);
	    },
	    [&] { look(-1), ask(0, What::mute); },
	    [&] { look(0), ask(0, What::mute); },
	    [&] { look(-1), ask(1, What::solo); },
	    [&] { look(1), ask(1, What::solo); },
	    [&] { look(-1); },
	}};
	playIntoTheWait(instance, [&](double waited) { script(waited); });
	CHECK(script.finished());
	CHECK_FALSE(watch.tooLong);
	std::vector<std::string> const expected{"00", "10", "00", "01", "00"};
	LONGS_EQUAL(expected.size(), seen.size());
	for (size_t i = 0; i < expected.size(); i++) {
		STRCMP_EQUAL(expected[i].c_str(), seen[i].c_str());
	}
	CHECK_FALSE(moved);
	CHECK_COMPARE(off, <=, 1);
	CHECK(playbackHandler.isEitherClockActive());
	checkTheNewSongIsUntouched(2);
	instance.stop();
}

// A song that played its arrangement goes on in the wait with the clips that are the arrangement's alone, which are in no
// section and not among the session's: Solo silences them too, and brings them back.
TEST(LoadWait, SoloInTheWaitSilencesTheArrangementsOwnClips) {
	if (!card) {
		return;
	}
	watch.scripted = true;
	sound = true;
	tracks = 2;
	deluq::Instance instance(config());
	std::vector<std::string> seen;
	int off = 0;
	auto const look = [&] {
		seen.push_back(playing());
		if (seen.back() == "11") {
			off = std::max(off, apart(clipOf(0)->getLivePos(), clipOf(1)->getLivePos()));
		}
	};
	Script script{{
	    [&] {
		    Clip* const clip = clipOf(0);
		    currentSong->sessionClips.deleteAtIndex(currentSong->sessionClips.getIndexForClip(clip));
		    CHECK(currentSong->arrangementOnlyClips.insertClipAtIndex(clip, 0) == Error::NONE);
		    clip->section = 255;
		    ask(1, What::solo);
	    },
	    [&] { look(), ask(0, What::solo); },
	    [&] { look(), ask(1, What::solo); }, // the other's solo stays
	    [&] { look(), ask(0, What::solo); },
	    [&] { look(), ask(0, What::mute); },
	    [&] { look(), ask(0, What::mute); },
	    [&] { look(); },
	}};
	playIntoTheWait(instance, [&](double waited) { script(waited); });
	CHECK(script.finished());
	std::vector<std::string> const expected{"01", "11", "10", "11", "01", "11"};
	LONGS_EQUAL(expected.size(), seen.size());
	for (size_t i = 0; i < expected.size(); i++) {
		STRCMP_EQUAL(expected[i].c_str(), seen[i].c_str());
	}
	CHECK_COMPARE(off, <=, 1);
	checkTheNewSongIsUntouched(2);
	instance.stop();
}

// The sound card unplugged in the wait and back: the old song's mute and solo are as they were.
TEST(LoadWait, MuteAndSoloStayWhileTheCardIsAway) {
	if (!card) {
		return;
	}
	sound = true;
	tracks = 3;
	deluq::Instance instance(config());
	bool closed = false;
	std::string before, away, back;
	playIntoTheWait(instance, [&, stage = 0](double waited) mutable {
		if (stage == 0) {
			ask(0, What::mute);
			ask(1, What::solo);
			stage = 1;
		}
		else if (stage == 1 && waited > 0.1) {
			before = playing();
			there = false;
			stage = 2;
		}
		else if (stage == 2 && !open) {
			closed = true;
			away = playing();
			ask(1, What::solo); // and they work without it
			stage = 3;
		}
		else if (stage == 3 && waited > 0.8) {
			there = true;
			stage = 4;
		}
		else if (stage == 4 && open) {
			back = playing();
			stage = 5;
		}
	});
	CHECK(closed);
	STRCMP_EQUAL("010", before.c_str());
	STRCMP_EQUAL("010", away.c_str());
	STRCMP_EQUAL("011", back.c_str());
	CHECK_FALSE(watch.tooLong);
	checkTheNewSongIsUntouched(3);
	instance.stop();
}

// Muted and soloed while the next song is read, which then can't be loaded: asked for on the song that plays on, so it is
// that one's, as those from before are.
TEST(LoadWait, ALoadThatFailsLeavesMuteAndSoloAsThePlayerDid) {
	if (!card) {
		return;
	}
	tracks = 2;
	songs();
	std::string astray = SongFile().audioClip("", 0, 0, 384).text(); // a clip on a track there isn't
	std::string const track = "trackName=\"AUDIO1\"";
	astray.replace(astray.find(track), track.size(), "trackName=\"NOBODY\"");
	writeCardFile(kNext, astray.data(), astray.size());
	command_path::install();
	host_main::run(0.1);
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	ask(0, What::solo);
	ask(1, What::solo);
	host_main::run(0.1);
	Clip* const first = clipOf(0);
	Clip* const second = clipOf(1);
	CHECK_TRUE(second->soloingInSessionMode);
	Song const* const plays = currentSong;
	addOnceTask(
	    [] {
		    ask(1, What::solo); // done once the load has given up: the card is busy till then
		    loadSongUI.queueLoadNextSongIfAvailable(1);
	    },
	    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	host_main::run(0.5);
	POINTERS_EQUAL(plays, currentSong);
	CHECK(getRootUI() != nullptr);
	CHECK_TRUE(first->soloingInSessionMode);
	CHECK_FALSE(second->soloingInSessionMode);
	CHECK_TRUE(currentSong->isClipActive(first));
	CHECK_FALSE(currentSong->isClipActive(second));
	CHECK(playbackHandler.isEitherClockActive());
}

// A load first deletes the tracks of the song that plays that don't sound, and the strips of the others move up. A key
// pressed before the Push has been told is no other track's: it does nothing, and the next is the track's it stands for.
TEST(LoadWait, AKeyPressedAsTheStripsMoveIsNoOtherTracks) {
	if (!card) {
		return;
	}
	watch.scripted = true;
	sound = true;
	tracks = 3;
	auto options = config();
	options.push2Display = true; // which installs the status
	deluq::Instance instance(options);
	songs();
	command_path::install();
	instance.run(0.3);
	ask(0, What::mute);
	instance.run(0.3); // it is silent
	STRCMP_EQUAL("011", playing().c_str());
	std::vector<std::string> seen;
	Script script{{
	    [&] { seen.push_back(playing() + told()), ask(1, What::mute, 2); },
	    [&] { seen.push_back(playing() + told()); },
	}};
	watch.waiting = &armed;
	watch.step = [&](double waited) { script(waited); };
	TaskID const looker = addRepeatingTask(&look, 45, 0.005, 0.01, 0.02, "look", RESOURCE_NONE);
	addOnceTask(
	    [] {
		    ask(1, What::mute, 3);
		    loadSongUI.queueLoadNextSongIfAvailable(1);
		    watch.over = true;
		    host_stop::request();
	    },
	    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	runWait(instance, looker);
	CHECK(script.finished());
	LONGS_EQUAL(2, seen.size());
	STRCMP_EQUAL("11--", seen[0].c_str());
	STRCMP_EQUAL("10-m", seen[1].c_str());
	checkTheNewSongIsUntouched(3);
	instance.stop();
}
