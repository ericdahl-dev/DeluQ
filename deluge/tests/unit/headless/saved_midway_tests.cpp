// Songs saved in the middle of a take, and loaded again when it is over: they have what the player heard, the take as long as it
// became, in time, at the tempo it set (engine patch 0121). One whose take broke off has it as far as it goes, in time, and an
// overdub that broke off leaves the clip what it had. Needs a card like a real one's (HEADLESS_CARD, 32 KiB clusters).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip_instance.h"
#include "model/output.h"
#include "model/sample/sample.h"
#include "model/sample/sample_recorder.h"
#include "nearly_full.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "storage/audio/audio_file_manager.h"
#include <optional>
#include <string>
#include <vector>

using namespace sampled_song;

namespace {
constexpr int kBar = 384; // ticks: 2 s at 120 BPM

/// The tests' song: a synth playing a steady 441 Hz, and an audio clip that records it.
SongFile aSong(std::string const& path = "", int end = 0, int clipTicks = kBar, char const* mode = "Player", double bpm = 120) {
	SongFile song(bpm);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, kBar}}));
	song.audioClip(path, 0, end, clipTicks, "isArmedForRecording=\"1\"",
	               std::string("mode=\"") + mode + "\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
	return song;
}
AudioClip& audioClip(int index = 1) {
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(index);
	CHECK(clip->type == ClipType::AUDIO);
	return static_cast<AudioClip&>(*clip);
}
void record() {
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
}
void stop(MainLoop& loop) {
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
}
/// The clip's pad: its recording ends with its loop.
void endWithTheLoop(AudioClip& clip) {
	session.toggleClipStatus(&clip, nullptr, false, 0);
}
void save(char const* name) {
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set(name);
	CHECK(saveSongUI.performSave(true));
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
}
/// The song of this name, its samples read from the card afresh as after a restart.
void loadAfresh(MainLoop& loop, char const* name) {
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.2);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	for (int i = audioFileManager.audioFiles.getNumElements() - 1; i >= 0; i--) {
		auto* const file = static_cast<AudioFile*>(audioFileManager.audioFiles.getElement(i));
		if (file->numReasonsToBeLoaded == 0) {
			audioFileManager.deleteUnusedAudioFileFromMemory(*file, i);
		}
	}
	loadSong(std::string("SONGS/") + name + ".XML");
	loop.run(0.2);
}
/// What decides how an audio clip sounds.
struct Has {
	std::string file;
	int start, end, ticks;
	uint64_t tempo;
};
Has has(AudioClip& clip) {
	return {clip.sampleHolder.filePath.get(), (int)clip.sampleHolder.startPos, (int)clip.sampleHolder.endPos, clip.loopLength,
	        currentSong->timePerTimerTickBig};
}
void isTheSame(Has const& heard, Has const& loaded, char const* when) {
	STRCMP_EQUAL_TEXT(heard.file.c_str(), loaded.file.c_str(), when);
	CHECK_EQUAL_TEXT(heard.ticks, loaded.ticks, when);
	CHECK_EQUAL_TEXT(heard.start, loaded.start, when);
	LONGS_EQUAL_TEXT(heard.end, loaded.end, when);
	DOUBLES_EQUAL_TEXT((double)heard.tempo, (double)loaded.tempo, heard.tempo * 1e-6, when);
}
/// The audio clip by itself, the synth muted.
Heard playedAlone(MainLoop& loop, double seconds) {
	currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = false;
	playbackHandler.playButtonPressed(0);
	Heard const heard = loop.hear(seconds);
	playbackHandler.endPlayback();
	loop.run(0.1);
	return heard;
}
} // namespace

TEST_GROUP(SavedMidway) {
	void setup() override {
		if (!noRealCard()) { // which mounts it, and so starts the firmware
			changeRootUI(&sessionView);
		}
	}
	void teardown() override {
		playbackHandler.recording = RecordingMode::OFF;
		SampleRecorder::millisecondsBetweenSaves = betweenSaves;
		display->cancelPopup();
	}
	uint32_t const betweenSaves = SampleRecorder::millisecondsBetweenSaves;
};

// Half a bar at the save, one and a half when it is over.
TEST(SavedMidway, ATakeThatWentOnPastItsBarsHasAllOfThem) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aSong("", 0, kBar / 2));
	record();
	loop.run(0.5);
	save("MIDWAY");
	loop.run(1.8);
	endWithTheLoop(audioClip());
	loop.run(1);
	CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
	stop(loop);
	Has const heard = has(audioClip());
	CHECK_EQUAL(3 * kBar / 2, heard.ticks); // or this shows nothing
	loadAfresh(loop, "MIDWAY");
	isTheSame(heard, has(audioClip()), "loaded");
	SOUNDS_AS(441, playedAlone(loop, 3), 0.1, 2.9);
}

// The arranger: the take is as long there as it became, by the squares that are shown. It was one tick long.
TEST(SavedMidway, ATakeInTheArrangerIsAsLongThereAsItBecame) {
	if (noRealCard()) {
		return;
	}
	struct Case {
		double more;  ///< seconds after the save
		bool another; ///< another clip stands in its way, two bars from the start
	};
	for (Case const& at : {Case{1.6, false}, Case{2.3, false}, Case{3.1, true}}) {
		std::string const when = std::to_string(at.more) + " s more";
		MainLoop loop;
		loadSong(aSong(putWav("SINE300", 2, sine(300)), 88200));
		Output& track = *audioClip().output;
		if (at.another) {
			int const i = track.clipInstances.insertAtKey(2 * kBar - 48);
			ClipInstance* const instance = track.clipInstances.getElement(i);
			instance->clip = &audioClip();
			instance->length = kBar;
		}
		// The synth plays in the arranger too
		Output& synth = *currentSong->sessionClips.getClipAtIndex(0)->output;
		ClipInstance* const tone = synth.clipInstances.getElement(synth.clipInstances.insertAtKey(0));
		tone->clip = currentSong->sessionClips.getClipAtIndex(0);
		tone->length = 4 * kBar;
		track.armedForRecording = true;
		currentSong->lastClipInstanceEnteredStartPos = 0;
		record();
		POINTERS_EQUAL(&arrangement, currentPlaybackMode);
		loop.run(0.8);
		CHECK(track.recordingInArrangement);
		save("MIDARR");
		loop.run(at.more);
		stop(loop);
		CHECK_FALSE(track.recordingInArrangement);
		ClipInstance const heardAt = *track.clipInstances.getElement(0);
		Has const heard = has(static_cast<AudioClip&>(*heardAt.clip));
		CHECK_COMPARE(heard.ticks, >, 192);
		loadAfresh(loop, "MIDARR");
		auto& instances = audioClip().output->clipInstances;
		CHECK_EQUAL(at.another ? 2 : 1, instances.getNumElements());
		ClipInstance const& loadedAt = *instances.getElement(0);
		CHECK_EQUAL_TEXT(heardAt.pos, loadedAt.pos, when.c_str());
		CHECK_EQUAL_TEXT(heardAt.length, loadedAt.length, when.c_str());
		Has const loaded = has(static_cast<AudioClip&>(*loadedAt.clip));
		STRCMP_EQUAL(heard.file.c_str(), loaded.file.c_str());
		CHECK_EQUAL_TEXT(heard.ticks, loaded.ticks, when.c_str());
		DOUBLES_EQUAL_TEXT(heard.end, loaded.end, 300, when.c_str()); // a tick or so: 7 ms
		currentSong->sessionClips.getClipAtIndex(0)->output->mutedInArrangementMode = true;
		currentSong->lastClipInstanceEnteredStartPos = 0;
		playbackHandler.playButtonPressed(0);
		double const lasts = std::min(heard.ticks / 192.0, 0.8 + at.more);
		SOUNDS_AS(441, loop.hear(lasts), 0.1, lasts - 0.1);
		stop(loop);
		currentSong->lastClipInstanceEnteredStartPos = -1;
	}
}

// With no clock yet the take's length sets the tempo, and the lengths of all the clips that record.
TEST(SavedMidway, ATakeThatSetTheTempoHasSetItWhenItIsLoadedToo) {
	if (noRealCard()) {
		return;
	}
	for (double const more : {0.9, 0.2, 2.4}) {
		std::string const when = std::to_string(more) + " s more";
		MainLoop loop;
		SongFile song(120);
		for (int i = 0; i < 2; i++) {
			song.audioClip("", 0, 0, kBar, "isArmedForRecording=\"1\"", "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
		}
		loadSong(song);
		record();
		loop.run(0.5);
		CHECK_FALSE(playbackHandler.isEitherClockActive());
		CHECK(audioClip(0).getCurrentlyRecordingLinearly() && audioClip(1).getCurrentlyRecordingLinearly());
		uint64_t const before = currentSong->timePerTimerTickBig;
		save("MIDTEMPO");
		loop.run(more);
		playbackHandler.playButtonPressed(0);
		stop(loop);
		Has const heard = has(audioClip(0)), other = has(audioClip(1));
		CHECK(heard.tempo != before); // or this shows nothing
		loadAfresh(loop, "MIDTEMPO");
		isTheSame(heard, has(audioClip(0)), when.c_str());
		isTheSame(other, has(audioClip(1)), when.c_str());
		CHECK_EQUAL(heard.ticks, audioClip(0).originalLength);
	}
}

// An overdub in place, onto the recording a looper's clip has.
TEST(SavedMidway, AnOverdubInPlaceIsInTheSong) {
	if (noRealCard()) {
		return;
	}
	for (double const at : {0.5, 1.5}) { // in its first round, and in its second
		std::string const when = "saved at " + std::to_string(at) + " s";
		MainLoop loop;
		std::string const before = putWav("SINE300H", 1, sine(300));
		loadSong(aSong(before, 44100, kBar / 2, "Looper/FX"));
		record();
		loop.run(at);
		CHECK(audioClip().getCurrentlyRecordingLinearly());
		CHECK_FALSE(audioClip().isEmpty());
		save("MIDDUB");
		loop.run(1.7 - at);
		endWithTheLoop(audioClip());
		loop.run(1);
		CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
		stop(loop);
		Has const heard = has(audioClip());
		CHECK_EQUAL(kBar, heard.ticks);
		CHECK(heard.file != before);
		loadAfresh(loop, "MIDDUB");
		isTheSame(heard, has(audioClip()), when.c_str());
		STRCMP_EQUAL(heard.file.c_str(), audioClip().name.get());
	}
}

// One that broke off, here as the player stopped: the clip has what it had, as it had it, which the player heard last.
TEST(SavedMidway, AnOverdubThatBrokeOffLeavesTheClipWhatItHad) {
	if (noRealCard()) {
		return;
	}
	for (double const at : {0.3, 1.5}) {
		std::string const when = "saved at " + std::to_string(at) + " s";
		MainLoop loop;
		std::string const before = putWav("SINE300H", 1, sine(300));
		loadSong(aSong(before, 40000, kBar / 2, "Looper/FX"));
		Has const had = has(audioClip());
		record();
		loop.run(at);
		CHECK(audioClip().getCurrentlyRecordingLinearly());
		save("MIDDUB");
		loop.run(0.2);
		stop(loop);
		loadAfresh(loop, "MIDDUB");
		isTheSame(had, has(audioClip()), when.c_str());
	}
}

// The card fills up after the save. What it took is in time; it was stretched over all of the clip.
TEST(SavedMidway, ATakeAFullCardCutShortIsInTimeAsFarAsItGoes) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SampleRecorder::millisecondsBetweenSaves = 100;
	loadSong(aSong());
	record();
	loop.run(0.3);
	save("MIDFULL");
	std::optional<NearlyFull> full(3);
	endWithTheLoop(audioClip());
	loop.run(2);
	stop(loop);
	CHECK_FALSE(audioClip().isEmpty());
	full.reset();
	loadAfresh(loop, "MIDFULL");
	double const lasts = static_cast<Sample*>(audioClip().sampleHolder.audioFile)->lengthInSamples / 44100.0;
	CHECK(lasts > 0.4 && lasts < 1.5); // or this shows nothing
	Heard const heard = playedAlone(loop, 2 + lasts);
	SOUNDS_AS(441, heard, 0.1, lasts - 0.1);
	IS_SILENT(heard, lasts + 0.05, 1.95);
	SOUNDS_AS(441, heard, 2.1, 1.9 + lasts);
}

// Saved again without having been played, and on another day: nothing more changes.
TEST(SavedMidway, SavedAgainItIsAsItWasLoaded) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aSong("", 0, kBar / 2));
	record();
	loop.run(0.5);
	save("MIDWAY");
	loop.run(1.2);
	endWithTheLoop(audioClip());
	loop.run(1);
	stop(loop);
	Has const heard = has(audioClip());
	loadAfresh(loop, "MIDWAY");
	save("MIDWAY2");
	std::string const text = readCardFile("SONGS/MIDWAY2.XML");
	CHECK(text.find("deluqTake") == std::string::npos);
	loadAfresh(loop, "MIDWAY2");
	isTheSame(heard, has(audioClip()), "saved again");
}

// A song that an earlier version saved in the middle of a take, which says no more than that, is as it was with that version.
TEST(SavedMidway, AnEarlierVersionsSongIsLoadedAsItWas) {
	if (noRealCard()) {
		return;
	}
	std::string const path = putWav("ONESECOND", 1, sine(441));
	loadSong(SongFile(120).audioClip(path, 0, 0, kBar, "deluqAmidTake=\"1\""));
	Has const loaded = has(audioClip(0));
	CHECK_EQUAL(44100, loaded.end);
	CHECK_EQUAL(kBar, loaded.ticks);
}
