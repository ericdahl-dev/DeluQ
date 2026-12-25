// Recording into an audio clip: from another track or the mix, which needs no input, and from the inputs DeluQ
// doesn't have (sampled_song.h's songs, played by the engine's whole main loop in simulated time: its card tasks write
// the recording as it is made).
#include "sampled_song.h"
#include "card_by_hand.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/save/save_song_ui.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "playback/mode/session.h"
#include "simulated_time.h"

using namespace sampled_song;

// audio_engine.cpp's own, which its header doesn't declare: what of the last render is still to be played.
namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace {
/// The main loop, playing to a card the test takes the periods of; every read asked for is done by the next period.
class MainLoop {
public:
	void run(double seconds) { time_.run(seconds); }
	/// What the card is played for this long.
	Heard hear(double seconds) {
		frames_.clear();
		run(seconds);
		Heard heard;
		for (size_t i = 0; i + 1 < frames_.size(); i += 2) {
			heard.left.push_back(frames_[i] / 2147483648.0);
			heard.right.push_back(frames_[i + 1] / 2147483648.0);
		}
		return heard;
	}

private:
	CardByHand card_;
	std::vector<int32_t> frames_;
	SimulatedTime time_{[this] {
		offline_render::readWhatWasAskedFor();
		card_.takePeriod(&frames_);
	}};
};

/// A song of a synth playing a steady 441 Hz and an empty audio clip, a bar long, recording from this input; plays and
/// records a bar of it, as Record then Play then the clip's pad do, and stops. The clip. As Play is pressed, this many
/// samples of the last render are still to be played.
AudioClip& recordABarFrom(std::string const& input, MainLoop& loop, int left = 0) {
	loadSong(SongFile(120)
	             .synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                    "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	             .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                        "mode=\"Sampler\" inputChannel=\"" + input + "\" outputRecordingIndex=\"0\""));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(1);
	CHECK(clip->type == ClipType::AUDIO);
	auto& audio = static_cast<AudioClip&>(*clip);
	CHECK(audio.isEmpty());
	AudioEngine::renderingBufferOutputPos = AudioEngine::renderingMemory.data();
	AudioEngine::renderingBufferOutputEnd = AudioEngine::renderingBufferOutputPos + left;
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	CHECK(clip->getCurrentlyRecordingLinearly());
	session.toggleClipStatus(clip, nullptr, false, 0); // Its pad: the recording ends with the bar
	loop.run(2);
	CHECK_FALSE(clip->getCurrentlyRecordingLinearly());
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5); // The rest of it written to the card
	return audio;
}
/// The recorded clip played by itself, the synth muted.
Heard playedAlone(MainLoop& loop) {
	currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = false;
	playbackHandler.playButtonPressed(0);
	Heard const heard = loop.hear(2.5);
	playbackHandler.endPlayback();
	loop.run(0.1);
	return heard;
}
} // namespace

TEST_GROUP(AudioClipRecording) {
	void teardown() override { playbackHandler.recording = RecordingMode::OFF; }
};

// Play pressed while some of the last render waits for room in the codec's ring, as it can be. That is no part of a
// recording of a track, which takes what the track renders from then on; it was waited for all the same, so the
// recording came out that much short, its start missing (engine patch 0030).
TEST(AudioClipRecording, ItsLengthIsTheBarsWhateverTheLastRenderLeft) {
	if (noRealCard()) {
		return;
	}
	for (char const* const input : {"specificTrack", "mix", "output"}) {
		for (int const left : {0, 16, 100}) {
			mountTheCard();
			MainLoop loop;
			AudioClip& clip = recordABarFrom(input, loop, left);
			CHECK_FALSE(clip.isEmpty());
			std::string const what = std::string(input) + ", with " + std::to_string(left) + " samples left";
			CHECK_EQUAL_TEXT(2 * 44100, static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples, what.c_str());
		}
	}
}

TEST(AudioClipRecording, AnotherTrackOrTheMixIsRecordedInTimeAndPlaysBack) {
	if (noRealCard()) {
		return;
	}
	for (char const* const input : {"specificTrack", "mix"}) {
		mountTheCard();
		MainLoop loop;
		AudioClip& clip = recordABarFrom(input, loop);
		CHECK_FALSE(clip.isEmpty());
		CHECK_EQUAL(2 * 44100, static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples); // a bar at 120 BPM
		// Within each bar: a recorded bar starts with a millisecond or so of silence, the song's first note sounding that
		// much after the bar begins, as the engine plays it.
		Heard const heard = playedAlone(loop);
		SOUNDS_AS(441, heard, 0.1, 1.9);
		SOUNDS_AS(441, heard, 2.1, 2.4);
	}
}

// DeluQ has no audio input yet: a clip that records one records silence, and the engine plays on.
TEST(AudioClipRecording, AnInputRecordsSilence) {
	if (noRealCard()) {
		return;
	}
	for (char const* const input : {"left", "right", "stereo", "balanced", "usb"}) {
		mountTheCard();
		MainLoop loop;
		AudioClip& clip = recordABarFrom(input, loop);
		CHECK_FALSE(clip.isEmpty());
		Heard const heard = playedAlone(loop);
		IS_SILENT(heard, 0.1, 2.4);
	}
}

// A recording given up, here by loading another song in the middle of it, leaves nothing on the card: its file is deleted
// with its clusters. They stayed taken, by no file, until the card was full (engine patch 0027).
TEST(AudioClipRecording, OneGivenUpLeavesTheCardAsItWas) {
	if (noRealCard()) {
		return;
	}
	auto const freeClusters = [] {
		DWORD clusters = 0;
		FATFS* card = nullptr;
		CHECK_EQUAL(FR_OK, f_getfree("", &clusters, &card));
		return clusters;
	};
	MainLoop loop;
	SongFile song(120);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	    .audioClip("", 0, 0, 384 * 4, "isArmedForRecording=\"1\"",
	               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
	loadSong(song);
	DWORD before = 0;
	for (int i = 0; i < 2; i++) { // the first makes the folder for them, which stays
		before = freeClusters();
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		loop.run(2);
		CHECK(currentSong->sessionClips.getClipAtIndex(1)->getCurrentlyRecordingLinearly());
		CHECK(freeClusters() < before);
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		loop.run(0.2);
		loadSong(song);
		loop.run(0.2);
	}
	CHECK_EQUAL(before, freeClusters());
}

// A song saved while one of its clips is still recording moves the recording's file to its place among the clips'
// recordings, and the rest is recorded there. The file moved was empty, for good: what had been recorded was lost, and
// its clusters taken by no file (engine patch 0027).
TEST(AudioClipRecording, OneGoesOnWhenItsSongIsSaved) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(SongFile(120)
	             .synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                    "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	             .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                        "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(1);
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(1);
	CHECK(clip->getCurrentlyRecordingLinearly());
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("MIDTAKE");
	CHECK(saveSongUI.performSave(true));
	CHECK(clip->getCurrentlyRecordingLinearly());
	session.toggleClipStatus(clip, nullptr, false, 0); // Its pad: the recording ends with the bar
	loop.run(2);
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
	std::string const path = static_cast<AudioClip*>(clip)->sampleHolder.filePath.get();
	STRCMP_CONTAINS("SAMPLES/CLIPS/", path.c_str());
	std::string const wav = readCardFile(path);
	CHECK(wav.size() > 2 * 44100 * 3 * 2); // a bar of 2 s, 24 bits, stereo
	CHECK(wav.starts_with("RIFF"));
	soundsAs(441, playedAlone(loop), 0.2, 1.8, __FILE__, __LINE__);
}

// The button that ends a recording is taken to have been pressed a little before it is heard of, and that much is taken
// off. Ended sooner than that after its start, a recording had less than nothing left, and its file was made as long as
// the card had room for: no song could be saved after (engine patch 0035).
TEST(AudioClipRecording, OneEndedAtOnceDoesNotFillTheCard) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	MainLoop loop;
	loop.run(0.1);
	auto const room = [] {
		DWORD clusters = 0;
		FATFS* card = nullptr;
		CHECK_EQUAL(FR_OK, f_getfree("", &clusters, &card));
		return static_cast<int>(clusters);
	};
	int const before = room();
	CHECK(audioRecorder.beginOutputRecording());
	SampleRecorder* const recorder = audioRecorder.recorder;
	for (int i = 0; i < 100 && recorder->numSamplesCaptured == 0; i++) {
		loop.run(0.001);
	}
	int const captured = recorder->numSamplesCaptured;
	CHECK(captured > 0 && captured < kInternalButtonPressLatency);
	audioRecorder.endRecordingSoon(kInternalButtonPressLatency);
	LONGS_EQUAL(captured, recorder->sample->lengthInSamples);
	loop.run(1);
	CHECK(audioRecorder.recordingSource == AudioInputChannel::NONE); // it has ended
	CHECK_COMPARE(before - room(), <=, 8);
}
