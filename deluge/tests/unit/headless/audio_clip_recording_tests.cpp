// Recording into an audio clip: from another track or the mix, which needs no input, and from the inputs DeluQ
// doesn't have (sampled_song.h's songs, played by the engine's whole main loop in simulated time: its card tasks write
// the recording as it is made).
#include "sampled_song.h"
#include "card_by_hand.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "playback/mode/session.h"
#include "simulated_time.h"

using namespace sampled_song;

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
/// records a bar of it, as Record then Play then the clip's pad do, and stops. The clip.
AudioClip& recordABarFrom(std::string const& input, MainLoop& loop) {
	loadSong(SongFile(120)
	             .synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                    "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	             .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                        "mode=\"Sampler\" inputChannel=\"" + input + "\" outputRecordingIndex=\"0\""));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(1);
	CHECK(clip->type == ClipType::AUDIO);
	auto& audio = static_cast<AudioClip&>(*clip);
	CHECK(audio.isEmpty());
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
