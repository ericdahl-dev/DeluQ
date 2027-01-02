// WildTakes: a player who does at random what the tests of failed_take, take_ends and resting_track do one by one, on a card that
// fails at random accesses. From a seed: records the synth into an audio clip in song view, over several rounds, ends a take with
// its loop or stops early, undoes and redoes, mutes the source, saves in the middle and again, and loads the saved song. After
// each step these hold, or the test fails and prints its seed and step:
//   - whatever a song that was saved names is on the card, or the player was told as it was saved;
//   - a file that a saved song names is never gone or shorter later, and a song's file that a save failed over is still there;
//   - a take that ended with its loop, while the card was whole, is as long as its bars;
//   - no recorder is left once another song is loaded.
// Short in CI: WILD_TAKES_SEEDS (how many, 3), WILD_TAKES_SEED (the first, 1) and WILD_TAKES_STEPS (30) make it long by hand;
// WILD_TAKES_TRACE prints each step. Every third seed records in the arranger, and the card is nearly full for stretches. Not in it
// yet: the mix as source, an outside clock, clones and deletes, a changed preset, a power cut, and whether the take lines up
// with a click. Needs a card like a real one's
// (HEADLESS_CARD, 32 KiB clusters).
#include "saved_midway.h"
#include "host_card.h"
#include "model/action/action_logger.h"
#include "popup_text.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace saved_midway;

namespace {
std::string told() {
	return popup_text::slot().read().text.data();
}
bool cardFails = false; ///< the card fails one access in eight while this is so
/// The size of this file on the card, or -1 if it isn't there. The test's own look at the card doesn't fail.
long sizeOf(std::string const& path) {
	FILINFO info{};
	bool const failed = std::exchange(cardFails, false);
	long const size = !path.empty() && f_stat(path.c_str(), &info) == FR_OK ? (long)info.fsize : -1;
	cardFails = failed;
	return size;
}
std::string readWhole(std::string const& path) {
	bool const failed = std::exchange(cardFails, false);
	std::string const text = readCardFile(path);
	cardFails = failed;
	return text;
}
/// As saved_midway's save, but a save may fail here.
bool trySave(char const* name) {
	currentUIMode = UI_MODE_NONE;
	if (!openUI(&saveSongUI)) {
		return false;
	}
	saveSongUI.enteredText.set(name);
	bool const saved = saveSongUI.performSave(true);
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
	return saved;
}
/// The recordings that the audio clips of this song's file name.
std::vector<std::string> recordingsOf(std::string const& text) {
	std::vector<std::string> paths;
	std::string const attribute = "filePath=\"";
	for (size_t clip = text.find("<audioClip"); clip != std::string::npos; clip = text.find("<audioClip", clip + 1)) {
		size_t const at = text.find(attribute, clip);
		if (at == std::string::npos || at > text.find("<audioClip", clip + 1)) {
			continue;
		}
		size_t const from = at + attribute.size();
		std::string const path = text.substr(from, text.find('"', from) - from);
		if (!path.empty()) {
			paths.push_back(path);
		}
	}
	return paths;
}
int fromEnv(char const* name, int otherwise) {
	char const* const value = std::getenv(name);
	return value != nullptr ? std::atoi(value) : otherwise;
}
/// Says where a run was when it is left before its end, by a failed check too.
struct Where {
	unsigned seed;
	int step = 0;
	std::string doing;
	bool done = false;
	~Where() {
		if (!done) {
			std::string const line = "\nWildTakes failed: seed " + std::to_string(seed) + ", step " + std::to_string(step) + " ("
			                         + doing + "). Again: WILD_TAKES_SEED=" + std::to_string(seed) + " WILD_TAKES_SEEDS=1\n";
			fputs(line.c_str(), stdout);
		}
	}
	std::string text() const { return "WildTakes seed " + std::to_string(seed) + " step " + std::to_string(step) + " (" + doing + ")"; }
};

void wildTakes(unsigned seed, int steps, bool trace) {
	std::mt19937 random(seed);
	auto const oneIn = [&](int n) { return random() % n == 0; };
	Where where{seed};
	bool const arranger = seed % 3 == 0;
	std::optional<NearlyFull> full; // the card has three clusters left while this is there
	MainLoop loop;
	loadSong(aSong());
	loop.run(0.1);

	cardFails = false;
	bool failedInTake = false;  // it did while the take that goes on was made
	bool endsWithLoop = false;  // the take that goes on was told to end with its loop, and nothing else has ended it
	bool wasRecording = false;
	std::map<std::string, long> kept;       // each recording that a saved song names, and its size then
	std::map<std::string, long> songs;      // each song that was saved, and its file's size
	std::vector<std::string> loadable;      // those saved while the card was whole
	int asked = 0;
	host_card::setFails([&] {
		asked++;
		bool const fails = cardFails && random() % 8 == 0;
		failedInTake = failedInTake || fails;
		return fails;
	});

	for (where.step = 0; where.step < steps; where.step++) {
		bool const playing = playbackHandler.isEitherClockActive();
		int const action = random() % 12;
		bool stopped = false;
		switch (action) {
		case 0:
		case 1:
			where.doing = "record";
			if (!playing) {
				failedInTake = cardFails || full;
				endsWithLoop = false;
				if (arranger) {
					Output& synth = *currentSong->sessionClips.getClipAtIndex(0)->output;
					if (synth.clipInstances.getNumElements() == 0) {
						ClipInstance* const tone = synth.clipInstances.getElement(synth.clipInstances.insertAtKey(0));
						tone->clip = currentSong->sessionClips.getClipAtIndex(0);
						tone->length = 64 * kBar;
					}
					audioClip().output->armedForRecording = true;
					currentSong->lastClipInstanceEnteredStartPos = 0;
				}
				record();
			}
			break;
		case 2:
		case 3:
		case 4:
			where.doing = "play on";
			loop.run(0.1 + (random() % 24) / 10.);
			break;
		case 5:
			where.doing = "end with the loop";
			if (playing && !arranger && audioClip().getCurrentlyRecordingLinearly()) {
				endWithTheLoop(audioClip());
				endsWithLoop = true;
			}
			break;
		case 6:
			where.doing = "stop";
			stop(loop);
			currentSong->lastClipInstanceEnteredStartPos = -1;
			stopped = true;
			break;
		case 7:
			where.doing = oneIn(2) ? "undo" : "redo";
			actionLogger.revert(where.doing == "undo" ? BEFORE : AFTER);
			endsWithLoop = false;
			loop.run(0.1);
			break;
		case 8:
			where.doing = "mute the source";
			currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = oneIn(2);
			break;
		case 9: {
			std::string const name = "WILD" + std::to_string(random() % 3);
			where.doing = "save " + name;
			display->cancelPopup();
			bool const saved = trySave(name.c_str());
			std::string const said = told();
			std::string const file = "SONGS/" + name + ".XML";
			if (saved) {
				for (std::string const& path : recordingsOf(readWhole(file))) {
					long const size = sizeOf(path);
					CHECK_TEXT(size >= 0 || !said.empty(), (where.text() + ": the saved song names " + path + ", which isn't there").c_str());
					if (size >= 0) {
						kept[path] = std::max(kept[path], size);
					}
				}
				songs[name] = sizeOf(file);
				if (!cardFails && !full && std::find(loadable.begin(), loadable.end(), name) == loadable.end()) {
					loadable.push_back(name);
				}
			}
			else {
				CHECK_TEXT(cardFails || full, (where.text() + ": the save failed on a whole card").c_str());
				CHECK_TEXT(!said.empty(), (where.text() + ": the save failed without a word").c_str());
				if (songs.count(name) != 0) {
					CHECK_TEXT(sizeOf(file) > 0, (where.text() + ": the failed save took the song that was there").c_str());
				}
				loadable.erase(std::remove(loadable.begin(), loadable.end(), name), loadable.end());
			}
			break;
		}
		case 10:
			if (full || (!cardFails && oneIn(3))) {
				where.doing = full ? "the card has room again" : "the card is nearly full";
				if (full) {
					bool const failed = std::exchange(cardFails, false); // the filler is taken off whatever the card does
					full.reset();
					cardFails = failed;
				}
				else {
					full.emplace(3);
					failedInTake = true;
				}
				break;
			}
			cardFails = !cardFails && oneIn(2);
			where.doing = cardFails ? "the card begins to fail" : "the card is whole";
			break;
		default:
			where.doing = "load a saved song";
			if (!loadable.empty() && !cardFails && !full) {
				std::string const name = loadable[random() % loadable.size()];
				where.doing += " " + name;
				stop(loop);
				currentSong->lastClipInstanceEnteredStartPos = -1;
				stopped = true;
				loadAfresh(loop, name.c_str());
				endsWithLoop = false;
			}
			break;
		}
		if (trace) {
			fputs((where.text() + ", " + std::to_string(asked) + " accesses\n").c_str(), stdout);
			fflush(stdout);
		}

		// What must hold
		AudioClip& clip = audioClip();
		bool const recording = clip.getCurrentlyRecordingLinearly();
		if (wasRecording && !recording && endsWithLoop && !stopped && !failedInTake && !clip.isEmpty()
		    && clip.sampleHolder.audioFile != nullptr) {
			long const samples = static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples;
			long const bars = (long)clip.loopLength * 88200 / kBar;
			CHECK_TEXT(std::labs(samples - bars) <= 64,
			           (where.text() + ": the take has " + std::to_string(samples) + " samples, its bars " + std::to_string(bars)).c_str());
		}
		if (stopped || !recording) {
			endsWithLoop = endsWithLoop && recording;
		}
		wasRecording = recording;
		for (auto const& [path, size] : kept) {
			long const now = sizeOf(path);
			CHECK_TEXT(now >= size, (where.text() + ": " + path + ", which a saved song names, had " + std::to_string(size)
			                         + " bytes and has " + std::to_string(now))
			                            .c_str());
		}
	}

	where.doing = "the end";
	cardFails = false;
	stop(loop);
	full.reset();
	currentSong->lastClipInstanceEnteredStartPos = -1;
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.5);
	host_card::setFails(nullptr);
	POINTERS_EQUAL_TEXT(nullptr, AudioEngine::firstRecorder, where.text().c_str());
	forgetSamples();
	where.done = true;
}
} // namespace

TEST_GROUP(WildTakes) {
	void setup() override {
		if (!noRealCard()) { // which mounts it, and so starts the firmware
			changeRootUI(&sessionView);
		}
	}
	void teardown() override {
		host_card::setFails(nullptr);
		playbackHandler.recording = RecordingMode::OFF;
		display->cancelPopup();
	}
};

TEST(WildTakes, WhatIsSavedIsThereAndATakeIsAsLongAsItsBars) {
	if (noRealCard()) {
		return;
	}
	int const first = fromEnv("WILD_TAKES_SEED", 1), seeds = fromEnv("WILD_TAKES_SEEDS", 3);
	for (int seed = first; seed < first + seeds; seed++) {
		wildTakes(seed, fromEnv("WILD_TAKES_STEPS", 30), std::getenv("WILD_TAKES_TRACE") != nullptr);
	}
}
