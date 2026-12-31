// A session as a player has it, from a seed, in simulated time and without a sound card: songs of synths, a kit, hosted
// synths and (on a card of large clusters) audio clips, each played, stopped, launched, muted, soloed, cloned, deleted,
// recorded into, undone and redone, at changing tempos. Where the song view fuzz (song_view_fuzz_tests.cpp) checks the
// clips after each press, this one checks what a player is left with at the end of each song:
//   - no freeze, error code or crash on the way (the firmware's failure hook and SIGSEGV),
//   - nothing sounds and no voice is left once all is stopped,
//   - the song saved, loaded and saved again is the same file.
//
// Each song has random numbers of its own, from the seed and its number, so one that fails can be run alone and cut short:
//   WILD_SEED=7 WILD_SONG=12 WILD_STEPS=9   only song 12 of seed 7, and only its first 9 steps
// A stop prints exactly that line for the step it stopped at, the doings so far and a trace. Without WILD_SEED it is seed 1,
// two songs: a few seconds, for CI. WILD_SONGS says how many songs (by hand: thousands), WILD_STEPS caps the steps of each.
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "command_path_engine.h"
#include "gui/ui/root_ui.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "host_failure.h"
#include "processing/engines/audio_engine.h"
#include <cmath>
#include <csignal>
#include <execinfo.h>
#include <random>
#include <unistd.h>

using namespace sampled_song;
using namespace deluge::hid::button;

namespace {
unsigned theSeed = 1;
int theSong = 0;
int theStep = 0;
std::vector<std::string> doings; ///< Of the song that runs

void say(std::string const& what) {
	doings.push_back(what);
}
[[noreturn]] void stop(char const* why) {
	printf("WILD SESSION STOP: %s\n", why);
	for (std::string const& one : doings) {
		printf("    %s\n", one.c_str());
	}
	printf("again, and no further: WILD_SEED=%u WILD_SONG=%d WILD_STEPS=%d (fewer steps to shorten it)\n", theSeed, theSong,
	       theStep);
	std::fflush(stdout);
	std::array<void*, 64> frames{};
	backtrace_symbols_fd(frames.data(), backtrace(frames.data(), frames.size()), STDOUT_FILENO);
	// Once more at the end: scripts/pc-suites.sh shows only a log's last lines.
	printf("WILD SESSION STOP: %s (WILD_SEED=%u WILD_SONG=%d WILD_STEPS=%d)\n", why, theSeed, theSong, theStep);
	std::fflush(stdout);
	_exit(3);
}
void stopAtASignal(int) {
	stop("a crash");
}
int fromEnv(char const* name, int otherwise) {
	char const* const value = std::getenv(name);
	return value != nullptr ? std::atoi(value) : otherwise;
}

class Session {
public:
	void aSong(unsigned seed, int number, int stepCap) {
		random_.seed(seed * 1000003u + static_cast<unsigned>(number));
		doings.clear();
		theStep = 0;
		allStops();
		say("song " + std::to_string(number));
		SongFile song(90 + 20 * upTo(6));
		char const* const kinds[] = {"sine", "saw", "square", "triangle"};
		for (int synths = 1 + upTo(3); synths > 0; synths--) {
			song.synth(std::string("type=\"") + kinds[upTo(4)] + "\"", "",
			           SongFile::row(48 + upTo(24), {{0, 90}, {96 * (1 + upTo(3)), 40 + upTo(50)}}), 96 * (2 + 2 * upTo(3)));
		}
		if (upTo(2) == 0) {
			aKit(song);
		}
		for (char const* engine : {"fm1-8p", "m24"}) {
			if (upTo(3) == 0) {
				song.hosted(std::string("hostedEngine=\"") + engine + "\"", SongFile::row(40 + upTo(24), {{0, 90}, {192, 60}}));
			}
		}
		if (Cluster::size >= 4096) {
			static std::string const wav = putWav("WILD", 3, sine(300));
			if (upTo(3) != 0) {
				song.audioClip(wav, 0, 100000, 384);
			}
			if (upTo(2) == 0) {
				song.audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
				               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
			}
		}
		loadSong(song);
		loop_.run(0.05);
		int const steps = std::min(stepCap, 5 + upTo(40));
		for (theStep = 1; theStep <= steps; theStep++) {
			something();
			loop_.run((upTo(3) == 0 ? 0.002 : 0.04) * (1 + upTo(12)));
			backToTheSongView(upTo(4) == 0);
		}
		theStep = steps;
		say("all stops");
		allStops();
		backToTheSongView(true);
		nothingSounds();
		savesTheSame();
	}

private:
	int upTo(int count) { return static_cast<int>(random_() % count); }

	static void aKit(SongFile& song) {
		std::string drums;
		std::string rows;
		for (int i = 0; i < 2; i++) {
			std::string const n = std::to_string(i);
			drums += "<sound name=\"DRUM" + n
			         + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
			           "modFXType=\"none\">\n<osc1 type=\"sine\" transpose=\""
			         + std::to_string(12 * i) + "\" />\n<osc2 type=\"sine\" />\n</sound>\n";
			rows += "<noteRow drumIndex=\"" + n
			        + "\" noteData=\"0x00000000000000C06414\">\n<soundParams "
			          "oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\" "
			          "reverbAmount=\"0x80000000\">\n<envelope1 attack=\"0x80000000\" decay=\"0x90000000\" "
			          "sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n</soundParams>\n</noteRow>\n";
		}
		song.track("<kit presetName=\"WILD\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
		               + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n",
		           "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"WILD\" "
		           "instrumentPresetFolder=\"KITS\" isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" "
		           "affectEntire=\"0\">\n<kitParams volume=\"0x00000000\" pan=\"0x00000000\" reverbAmount=\"0x80000000\" />\n"
		           "<noteRows>\n"
		               + rows + "</noteRows>\n</instrumentClip>\n");
	}

	void allStops() {
		playbackHandler.recording = RecordingMode::OFF;
		if (playbackHandler.playbackState) {
			playbackHandler.endPlayback();
		}
		loop_.run(0.2);
	}
	void backToTheSongView(bool rootToo) {
		while (getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
		if (rootToo && getRootUI() != &sessionView) {
			for (int i = 0; i < 60 && currentUIMode != UI_MODE_NONE; i++) {
				loop_.run(0.02);
			}
			changeRootUI(&sessionView);
		}
	}
	/// Three seconds after the stop: longer than any release here, and no delay or reverb is on.
	void nothingSounds() {
		loop_.run(3);
		Heard const heard = loop_.hear(0.5);
		double loudest = 0;
		for (double const sample : heard.left) {
			loudest = std::max(loudest, std::abs(sample));
		}
		if (loudest > 0.001) {
			stop(("a note hangs: sound at " + std::to_string(loudest) + " of full scale, 3 s after all was stopped").c_str());
		}
		if (AudioEngine::getNumVoices() != 0) {
			stop(("voices left 3 s after all was stopped: " + std::to_string(AudioEngine::getNumVoices())).c_str());
		}
	}
	/// What a save keeps, a load and a second save keep too.
	void savesTheSame() {
		std::string const first = saveAndLoadAgain();
		loop_.run(0.1);
		std::string const second = saveOnly();
		if (first == second) {
			return;
		}
		size_t at = 0;
		while (at < first.size() && at < second.size() && first[at] == second[at]) {
			at++;
		}
		size_t const from = first.rfind('\n', at) == std::string::npos ? 0 : first.rfind('\n', at) + 1;
		say("saved first:  " + first.substr(from, first.find('\n', at) - from));
		say("saved again:  " + second.substr(from, second.find('\n', at) - from));
		stop("the song saved, loaded and saved again is another file");
	}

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
		int const strip = upTo(6);
		say("the Push's " + std::string(solo ? "solo" : "mute") + ", track " + std::to_string(strip));
		command_path::act(command_path::SwitchTrack{0, strip, solo ? What::solo : What::mute});
	}

	void something() {
		int const clip = upTo(currentSong->sessionClips.getNumElements());
		int const itsRow = clip - currentSong->songViewYScroll;
		int const row = itsRow >= 0 && itsRow < kDisplayHeight && upTo(5) != 0 ? itsRow : upTo(kDisplayHeight);
		constexpr int kStatus = kDisplayWidth;
		constexpr int kSection = kDisplayWidth + 1;
		switch (upTo(22)) {
		case 0:
		case 1:
			say("status pad");
			return tapPad(kStatus, row);
		case 2:
			say("Shift and status pad");
			return with(SHIFT, [&] { tapPad(kStatus, row); });
		case 3:
		case 4:
			say("Record held, for a take");
			return with(RECORD, [&] { tapPad(upTo(3) == 0 ? kSection : upTo(16), row); });
		case 5:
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
			say("Back, the undo");
			return tap(BACK);
		case 13:
			say("Shift and Back, the redo");
			return with(SHIFT, [&] { tap(BACK); });
		case 14:
			say("Record");
			return tap(RECORD);
		case 15:
		case 16:
		case 17:
			say("Play");
			return tap(PLAY);
		case 18:
			say("Song");
			return tap(SESSION_VIEW);
		case 19: {
			int const bpm = 70 + 25 * upTo(8);
			say("tempo " + std::to_string(bpm));
			return currentSong->setBPM(bpm, true);
		}
		case 20:
			say("a clip's pad, into its view");
			return tapPad(upTo(16), row);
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
			switch (upTo(4)) {
			case 0:
				say("  Back");
				tap(BACK);
				break;
			case 1:
				tapPad(upTo(16), upTo(kDisplayHeight)); // clones it there
				break;
			case 2:
				say("  Save"); // deletes it
				tap(SAVE);
				break;
			default:
				tapPad(kDisplayWidth, upTo(kDisplayHeight));
			}
			moment();
		}
		pad(x, row, false);
	}

	std::mt19937 random_;
	MainLoop loop_;
};
} // namespace

TEST_GROUP(WildSession){};

TEST(WildSession, APlayersSessionEndsWhole) {
	mountTheCard();
	theSeed = static_cast<unsigned>(fromEnv("WILD_SEED", 1));
	int const only = fromEnv("WILD_SONG", -1);
	int const songs = fromEnv("WILD_SONGS", 2);
	int const stepCap = fromEnv("WILD_STEPS", 1000);
	auto const failureHook = std::exchange(firmware_host::failureHook, [](char const* message) { stop(message); });
	auto const crashHandler = std::signal(SIGSEGV, stopAtASignal);
	{
		Session session;
		for (theSong = only >= 0 ? only : 0; theSong < (only >= 0 ? only + 1 : songs); theSong++) {
			session.aSong(theSeed, theSong, stepCap);
		}
	}
	std::signal(SIGSEGV, crashHandler);
	firmware_host::failureHook = failureHook;
	printf("wild session, seed %u: %d songs\n", theSeed, only >= 0 ? 1 : songs);
}
