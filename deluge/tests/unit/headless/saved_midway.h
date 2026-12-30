// Songs saved in the middle of a take, for the tests of what they have when they are loaded again (saved_midway_tests.cpp,
// take_ends_tests.cpp): a take made, its song saved, and loaded as after a restart.
#pragma once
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


namespace saved_midway {
using namespace sampled_song;
constexpr int kBar = 384; // ticks: 2 s at 120 BPM

/// The tests' song: a synth playing a steady 441 Hz, and an audio clip that records it.
inline SongFile aSong(std::string const& path = "", int end = 0, int clipTicks = kBar, char const* mode = "Player", double bpm = 120) {
	SongFile song(bpm);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, kBar}}));
	song.audioClip(path, 0, end, clipTicks, "isArmedForRecording=\"1\"",
	               std::string("mode=\"") + mode + "\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
	return song;
}
inline AudioClip& audioClip(int index = 1) {
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(index);
	CHECK(clip->type == ClipType::AUDIO);
	return static_cast<AudioClip&>(*clip);
}
inline void record() {
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
}
inline void stop(MainLoop& loop) {
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
}
/// The clip's pad: its recording ends with its loop.
inline void endWithTheLoop(AudioClip& clip) {
	session.toggleClipStatus(&clip, nullptr, false, 0);
}
inline void save(char const* name) {
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set(name);
	CHECK(saveSongUI.performSave(true));
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
}
/// Takes every sample that nothing uses out of memory.
inline void forgetSamples() {
	for (int i = audioFileManager.audioFiles.getNumElements() - 1; i >= 0; i--) {
		auto* const file = static_cast<AudioFile*>(audioFileManager.audioFiles.getElement(i));
		if (file->numReasonsToBeLoaded == 0) {
			audioFileManager.deleteUnusedAudioFileFromMemory(*file, i);
		}
	}
}
/// The song of this name, its samples read from the card afresh as after a restart.
inline void loadAfresh(MainLoop& loop, char const* name) {
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.2);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	forgetSamples();
	loadSong(std::string("SONGS/") + name + ".XML");
	loop.run(0.2);
}
/// What decides how an audio clip sounds.
struct Has {
	std::string file;
	int start, end, ticks;
	uint64_t tempo;
};
inline Has has(AudioClip& clip) {
	return {clip.sampleHolder.filePath.get(), (int)clip.sampleHolder.startPos, (int)clip.sampleHolder.endPos, clip.loopLength,
	        currentSong->timePerTimerTickBig};
}
inline void isTheSame(Has const& heard, Has const& loaded, char const* when) {
	STRCMP_EQUAL_TEXT(heard.file.c_str(), loaded.file.c_str(), when);
	CHECK_EQUAL_TEXT(heard.ticks, loaded.ticks, when);
	CHECK_EQUAL_TEXT(heard.start, loaded.start, when);
	LONGS_EQUAL_TEXT(heard.end, loaded.end, when);
	DOUBLES_EQUAL_TEXT((double)heard.tempo, (double)loaded.tempo, heard.tempo * 1e-6, when);
}
/// The audio clip by itself, the synth muted.
inline Heard playedAlone(MainLoop& loop, double seconds) {
	currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = false;
	playbackHandler.playButtonPressed(0);
	Heard const heard = loop.hear(seconds);
	playbackHandler.endPlayback();
	loop.run(0.1);
	return heard;
}
} // namespace saved_midway
