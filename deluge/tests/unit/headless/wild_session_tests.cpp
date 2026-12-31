// A session as a player has it, from a seed, in simulated time and without a sound card: songs of synths, a kit, every
// hosted synth and (on a card of large clusters) audio clips, each played, stopped, launched, muted, soloed, cloned,
// deleted, recorded into, resampled, undone and redone, at changing tempos, with spells in a clip's view: notes put in and
// taken out, the clip's length, gold knobs (automation, when it records), presets, the kind of track, the keyboard.
// Where the song view fuzz (song_view_fuzz_tests.cpp) checks the clips after each press, this one checks what a player
// is left with at the end of each song:
//   - no freeze, error code or crash on the way (the firmware's failure hook and SIGSEGV),
//   - nothing sounds and no voice is left once all is stopped,
//   - the engine's memory is whole: every block ends as it starts, and the empty ones are the ones on record,
//   - the song saved and loaded is the same song: every value a save writes, but for the view's and the moment's,
//   - it plays the same after that save and load as before (loudness, half a second at a time),
//   - edits in a clip's view, all undone, leave the song as it was,
//   - and over many songs the memory a small song is left with doesn't keep growing.
//
// The session runs in a process of its own (this program again, with a copy of the card), so that a stop, a crash or a
// freeze there fails one test here and the rest of HeadlessTests goes on.
//
// Each song has random numbers of its own, from the seed and its number, so one that fails can be run alone and cut short:
//   WILD_SEED=7 WILD_SONG=12 WILD_STEPS=9   only song 12 of seed 7, and only its first 9 steps
//   WILD_SKIP=2,3,5                         without those steps: each step has random numbers of its own too
// A stop prints exactly that line for the step it stopped at, the doings so far and a trace. Without WILD_SEED it is seed 1,
// two songs: a few seconds, for CI. WILD_SONGS says how many songs (by hand: thousands), WILD_STEPS caps the steps of each,
// WILD_NO leaves checks out by name ("hangs render undo leak", to get past a known fault to the next), WILD_LIMIT is how
// many seconds the session may take (240), WILD_HEAR_MS how long a song is played for the comparison (2050).
#include "sampled_song.h"
#include "song_changes.h"
#include "storage/audio/audio_file_manager.h"
#include "simulated_main_loop.h"
#include "command_path_engine.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "host_failure.h"
#include "processing/engines/audio_engine.h"
#include "gui/views/arranger_view.h"
#include "memory/general_memory_allocator.h"
#include "model/action/action_logger.h"
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstring>
#include <execinfo.h>
#include <fcntl.h>
#include <filesystem>
#include <malloc.h>
#include <poll.h>
#include <random>
#include <sys/wait.h>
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

bool leftOut(char const* check) {
	char const* const no = std::getenv("WILD_NO");
	return no != nullptr && std::strstr(no, check) != nullptr;
}

/// The memory in use: the engine's own (its allocator's regions but the one of samples that can be given up) and the C
/// heap's (the hosted synths'). Stops if a region isn't whole.
struct Memory {
	uint64_t engine = 0;
	uint64_t heap = 0;
};
Memory memoryNow() {
	Memory memory;
	GeneralMemoryAllocator& allocator = GeneralMemoryAllocator::get();
	for (int r = 0; r < NUM_MEMORY_REGIONS; r++) {
		MemoryRegion& region = allocator.regions[r];
		if (region.start == 0 || region.end <= region.start) {
			continue;
		}
		int32_t empties = 0;
		for (uint32_t at = region.start + 8;;) {
			uint32_t const header = *reinterpret_cast<uint32_t*>(at - 4);
			uint32_t const size = header & SPACE_SIZE_MASK;
			uint32_t const itsEnd = at + size;
			if (itsEnd > region.end || itsEnd < at) {
				stop(("memory region " + std::to_string(r) + ": a block runs past the region's end").c_str());
			}
			if (*reinterpret_cast<uint32_t*>(itsEnd) != header) {
				stop(("memory region " + std::to_string(r) + ": a block's end isn't as its start says").c_str());
			}
			if ((header & SPACE_TYPE_MASK) == SPACE_HEADER_EMPTY) {
				empties++;
			}
			else if (r != MEMORY_REGION_STEALABLE) {
				memory.engine += size;
			}
			if (itsEnd == region.end) {
				break;
			}
			at = itsEnd + 8;
		}
		if (empties != region.emptySpaces.getNumElements()) {
			stop(("memory region " + std::to_string(r) + ": " + std::to_string(empties) + " empty blocks, but "
			      + std::to_string(region.emptySpaces.getNumElements()) + " on record")
			         .c_str());
		}
	}
	memory.heap = mallinfo2().uordblks;
	return memory;
}

class Session {
public:
	void aSong(unsigned seed, int number, int stepCap) {
		seed_ = seed * 1000003u + static_cast<unsigned>(number);
		random_.seed(seed_);
		doings.clear();
		theStep = 0;
		allStops();
		say("song " + std::to_string(number));
		SongFile song(90 + 20 * upTo(6));
		char const* const kinds[] = {"sine", "saw", "square", "triangle"};
		std::string has;
		for (int synths = 1 + upTo(3); synths > 0; synths--) {
			has += " synth";
			int const beats = 2 + 2 * upTo(3); // the second note within the clip: one past its end goes when the clip is
			                                   // made longer and that is undone, which no player's song has
			song.synth(std::string("type=\"") + kinds[upTo(4)] + "\"", "",
			           SongFile::row(48 + upTo(24), {{0, 90}, {96 * (1 + upTo(beats - 1)), 40 + upTo(50)}}), 96 * beats);
		}
		if (upTo(2) == 0) {
			has += " kit";
			aKit(song);
		}
		for (char const* engine : {"fm1-8p", "m24", "303", "mini", "drum", "rxl"}) {
			if (upTo(4) == 0) {
				has += std::string(" ") + engine;
				song.hosted(std::string("hostedEngine=\"") + engine + "\"", SongFile::row(40 + upTo(24), {{0, 90}, {192, 60}}));
			}
		}
		if (Cluster::size >= 4096) {
			static std::string const wav = putWav("WILD", 3, sine(300));
			if (upTo(3) != 0) {
				has += " audio";
				song.audioClip(wav, 0, 100000, 384);
			}
			if (upTo(2) == 0) {
				has += " armed-audio";
				song.audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
				               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
			}
		}
		say("  its tracks:" + has);
		loadSong(song);
		loop_.run(0.05);
		int const steps = std::min(stepCap, 5 + upTo(40));
		for (theStep = 1; theStep <= steps; theStep++) {
			// Each step has random numbers of its own, so one left out (WILD_SKIP) or the steps cut short change no other.
			random_.seed(seed_ * 7919u + static_cast<unsigned>(theStep));
			if (skipped(theStep)) {
				continue;
			}
			say("step " + std::to_string(theStep) + ":");
			something();
			loop_.run((upTo(3) == 0 ? 0.002 : 0.04) * (1 + upTo(12)));
			backToTheSongView(upTo(4) == 0);
		}
		theStep = steps;
		random_.seed(seed_ * 7919u);
		say("all stops");
		allStops();
		backToTheSongView(true);
		nothingSounds();
		memoryNow();
		// Played twice before the save: a song that isn't as loud from one playing to the next (a hosted synth's own
		// chance, a stretched sample's hops) can't show what the save and load did.
		bool const render = !leftOut("render");
		Heard const first = render ? played() : Heard{};
		Heard const before = render ? played() : Heard{};
		// Steady: within a third of what counts as a difference after the load.
		bool const steady = render && differsAt(first, before, 0.1, 0.007) < 0;
		if (render && !steady) {
			printf("song %d plays differently from one playing to the next: not compared after the load (WILD_SEED=%u "
			       "WILD_SONG=%d)\n   ",
			       number, theSeed, number);
			for (Heard const* const one : {&first, &before}) {
				for (double const level : levels(*one)) {
					printf(" %.3f", level);
				}
				printf(" |");
			}
			printf("\n");
			if (std::getenv("WILD_UNSTEADY_STOPS") != nullptr) {
				stop("the song plays differently from one playing to the next"); // to shorten such a song by its steps
			}
		}
		Values const saved = savesTheSame();
		Heard const after = render ? played() : Heard{};
		if (std::getenv("WILD_LEVELS") != nullptr) { // each playing's levels, to see what varies
			for (Heard const* const one : {&first, &before, &after}) {
				for (double const level : levels(*one)) {
					printf(" %.3f", level);
				}
				printf(" |");
			}
			printf(" levels of song %d, voices %d\n", number, static_cast<int>(AudioEngine::getNumVoices()));
		}
		if (steady) {
			playsTheSame(before, after);
		}
		if (!leftOut("undo")) {
			editsUndoneLeave(saved);
		}
		memoryNow();
		if (std::getenv("WILD_SAY") != nullptr) { // the doings of a song that passes, too
			for (std::string const& one : doings) {
				printf("    %s\n", one.c_str());
			}
		}
		if (!leftOut("leak")) {
			noLeak(number);
		}
	}

private:
	int upTo(int count) { return static_cast<int>(random_() % count); }
	/// Whether WILD_SKIP ("3,7,12") names this step.
	static bool skipped(int step) {
		char const* const skip = std::getenv("WILD_SKIP");
		return skip != nullptr && (std::string(",") + skip + ",").find("," + std::to_string(step) + ",") != std::string::npos;
	}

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

	/// As a player stops it all: Play, Record off, a resampling ended.
	void allStops() {
		backToTheSongView(false);
		if (playbackHandler.playbackState) {
			press(PLAY, true);
			press(PLAY, false);
			loop_.run(0.2);
		}
		if (playbackHandler.recording != RecordingMode::OFF) {
			press(RECORD, true);
			press(RECORD, false);
			loop_.run(0.1);
		}
		if (audioRecorder.recordingSource > AudioInputChannel::NONE) {
			audioRecorder.endRecordingSoon();
		}
		if (playbackHandler.playbackState) {
			stop("Play doesn't stop the song");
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
	/// Some time after the stop: a release, a delay or a reverb (a gold knob may have turned one up) dies away, three
	/// seconds at a time, and half a minute is longer than any of them here. What still sounds then hangs.
	void nothingSounds() {
		double loudest = 0;
		for (int waits = 0; waits < 10; waits++) {
			loop_.run(3);
			Heard const heard = loop_.hear(0.5);
			loudest = 0;
			for (double const sample : heard.left) {
				loudest = std::max(loudest, std::abs(sample));
			}
			if (loudest <= 0.001 && AudioEngine::getNumVoices() == 0) {
				return;
			}
		}
		if (leftOut("hangs")) {
			return;
		}
		if (loudest > 0.001) {
			stop(("a note hangs: sound at " + std::to_string(loudest) + " of full scale, 35 s after all was stopped").c_str());
		}
		stop(("voices left 35 s after all was stopped: " + std::to_string(AudioEngine::getNumVoices())).c_str());
	}
	/// The song as a save would write it, value by value, but for what is only the view or the moment (the picture of the
	/// pads, scroll and zoom, the clip selected, tracks armed while Record is held: song_changes.cpp has the list).
	using Values = std::vector<std::pair<std::string, std::string>>;
	static Values theSongNow() {
		Values values;
		song_changes::now([&](song_changes::Kind kind, std::string const& where, std::string const& value) {
			// The tempo's fraction of a sample a tick: a load rounds it (savesTheSame() has how far it may).
			// And the tempo's parameter: a load cuts the tempo to a hundredth of a BPM below where it rounds (195 becomes
			// 194.99 there, the clock stays: a finding of this test's, with a test of its own).
			if (kind != song_changes::Kind::view && where != "song/timerTickFraction"
			    && where != "song/songParams/layeredUnpatchedParams/tempo") {
				values.emplace_back(where, value);
			}
		});
		return values;
	}
	/// What the song is, a save and a load keep. The song as loaded.
	Values savesTheSame() {
		Values const before = theSongNow();
		double const tempoBefore = static_cast<double>(currentSong->timePerTimerTickBig);
		// By the save-song UI, as a player saves: it also gives a take's file its lasting name, which the song then has.
		currentUIMode = UI_MODE_NONE;
		if (!openUI(&saveSongUI)) {
			stop("the save-song UI doesn't open");
		}
		saveSongUI.enteredText.set("WILD");
		if (!saveSongUI.performSave(true)) {
			stop("the song isn't saved");
		}
		loop_.run(0.1);
		backToTheSongView(false);
		loadSong(std::string("SONGS/WILD.XML"));
		loop_.run(0.1);
		Values after = theSongNow();
		// A load sets the tempo from a number of fewer digits: a part in ten million is no change a player hears or a
		// clock drifts by (a sample in four minutes).
		double const tempoAfter = static_cast<double>(currentSong->timePerTimerTickBig);
		if (std::abs(tempoAfter - tempoBefore) > 1e-7 * tempoBefore) {
			stop(("the tempo saved and loaded is another: a tick was " + std::to_string(tempoBefore / 4294967296.0)
			      + " samples and is " + std::to_string(tempoAfter / 4294967296.0))
			         .c_str());
		}
		sameSong(before, after, "before the save: ", "after the load:  ", "the song saved and loaded is another song");
		return after;
	}
	void sameSong(Values const& first, Values const& second, char const* firstIs, char const* secondIs, char const* why) {
		if (first == second) {
			return;
		}
		size_t at = 0;
		while (at < first.size() && at < second.size() && first[at] == second[at]) {
			at++;
		}
		auto const one = [at](Values const& values) {
			return at < values.size() ? values[at].first + " = " + values[at].second.substr(0, 200) : std::string("(no more)");
		};
		say(firstIs + one(first) + "  (" + std::to_string(first.size()) + " values)");
		say(secondIs + one(second) + "  (" + std::to_string(second.size()) + " values)");
		stop(why);
	}

	/// Two seconds and a bit of the song from its start, then all stopped and rung out.
	Heard played() {
		jcong = 380116160; // The firmware's random numbers from their start-up value, as sampled_song.h's Playing does
		press(PLAY, true);
		press(PLAY, false);
		Heard heard = loop_.hear(fromEnv("WILD_HEAR_MS", 2050) / 1000.0);
		allStops();
		backToTheSongView(true);
		loop_.run(3);
		return heard;
	}
	/// As loud, half a second at a time: a track that fell silent, came back or changed its level shows; a phase doesn't.
	/// The first half second where two playings aren't; -1 if in none.
	static int differsAt(Heard const& one, Heard const& other, double part = 0.3, double floor = 0.02) {
		std::vector<double> const was = levels(one);
		std::vector<double> const is = levels(other);
		for (size_t i = 0; i < was.size() && i < is.size(); i++) {
			if (std::abs(was[i] - is[i]) > part * std::max(was[i], is[i]) + floor) {
				return static_cast<int>(i);
			}
		}
		return -1;
	}
	void playsTheSame(Heard const& before, Heard const& after) {
		int const at = differsAt(before, after);
		if (at < 0) {
			return;
		}
		std::string both[2];
		for (double const level : levels(before)) {
			both[0] += " " + std::to_string(level).substr(0, 5);
		}
		for (double const level : levels(after)) {
			both[1] += " " + std::to_string(level).substr(0, 5);
		}
		say("levels before the save:" + both[0]);
		say("levels after the load: " + both[1]);
		stop(("after a save and a load the song plays differently: in half second " + std::to_string(at)
		      + ", though it played the same twice before")
		         .c_str());
	}
	static std::vector<double> levels(Heard const& heard) {
		std::vector<double> levels;
		size_t const window = Heard::at(0.5);
		for (size_t from = 0; from + window <= heard.left.size(); from += window) {
			double sum = 0;
			for (size_t i = from; i < from + window; i++) {
				sum += heard.left[i] * heard.left[i];
			}
			levels.push_back(std::sqrt(sum / window));
		}
		return levels;
	}

	/// Edits in a clip's view (notes, its length, gold knobs), then undo until there is nothing left to undo: the song
	/// is as it was before them.
	void editsUndoneLeave(Values const& saved) {
		say("edits, to be undone");
		for (int spells = 1 + upTo(2); spells > 0; spells--) {
			int const clips = currentSong->sessionClips.getNumElements();
			if (clips == 0) {
				return;
			}
			int const row = upTo(clips) - currentSong->songViewYScroll;
			if (row < 0 || row >= kDisplayHeight) {
				continue;
			}
			tapPad(upTo(16), row);
			for (int i = 0; i < 100 && (getRootUI() == &sessionView || currentUIMode != UI_MODE_NONE); i++) {
				loop_.run(0.02); // the view's way in
			}
			if (getRootUI() != &sessionView && getCurrentUI() == getRootUI()) {
				for (int edits = 1 + upTo(6); edits > 0; edits--) {
					anEdit();
					loop_.run(0.02);
				}
			}
			backToTheSongView(true);
			loop_.run(0.1);
		}
		int undone = 0;
		while (actionLogger.firstAction[BEFORE] != nullptr && undone < 400) {
			tap(BACK);
			loop_.run(0.02);
			undone++;
		}
		say("undone, " + std::to_string(undone) + " times");
		backToTheSongView(true);
		loop_.run(0.1);
		sameSong(withoutEmptyRows(saved), withoutEmptyRows(theSongNow()), "before:  ", "undone:  ",
		         "edits in a clip's view, all undone, leave another song");
	}
	/// Without the note rows that hold nothing: a note put in and undone leaves its row, empty (a finding of this test's,
	/// with a test of its own), and the rest is still worth comparing.
	static Values withoutEmptyRows(Values const& values) {
		Values kept;
		for (size_t i = 0; i < values.size(); i++) {
			bool const rowStarts = values[i].first.ends_with("/noteRow/y");
			bool const rowGoesOn = i + 1 < values.size() && values[i + 1].first.find("/noteRow/") != std::string::npos
			                       && !values[i + 1].first.ends_with("/noteRow/y");
			if (!rowStarts || rowGoesOn) {
				kept.push_back(values[i]);
			}
		}
		return kept;
	}
	/// One edit that undo takes back.
	void anEdit() {
		switch (upTo(6)) {
		case 0:
		case 1:
		case 2:
			say("  a note's pad");
			return tapPad(upTo(16), upTo(kDisplayHeight));
		case 3: {
			int const by = upTo(2) == 0 ? 1 : -1;
			say("  the clip's length, " + std::to_string(by));
			return with(SHIFT, [&] { getCurrentUI()->horizontalEncoderAction(by); });
		}
		default: {
			int const knob = upTo(2);
			int const by = (upTo(2) == 0 ? 1 : -1) * (1 + upTo(6));
			say("  gold knob " + std::to_string(knob) + ", " + std::to_string(by));
			return getCurrentUI()->modEncoderAction(knob, by);
		}
		}
	}

	/// What a small song is left with, after each song: over many songs it stops growing. Song n against song n/2, so
	/// that what the first use of something takes for good doesn't count. With 256 KiB of slack: the engine's own grows by
	/// some 230 bytes for each recording made (a take, a resampling: the audio files it knows, which the line printed
	/// counts; some 190 bytes a song here), which this lets by; a leak of kilobytes a song stops it within a few hundred
	/// songs.
	void noLeak(int number) {
		SongFile small(120);
		small.synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}), 96);
		loadSong(small);
		loop_.run(0.3);
		Memory const now = memoryNow();
		printf("memory after song %d: engine %llu, heap %llu, audio files known %d\n", number,
		       static_cast<unsigned long long>(now.engine), static_cast<unsigned long long>(now.heap),
		       static_cast<int>(audioFileManager.audioFiles.getNumElements()));
		after_.push_back(now);
		size_t const n = after_.size() - 1;
		constexpr uint64_t kSlack = 256 << 10;
		if (n >= 16 && n % 2 == 0) {
			// The heap goes up and down with the hosted synths the last songs had (they keep what they took): the most it was
			// in the first half. The engine's own only grows.
			Memory then = after_[n / 2];
			for (size_t i = 0; i <= n / 2; i++) {
				then.heap = std::max(then.heap, after_[i].heap);
			}
			if (now.engine > then.engine + kSlack || now.heap > then.heap + kSlack) {
				stop(("memory leaks: a small song after " + std::to_string(n / 2) + " songs left engine "
				      + std::to_string(then.engine) + " and heap " + std::to_string(then.heap) + " bytes in use, after "
				      + std::to_string(n) + " songs " + std::to_string(now.engine) + " and " + std::to_string(now.heap))
				         .c_str());
			}
		}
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
		if (getRootUI() != &sessionView && getRootUI() != &arrangerView && upTo(3) != 0) {
			return inAClip();
		}
		switch (upTo(28)) {
		case 22:
			return aKnob();
		case 23:
			say("Shift and Record, resampling");
			return with(SHIFT, [&] { tap(RECORD); });
		case 24:
		case 25: {
			int const below = currentSong->sessionClips.getNumElements() - currentSong->songViewYScroll;
			say("a pad on an empty row, a new track");
			return tapPad(upTo(16), below >= 0 && below < kDisplayHeight ? below : row);
		}
		case 26: {
			int const by = upTo(2) == 0 ? 1 : -1;
			say("the select encoder, " + std::to_string(by));
			return getCurrentUI()->selectEncoderAction(by);
		}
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
	void aKnob() {
		if (upTo(3) == 0) {
			int const button = upTo(8);
			say("mod button " + std::to_string(button));
			getCurrentUI()->modButtonAction(button, true);
			moment();
			getCurrentUI()->modButtonAction(button, false);
		}
		int const knob = upTo(2);
		int const by = (upTo(2) == 0 ? 1 : -1) * (1 + upTo(8));
		say("gold knob " + std::to_string(knob) + ", " + std::to_string(by));
		getCurrentUI()->modEncoderAction(knob, by);
	}
	/// In a clip's view: what a player does there.
	void inAClip() {
		switch (upTo(16)) {
		case 0:
		case 1:
		case 2:
		case 3:
			say("in the clip: a note's pad");
			return tapPad(upTo(16), upTo(kDisplayHeight));
		case 4: {
			int const y = upTo(kDisplayHeight);
			say("in the clip: a row's audition pad, held");
			pad(kDisplayWidth + 1, y, true);
			loop_.run(0.02 * (1 + upTo(10)));
			return pad(kDisplayWidth + 1, y, false);
		}
		case 5:
		case 6: {
			int const by = upTo(2) == 0 ? 1 : -1;
			say("in the clip: its length, " + std::to_string(by));
			return with(SHIFT, [&] { getCurrentUI()->horizontalEncoderAction(by); });
		}
		case 7: {
			int const by = upTo(2) == 0 ? 1 : -1;
			say("in the clip: sideways, " + std::to_string(by));
			getCurrentUI()->horizontalEncoderAction(by);
			return;
		}
		case 8: {
			int const by = upTo(25) - 12;
			say("in the clip: up or down, " + std::to_string(by));
			getCurrentUI()->verticalEncoderAction(by, false);
			return;
		}
		case 9:
		case 10: {
			int const by = upTo(2) == 0 ? 1 : -1;
			say("in the clip: the next preset, " + std::to_string(by));
			return getCurrentUI()->selectEncoderAction(by);
		}
		case 11: {
			deluge::hid::Button const kinds[] = {SYNTH, KIT, MIDI};
			int const kind = upTo(3);
			say("in the clip: another kind of track, " + std::to_string(kind));
			return tap(kinds[kind]);
		}
		case 12:
			say("in the clip: Keyboard");
			return tap(KEYBOARD);
		case 13:
			say("in the clip: Scale");
			return tap(SCALE_MODE);
		case 14:
			say("in the clip: Play");
			return tap(PLAY);
		default:
			return aKnob();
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
	unsigned seed_ = 0; ///< The song's
	MainLoop loop_;
	std::vector<Memory> after_; ///< A small song's memory, after each song
};
} // namespace

// The session itself: only in the process that the test below starts (WILD_INSIDE).
TEST_GROUP(WildSessionInside){};

TEST(WildSessionInside, TheSession) {
	if (std::getenv("WILD_INSIDE") == nullptr) {
		return;
	}
	mountTheCard();
	theSeed = static_cast<unsigned>(fromEnv("WILD_SEED", 1));
	int const only = fromEnv("WILD_SONG", -1);
	int const songs = fromEnv("WILD_SONGS", 2);
	int const stepCap = fromEnv("WILD_STEPS", 1000);
	firmware_host::failureHook = [](char const* message) { stop(message); };
	std::signal(SIGSEGV, stopAtASignal);
	std::signal(SIGFPE, stopAtASignal);
	std::signal(SIGABRT, stopAtASignal);
	{
		Session session;
		for (theSong = only >= 0 ? only : 0; theSong < (only >= 0 ? only + 1 : songs); theSong++) {
			session.aSong(theSeed, theSong, stepCap);
		}
	}
	printf("wild session, seed %u: %d songs\n", theSeed, only >= 0 ? 1 : songs);
	std::fflush(stdout);
	_exit(0); // Its work is done: the other tests are the first process's
}

TEST_GROUP(WildSession){};

// A session in a process of its own, on a copy of the card: however it ends, this process and its card are as they were.
TEST(WildSession, APlayersSessionEndsWhole) {
	char const* const card = std::getenv("HEADLESS_CARD");
	if (card == nullptr) {
		printf("skipped: no card (HEADLESS_CARD)\n");
		return;
	}
	char program[4096];
	ssize_t const length = readlink("/proc/self/exe", program, sizeof program - 1);
	CHECK(length > 0);
	program[length] = 0;
	std::string const itsCard = std::string(card) + ".wild";
	std::error_code failed;
	std::filesystem::copy_file(card, itsCard, std::filesystem::copy_options::overwrite_existing, failed);
	CHECK_TEXT(!failed, "the card couldn't be copied for the session");
	int ends[2];
	CHECK(pipe(ends) == 0);
	std::fflush(stdout);
	pid_t const child = fork();
	if (child == 0) {
		dup2(ends[1], STDOUT_FILENO);
		dup2(ends[1], STDERR_FILENO);
		close(ends[0]);
		close(ends[1]);
		setenv("HEADLESS_CARD", itsCard.c_str(), 1);
		setenv("WILD_INSIDE", "1", 1);
		execl(program, program, "-sg", "WildSessionInside", static_cast<char*>(nullptr));
		_exit(127);
	}
	close(ends[1]);
	std::string said;
	auto const until = std::chrono::steady_clock::now() + std::chrono::seconds(fromEnv("WILD_LIMIT", 240));
	bool late = false;
	for (;;) {
		auto const left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
		if (left.count() <= 0) {
			late = true;
			kill(child, SIGKILL);
			break;
		}
		pollfd wait{ends[0], POLLIN, 0};
		if (poll(&wait, 1, static_cast<int>(left.count())) <= 0) {
			continue;
		}
		char some[4096];
		ssize_t const got = read(ends[0], some, sizeof some);
		if (got <= 0) {
			break;
		}
		said.append(some, static_cast<size_t>(got));
	}
	close(ends[0]);
	int status = 0;
	waitpid(child, &status, 0);
	if (!late && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
		size_t const line = said.rfind("wild session, seed");
		printf("%s", line == std::string::npos ? "" : said.substr(line).c_str());
		return;
	}
	printf("%s\n", said.c_str());
	size_t const why = said.rfind("WILD SESSION STOP");
	std::string const reason = late                         ? "the session didn't end in its time (WILD_LIMIT): a freeze?"
	                           : why != std::string::npos ? said.substr(why, said.find('\n', why) - why)
	                                                      : "the session's process ended with status " + std::to_string(status);
	FAIL(reason.c_str());
}
