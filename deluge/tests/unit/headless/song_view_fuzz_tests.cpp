// The song view and the arranger under random presses, in simulated time: some hundred short songs a minute, one after
// another, of synths' clips and audio clips that play or wait to record. Takes, clones, deletions, solos and mutes, undo and
// redo, with a pad held or not. After each doing the song's clips are checked. It finds in minutes what the stress test
// (stress_tests.cpp), which is a whole evening's playing in real time, meets once in hours: engine patches 0073 to 0078.
//
// Runs only with FUZZ_SEED, by scripts/song-view-fuzz.sh; FUZZ_SECONDS, how long, 60 by default. Everything is one thread in
// simulated time, so a seed does the same each time. A stop prints the last doings, the clips after each, and a trace.
// Needs a card of large clusters (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "command_path_engine.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/root_ui.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "host_failure.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample_recorder.h"
#include "playback/mode/session.h"
#include <csignal>
#include <deque>
#include <execinfo.h>
#include <random>
#include <unistd.h>

using namespace sampled_song;
using namespace deluge::hid::button;

namespace {
std::deque<std::string> doings; ///< The last ones, and the clips after each
void say(std::string const& what) {
	doings.push_back(what);
	if (doings.size() > 60) {
		doings.pop_front();
	}
}
[[noreturn]] void stop(char const* why) {
	printf("STOP: %s\n", why);
	for (std::string const& one : doings) {
		printf("    %s\n", one.c_str());
	}
	std::fflush(stdout);
	std::array<void*, 64> frames{};
	backtrace_symbols_fd(frames.data(), backtrace(frames.data(), frames.size()), STDOUT_FILENO);
	_exit(3);
}
void stopAtASignal(int) {
	stop("a crash");
}

/// Each clip: its place, i or a (audio), + if on, S soloed, P a take that waits, R recording, ! armed.
std::string theClips() {
	std::string said = "    play " + std::to_string(playbackHandler.playbackState) + ", record "
	                   + std::to_string(static_cast<int>(playbackHandler.recording)) + ":";
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const one = currentSong->sessionClips.getClipAtIndex(i);
		said += " " + std::to_string(i) + (one->type == ClipType::AUDIO ? "a" : "i") + (one->activeIfNoSolo ? "+" : "-")
		        + (one->soloingInSessionMode ? "S" : "") + (one->isPendingOverdub ? "P" : "")
		        + (one->getCurrentlyRecordingLinearly() ? "R" : "") + (one->armState != ArmState::OFF ? "!" : "");
	}
	return said;
}

/// Every clip is one, a clip that sounds or records is one that is on, and a recording has a clip.
void check() {
	static void* const synths = *reinterpret_cast<void**>(currentSong->sessionClips.getClipAtIndex(0)); // its kind: vtables
	static void* const audios = *reinterpret_cast<void**>(
	    currentSong->sessionClips.getClipAtIndex(currentSong->sessionClips.getNumElements() - 1));
	auto const forEachClip = [](auto const& what) {
		for (ClipArray* const clips : {&currentSong->sessionClips, &currentSong->arrangementOnlyClips}) {
			for (int i = 0; i < clips->getNumElements(); i++) {
				what(clips->getClipAtIndex(i));
			}
		}
	};
	forEachClip([](Clip* one) {
		void* const kind = *reinterpret_cast<void**>(one);
		if (kind != synths && kind != audios) {
			stop("a clip that is none is in the song");
		}
		if (one->type == ClipType::AUDIO && static_cast<AudioClip*>(one)->voiceSample != nullptr
		    && one->output->getActiveClip() != one) {
			stop("a voice that nothing stops");
		}
	});
	for (SampleRecorder* recorder = AudioEngine::firstRecorder; recorder != nullptr; recorder = recorder->next) {
		bool owned = !recorder->pointerHeldElsewhere || recorder == audioRecorder.recorder;
		forEachClip([&](Clip* one) {
			owned = owned || (one->type == ClipType::AUDIO && static_cast<AudioClip*>(one)->recorder == recorder);
		});
		if (!owned) {
			stop("a recording that no clip has");
		}
	}
}

class Fuzz {
public:
	explicit Fuzz(unsigned seed) : random_(seed) {}

	void aSong() {
		static std::string const wav = putWav("FUZZ", 3, sine(300));
		playbackHandler.recording = RecordingMode::OFF;
		if (playbackHandler.playbackState) {
			playbackHandler.endPlayback();
		}
		if (upTo(2) == 0) {
			loop_.run(0.2);
		}
		while (getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
		say("another song");
		SongFile song(200);
		song.synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}})).synth("type=\"sine\"", "", SongFile::row(64, {{0, 90}}));
		if (upTo(4) != 0) {
			song.audioClip(wav, 0, 100000, 384);
		}
		song.audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
		               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
		loadSong(song);
		loop_.run(0.05);
		for (int step = 5 + upTo(30); step > 0; step--) {
			something();
			loop_.run((upTo(3) == 0 ? 0.002 : 0.04) * (1 + upTo(12)));
			while (getCurrentUI() != getRootUI()) {
				getCurrentUI()->close();
			}
			if (getRootUI() != &sessionView && upTo(4) == 0) {
				for (int i = 0; i < 60 && currentUIMode != UI_MODE_NONE; i++) {
					loop_.run(0.02);
				}
				changeRootUI(&sessionView);
			}
			say(theClips());
			check();
		}
	}

private:
	int upTo(int count) { return static_cast<int>(random_() % count); }
	void press(deluge::hid::Button button, bool on) { Buttons::buttonAction(button, on, false); }
	void tap(deluge::hid::Button button) {
		press(button, true);
		moment();
		press(button, false);
	}
	void with(deluge::hid::Button held, auto const& what) {
		press(held, true);
		moment();
		what();
		press(held, false);
	}
	void pad(int x, int y, bool on) { getCurrentUI()->padAction(x, y, on ? 127 : 0); }
	void tapPad(int x, int y) {
		say("    pad " + std::to_string(x) + "," + std::to_string(y));
		pad(x, y, true);
		moment();
		pad(x, y, false);
	}
	void moment() {
		if (upTo(2) != 0) {
			loop_.run(0.005 * (1 + upTo(10)));
		}
	}
	void trackCommand(bool solo) {
		using What = command_path::SwitchTrack::What;
		int const strip = upTo(5);
		say("the Push's " + std::string(solo ? "solo" : "mute") + ", track " + std::to_string(strip));
		command_path::act(command_path::SwitchTrack{0, strip, solo ? What::solo : What::mute});
	}

	void something() {
		int const clip = upTo(currentSong->sessionClips.getNumElements());
		int const itsRow = clip - currentSong->songViewYScroll;
		int const row = itsRow >= 0 && itsRow < kDisplayHeight && upTo(5) != 0 ? itsRow : upTo(kDisplayHeight);
		constexpr int kStatus = kDisplayWidth;
		constexpr int kSection = kDisplayWidth + 1;
		switch (upTo(24)) {
		case 0:
		case 1:
			say("status pad");
			return tapPad(kStatus, row);
		case 2:
			say("Shift and status pad");
			return with(SHIFT, [&] { tapPad(kStatus, row); });
		case 3:
		case 4:
		case 5:
			say("Record held, for a take");
			return with(RECORD, [&] { tapPad(upTo(3) == 0 ? kSection : upTo(16), row); });
		case 6:
			say("section pad");
			return tapPad(kSection, row);
		case 7:
			say("solo at the bar");
			return with(X_ENC, [&] { tapPad(kStatus, row); });
		case 8:
			say("solo at once");
			return with(X_ENC, [&] { with(SHIFT, [&] { tapPad(kStatus, row); }); });
		case 9:
			return trackCommand(true);
		case 10:
		case 11:
			return trackCommand(false);
		case 12:
			say("Back");
			return tap(BACK);
		case 13:
			say("Shift and Back");
			return with(SHIFT, [&] { tap(BACK); });
		case 14:
			say("Record");
			return tap(RECORD);
		case 15:
		case 16:
			if (!playbackHandler.playbackState || upTo(3) == 0) {
				say("Play");
				tap(PLAY);
			}
			return;
		case 17:
			say("Song");
			return tap(SESSION_VIEW);
		case 18:
			say("Record and Song");
			return with(RECORD, [&] { tap(SESSION_VIEW); });
		case 19: {
			int const bpm = 150 + 25 * upTo(5);
			say("tempo " + std::to_string(bpm));
			return currentSong->setBPM(bpm, true);
		}
		case 20:
			return tapPad(upTo(16), upTo(kDisplayHeight));
		default:
			return holdAClip(row);
		}
	}
	/// A clip's pad held, and one or two things meanwhile.
	void holdAClip(int row) {
		int const x = upTo(16);
		say("held: pad " + std::to_string(x) + "," + std::to_string(row));
		pad(x, row, true);
		moment();
		for (int count = 1 + upTo(2); count > 0; count--) {
			switch (upTo(6)) {
			case 0:
				say("  Back");
				tap(BACK);
				break;
			case 1:
				say("  Shift and Back");
				with(SHIFT, [&] { tap(BACK); });
				break;
			case 2:
				tapPad(upTo(16), upTo(kDisplayHeight)); // clones it there
				break;
			case 3:
				say("  Save"); // deletes it
				tap(SAVE);
				break;
			case 4:
				tapPad(kDisplayWidth, upTo(kDisplayHeight));
				break;
			default:
				say("  Record");
				tap(RECORD);
			}
			moment();
		}
		pad(x, row, false);
	}

	std::mt19937 random_;
	MainLoop loop_;
};
} // namespace

TEST_GROUP(SongViewFuzz){};

TEST(SongViewFuzz, ClipsStayWhole) {
	char const* const seed = std::getenv("FUZZ_SEED");
	if (seed == nullptr) {
		return;
	}
	mountTheCard();
	CHECK_TEXT(Cluster::size >= 4096, "the fuzz needs a card of large clusters");
	char const* const seconds = std::getenv("FUZZ_SECONDS");
	auto const until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds != nullptr ? std::atoi(seconds) : 60);
	auto const failureHook = std::exchange(firmware_host::failureHook, [](char const* message) { stop(message); });
	auto const crashHandler = std::signal(SIGSEGV, stopAtASignal);
	int songs = 0;
	{
		Fuzz fuzz(static_cast<unsigned>(std::atoi(seed)));
		while (std::chrono::steady_clock::now() < until) {
			fuzz.aSong();
			songs++;
		}
	}
	std::signal(SIGSEGV, crashHandler);
	firmware_host::failureHook = failureHook;
	printf("seed %s: %d songs\n", seed, songs);
	playbackHandler.recording = RecordingMode::OFF;
	if (playbackHandler.playbackState) {
		playbackHandler.endPlayback();
	}
}
