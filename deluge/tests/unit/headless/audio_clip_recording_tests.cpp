// Recording into an audio clip: from another track or the mix, which needs no input, and from the inputs DeluQ
// doesn't have (sampled_song.h's songs, played by the engine's whole main loop in simulated time: its card tasks write
// the recording as it is made).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/views/session_view.h"
#include "gui/waveform/waveform_render_data.h"
#include "gui/waveform/waveform_renderer.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/display/display.h"
#include "host_card.h"
#include "nearly_full.h"
#include "model/clip/audio_clip.h"
#include "model/model_stack.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "playback/mode/session.h"
#include "popup_text.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using namespace sampled_song;

// audio_engine.cpp's own, which its header doesn't declare: what of the last render is still to be played.
namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace {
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
	void teardown() override {
		playbackHandler.recording = RecordingMode::OFF;
		host_card::setBeforeOwnTransfer(nullptr);
		SampleRecorder::millisecondsBetweenSaves = betweenSaves;
	}
	uint32_t const betweenSaves = SampleRecorder::millisecondsBetweenSaves;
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

namespace {
/// A song of a synth playing a steady 441 Hz, and an audio clip that has recorded so much of its bar and is still at it. The
/// clip.
AudioClip& amidATake(MainLoop& loop, double seconds = 1, std::string const& input = "mix") {
	loadSong(SongFile(120)
	             .synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                    "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	             .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                        "mode=\"Sampler\" inputChannel=\"" + input + "\" outputRecordingIndex=\"0\""));
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	if (seconds > 0) {
		loop.run(seconds);
	}
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK(clip.getCurrentlyRecordingLinearly());
	return clip;
}
void saveAmidATake(char const* name, bool collecting = false) {
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set(name);
	saveSongUI.collectingSamples = collecting;
	CHECK(saveSongUI.performSave(true));
}
void stopRecording(MainLoop& loop) {
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
}
} // namespace

// The song saved in the middle of a take named no recording: loaded again, its clip was empty, the take on the card
// (engine patch 0101).
TEST(AudioClipRecording, ASongSavedAmidATakeHasTheTakeWhenItIsLoadedAgain) {
	if (noRealCard()) {
		return;
	}
	for (bool const collecting : {false, true}) {
		MainLoop loop;
		AudioClip& clip = amidATake(loop);
		saveAmidATake("AMIDTAKE", collecting);
		CHECK(clip.getCurrentlyRecordingLinearly());
		session.toggleClipStatus(&clip, nullptr, false, 0); // Its pad: the recording ends with the bar
		loop.run(2);
		stopRecording(loop);
		loadSong("SONGS/AMIDTAKE.XML");
		loop.run(0.2);
		auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
		CHECK_FALSE(again.isEmpty());
		CHECK_EQUAL(2 * 44100, static_cast<Sample*>(again.sampleHolder.audioFile)->lengthInSamples);
		soundsAs(441, playedAlone(loop), 0.2, 1.8, __FILE__, __LINE__);
	}
}

// Such a take, given up by loading another song, is in a saved song: its file stays, and plays as far as it was written, in time
// (engine patch 0121; it was stretched over the clip's whole bar).
TEST(AudioClipRecording, ATakeGivenUpStaysOnTheCardIfASavedSongHasIt) {
	if (noRealCard()) {
		return;
	}
	for (bool const another : {true, false}) { // or by loading the saved song itself
		MainLoop loop;
		amidATake(loop);
		saveAmidATake("AMIDTAKE");
		stopRecording(loop);
		if (another) {
			loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
			loop.run(0.2);
		}
		loadSong("SONGS/AMIDTAKE.XML");
		loop.run(0.2);
		auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
		CHECK_FALSE(again.isEmpty());
		uint32_t const samples = static_cast<Sample*>(again.sampleHolder.audioFile)->lengthInSamples;
		CHECK(samples > 44100 / 2);
		CHECK(samples < 2 * 44100);
		CHECK_EQUAL(2 * 44100, (int)again.sampleHolder.endPos); // the bar's
		std::string const wav = readCardFile(again.sampleHolder.filePath.get());
		CHECK_EQUAL(44 + samples * 6, wav.size());
		uint32_t inItsHeader = 0;
		std::memcpy(&inItsHeader, wav.data() + 40, 4);
		CHECK_EQUAL(samples * 6, inItsHeader);
		Heard const heard = playedAlone(loop);
		SOUNDS_AS(441, heard, 0.1, samples / 44100.0 - 0.1);
		IS_SILENT(heard, samples / 44100.0 + 0.05, 1.95);
	}
}

// Saved before the take's first turn at the card, when it has no file yet, nor a name: the save said all was well, and the
// clip was empty when the song was loaded again. It is given its file first.
TEST(AudioClipRecording, ASongSavedAsATakeStartsHasItToo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	AudioClip& clip = amidATake(loop, 0);
	CHECK(clip.recorder->filePathCreated.isEmpty()); // or this shows nothing
	saveAmidATake("AMIDTAKE");
	loop.run(1);
	CHECK(clip.getCurrentlyRecordingLinearly());
	session.toggleClipStatus(&clip, nullptr, false, 0);
	loop.run(2);
	stopRecording(loop);
	loadSong("SONGS/AMIDTAKE.XML");
	loop.run(0.2);
	auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK_FALSE(again.isEmpty());
	soundsAs(441, playedAlone(loop), 0.2, 1.8, __FILE__, __LINE__);
}

// A take that can't be given a file isn't in the song, and the player is told.
TEST(AudioClipRecording, ASongSavedWithoutItsTakeSaysSo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	AudioClip& clip = amidATake(loop, 0);
	CHECK(clip.recorder->filePathCreated.isEmpty());
	clip.recorder->hadCardError = true;
	saveAmidATake("AMIDTAKE");
	CHECK(std::string(popup_text::slot().read().text.data()).find("error moving temp files") != std::string::npos);
	stopRecording(loop);
	display->cancelPopup();
}

// The track recorded from is deleted: the take ends there, all of it. A saved song had it up to the last time it was saved on
// the way, 5 s before or more.
TEST(AudioClipRecording, ATakeWhoseSourceIsDeletedIsWholeUpToThere) {
	if (noRealCard()) {
		return;
	}
	enum class Then { stopped, stoppedAtOnce, ended };
	for (Then const then : {Then::stoppedAtOnce, Then::stopped, Then::ended}) {
		MainLoop loop;
		loadSong(SongFile(120)
		             .audioClip(putWav("SINE441L", 2, sine(441)), 0, 88200, 384)
		             .audioClip("", 0, 0, 384 * 8, "isArmedForRecording=\"1\"",
		                        "mode=\"Sampler\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"")
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}), 384));
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		loop.run(1);
		auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
		CHECK(clip.getCurrentlyRecordingLinearly());
		Output* const source = currentSong->sessionClips.getClipAtIndex(0)->output;
		POINTERS_EQUAL(source, clip.recorder->outputRecordingFrom);
		saveAmidATake("AMIDTAKE");
		loop.run(7);
		CHECK(clip.getCurrentlyRecordingLinearly());
		currentUIMode = UI_MODE_NONE;
		changeRootUI(&sessionView);
		currentSong->setInputTickScaleClip(nullptr);
		sessionView.removeClip(currentSong->sessionClips.getClipAtIndex(0));
		uint32_t const captured = clip.recorder->numSamplesCaptured;
		CHECK(captured > 7 * 44100);
		CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
		if (then == Then::stoppedAtOnce) { // while the rest of the take is still to be written
			CHECK(clip.recorder->firstUnwrittenClusterIndex <= clip.recorder->currentRecordClusterIndex);
			CHECK(clip.recorder->status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING);
			clip.abortRecording(); // as stopping, or loading a song, does
		}
		else {
			loop.run(0.5);
		}
		if (then == Then::ended) { // its pad: the clip gets what there is
			CHECK(clip.getCurrentlyRecordingLinearly());
			session.toggleClipStatus(&clip, nullptr, false, 0);
			loop.run(10);
			CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
			CHECK_FALSE(clip.isEmpty());
			CHECK_EQUAL(captured, (uint32_t)static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples);
		}
		stopRecording(loop);
		loadSong("SONGS/AMIDTAKE.XML");
		loop.run(0.2);
		auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
		CHECK_FALSE(again.isEmpty());
		CHECK_EQUAL(captured, (uint32_t)static_cast<Sample*>(again.sampleHolder.audioFile)->lengthInSamples);
		POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	}
}

// The saved clip plays what the one it was saved from does once the take is over: not a part that was cut out of what the
// clip had before, nor the margins an input is recorded with.
TEST(AudioClipRecording, ATakeSavedOnItsWayHasItsOwnStartAndEnd) {
	if (noRealCard()) {
		return;
	}
	for (bool const margins : {false, true}) {
		MainLoop loop;
		std::string const input = margins ? "left" : "mix"; // what comes from outside has them
		loadSong(SongFile(120)
		             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 384}}))
		             .audioClip(putWav("TRIMMED", 1, sine(300)), 11025, 33075, 384, "isArmedForRecording=\"1\"",
		                        "mode=\"Sampler\" inputChannel=\"" + input + "\" outputRecordingIndex=\"0\""));
		auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
		char memory[MODEL_STACK_MAX_SIZE];
		clip.clear(nullptr, setupModelStackWithTimelineCounter(memory, currentSong, &clip), true, true);
		CHECK(clip.isEmpty());
		clip.armedForRecording = true;
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		loop.run(1);
		CHECK(clip.getCurrentlyRecordingLinearly());
		CHECK_EQUAL(margins, clip.recorder->recordingExtraMargins);
		saveAmidATake("AMIDTAKE");
		session.toggleClipStatus(&clip, nullptr, false, 0);
		loop.run(2);
		stopRecording(loop);
		CHECK_FALSE(clip.isEmpty());
		auto const start = (uint32_t)clip.sampleHolder.startPos, end = (uint32_t)clip.sampleHolder.endPos;
		auto const length = (uint32_t)static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples;
		int32_t const attack = clip.attack;
		std::string const path = clip.sampleHolder.filePath.get();
		CHECK_EQUAL(margins, end < length); // or this shows nothing
		// Its file read afresh, as after a restart
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		CHECK(audioFileManager.tryToDeleteAudioFileFromMemoryIfItExists(path.c_str()));
		loadSong("SONGS/AMIDTAKE.XML");
		loop.run(0.2);
		auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
		CHECK_FALSE(again.isEmpty());
		CHECK_EQUAL(start, (uint32_t)again.sampleHolder.startPos);
		CHECK_EQUAL(end, (uint32_t)again.sampleHolder.endPos);
		CHECK_EQUAL(attack, again.attack);
	}
}

namespace {
/// A serializer that keeps the attributes written, and does something as one of them is, as the audio routine can, which the
/// firmware's writer runs every 256 bytes.
class Attributes final : public Serializer {
public:
	std::map<std::string, std::string> written;
	std::string at;
	std::function<void()> then;

	void writeAttribute(char const* name, int32_t number, bool /*onNewLine*/) override { keep(name, std::to_string(number)); }
	void writeAttribute(char const* name, char const* value, bool /*onNewLine*/) override {
		happen(name);
		written[name] = value; // read only now, as by a writer that got no further yet
	}
	void writeAttributeHex(char const*, int32_t, int32_t, bool) override {}
	void writeAttributeHexBytes(char const*, uint8_t*, int32_t, bool) override {}
	void writeTagNameAndSeperator(char const*) override {}
	void writeTag(char const*, int32_t, bool) override {}
	void writeTag(char const*, char const*, bool, bool) override {}
	void writeOpeningTag(char const*, bool, bool) override {}
	void writeOpeningTagBeginning(char const*, bool, bool) override {}
	void writeOpeningTagEnd(bool) override {}
	void closeTag(bool) override {}
	void writeClosingTag(char const*, bool, bool) override {}
	void writeArrayStart(char const*, bool, bool) override {}
	void writeArrayEnding(char const*, bool, bool) override {}
	void printIndents() override {}
	void insertCommaIfNeeded() override {}
	void write(char const*) override {}
	Error closeFileAfterWriting(char const*, char const*, char const*) override { return Error::NONE; }
	void reset() override {}

private:
	void happen(std::string const& name) {
		if (name == at && then) {
			std::exchange(then, nullptr)();
		}
	}
	void keep(std::string const& name, std::string const& value) {
		happen(name);
		written[name] = value;
	}
};
} // namespace

// The take ends as its clip is being written: the audio routine runs meanwhile, and the bar comes. The clip is written as it
// was when that began. It read the recorder that was gone.
TEST(AudioClipRecording, ATakeThatEndsAsItsClipIsWrittenIsStillNamed) {
	if (noRealCard()) {
		return;
	}
	for (char const* const at : {"pitchSpeedIndependent", "startSamplePos", "filePath", "clipName"}) {
		MainLoop loop;
		AudioClip& clip = amidATake(loop, 1, "left"); // with margins
		CHECK(clip.recorder->recordingExtraMargins);
		std::string const path = clip.recorder->sample->filePath.get();
		CHECK_FALSE(path.empty());
		Attributes writer;
		writer.at = at;
		writer.then = [&clip] {
			char memory[MODEL_STACK_MAX_SIZE];
			clip.finishLinearRecording(setupModelStackWithTimelineCounter(memory, currentSong, &clip), nullptr, 0);
			CHECK(clip.recorder == nullptr);
		};
		clip.writeDataToFile(writer, currentSong);
		STRCMP_EQUAL_TEXT("", writer.written["clipName"].c_str(), at);
		STRCMP_EQUAL_TEXT(path.c_str(), writer.written["filePath"].c_str(), at);
		STRCMP_EQUAL_TEXT("0", writer.written["startSamplePos"].c_str(), at);
		STRCMP_EQUAL_TEXT("0", writer.written["endSamplePos"].c_str(), at);
		STRCMP_EQUAL_TEXT("1", writer.written["deluqAmidTake"].c_str(), at);
		CHECK_EQUAL_TEXT((int32_t)kAudioClipDefaultAttackIfPreMargin, std::stoi(writer.written["attack"]), at);
		stopRecording(loop);
		POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	}
}

// Nothing more of a take is written once the card has failed it. A song saved after that says it lacks the take, also if it
// was saved with it before.
TEST(AudioClipRecording, ASongWhoseTakeTheCardFailedSaysSo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	AudioClip& clip = amidATake(loop);
	auto const told = [] {
		return std::string(popup_text::slot().read().text.data()).find("error moving temp files") != std::string::npos;
	};
	saveAmidATake("AMIDTAKE");
	CHECK_FALSE(told());
	clip.recorder->hadCardError = true;
	saveAmidATake("AMIDTAKE");
	CHECK(told());
	display->cancelPopup();
	stopRecording(loop);
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.2);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
}

// Memory runs out: the take ends there, and a saved song has all of it.
TEST(AudioClipRecording, ATakeMemoryRunsOutForIsWholeUpToThere) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	AudioClip& clip = amidATake(loop);
	saveAmidATake("AMIDTAKE");
	SampleRecorder* const recorder = clip.recorder;
	{
		Blocks taken;
		for (int i = 0; i < 80 && recorder->status == RecorderStatus::CAPTURING_DATA; i++) {
			takeAllMemory(taken);
			loop.run(0.01);
		}
	}
	CHECK(recorder->status != RecorderStatus::CAPTURING_DATA); // or this shows nothing
	uint32_t const captured = recorder->numSamplesCaptured;
	CHECK(captured > 44100 / 2);
	loop.run(0.1);
	stopRecording(loop);
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.2);
	loadSong("SONGS/AMIDTAKE.XML");
	loop.run(0.2);
	auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK_FALSE(again.isEmpty());
	CHECK_EQUAL(captured, (uint32_t)static_cast<Sample*>(again.sampleHolder.audioFile)->lengthInSamples);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
}

// The saved song loaded in the moment after the take's end when the margin behind it is still recorded: its length is known.
TEST(AudioClipRecording, ATakeWhoseMarginIsStillRecordedIsLoaded) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	AudioClip& clip = amidATake(loop, 1, "left");
	saveAmidATake("AMIDTAKE");
	SampleRecorder* const recorder = clip.recorder;
	char memory[MODEL_STACK_MAX_SIZE];
	clip.finishLinearRecording(setupModelStackWithTimelineCounter(memory, currentSong, &clip), nullptr, 0);
	CHECK(recorder->status == RecorderStatus::CAPTURING_DATA_WAITING_TO_STOP);
	auto const start = (int)clip.sampleHolder.startPos;
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loadSong("SONGS/AMIDTAKE.XML");
	loop.run(0.5);
	auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK_FALSE(again.isEmpty());
	CHECK_COMPARE(start, >, 0); // or this shows nothing
	CHECK_EQUAL(start, (int)again.sampleHolder.startPos);
	CHECK_EQUAL(start + 2 * 44100, (int)again.sampleHolder.endPos); // the bar's: it ended here in the middle of it
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
}

// A song's clip whose start and end are both 0 plays all of its WAV, as on the Deluge, whatever loop that has marked. Only a clip
// saved amid its take, which says so, takes them from the file. And an attribute nobody knows, as that one is to a Deluge, is
// passed over.
TEST(AudioClipRecording, OnlyAClipSavedAmidATakeGetsItsEndsFromTheFile) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	auto wav = wavFile(2, [](double t, int) { return 0.5 * std::sin(2 * M_PI * (t < 0.5 ? 300 : 600) * t); });
	std::vector<uint8_t> loop{'s', 'm', 'p', 'l'};
	for (uint32_t const number : {60u, 0u, 0u, 22676u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 22050u, 66150u, 0u, 0u}) {
		for (int byte = 0; byte < 4; byte++) {
			loop.push_back((number >> (8 * byte)) & 0xFF);
		}
	}
	wav.insert(wav.begin() + 36, loop.begin(), loop.end()); // before "data"
	uint32_t const riff = wav.size() - 8;
	std::memcpy(wav.data() + 4, &riff, 4);
	std::string const path = std::string(kSamples) + "/MARKED.WAV";
	writeCardFile(path, wav.data(), wav.size());
	for (char const* const attribute : {"", "someoneElses=\"1\"", "deluqAmidTake=\"1\""}) {
		bool const amid = std::string(attribute).starts_with("deluq");
		loadSong(SongFile(120).audioClip(path, 0, 0, 384, attribute));
		auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(0));
		CHECK_FALSE(clip.isEmpty());
		CHECK_EQUAL_TEXT(66150, static_cast<Sample*>(clip.sampleHolder.audioFile)->fileLoopEndSamples, attribute);
		CHECK_EQUAL_TEXT(amid ? 22050 : 0, (int)clip.sampleHolder.startPos, attribute);
		CHECK_EQUAL_TEXT(amid ? 66150 : 88200, (int)clip.sampleHolder.endPos, attribute);
		Playing playing;
		soundsAs(amid ? 600 : 300, playing.render(0.45).heard, 0.1, 0.4, __FILE__, __LINE__);
	}
}

namespace {
int roomOnTheCard() {
	DWORD clusters = 0;
	FATFS* card = nullptr;
	CHECK_EQUAL(FR_OK, f_getfree("", &clusters, &card));
	return static_cast<int>(clusters);
}
/// This many samples of something captured, at once.
void capture(SampleRecorder& recorder, int samples) {
	recorder.numSamplesToRunBeforeBeginningCapturing = 0;
	std::vector<StereoSample> some(samples, StereoSample{1 << 28, -(1 << 27)});
	if (samples > 0) {
		recorder.feedAudio(some);
	}
	CHECK_EQUAL(samples, static_cast<int>(recorder.numSamplesCaptured));
}
constexpr std::array kAboutTheLatency{1, 379, 380, 381, 382, 500};
} // namespace

// Ending a tempoless recording with another take can put the corrected end back in the first cluster. The recorder
// kept a reason on the second cluster after writing it, then tried to destroy it anyway (engine patch 0077).
TEST(AudioClipRecording, ATempolessTakeCanBeTrimmedBackToOneCluster) {
	if (noRealCard()) {
		return;
	}
	using namespace deluge::hid::button;
	MainLoop loop;
	loadSong(SongFile(120).audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                                "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	changeRootUI(&sessionView);
	currentSong->thresholdRecordingMode = ThresholdRecordingMode::OFF;
	loop.run(0.1);
	auto const tap = [](deluge::hid::Button button) {
		Buttons::buttonAction(button, true, false);
		Buttons::buttonAction(button, false, false);
	};
	tap(RECORD);
	tap(PLAY);
	CHECK(playbackHandler.playbackState);
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(0));
	CHECK(clip.recorder != nullptr);
	Sample& sample = *clip.recorder->sample;
	int const frameBytes = sample.numChannels * sample.byteDepth;
	int const framesInFirst = (Cluster::size - sample.audioDataStartPosBytes) / frameBytes;
	int const captured = framesInFirst + kInternalButtonPressLatency / 2;
	int const kept = captured - kInternalButtonPressLatency;
	// Feed the exact number of frames so the button-latency correction crosses the boundary on any test card.
	capture(*clip.recorder, captured);
	LONGS_EQUAL(2, sample.clusters.getNumElements());
	int const takeRow = -1 - currentSong->songViewYScroll;
	Buttons::buttonAction(RECORD, true, false);
	sessionView.padAction(3, takeRow, 127);
	sessionView.padAction(3, takeRow, 0);
	Buttons::buttonAction(RECORD, false, false);
	CHECK(playbackHandler.isEitherClockActive());
	POINTERS_EQUAL(&sample, clip.sampleHolder.audioFile);
	LONGS_EQUAL(kept, sample.lengthInSamples);
	loop.run(0.25);
	LONGS_EQUAL(1, sample.clusters.getNumElements());
	std::string const path =
	    sample.tempFilePathForRecording.isEmpty() ? sample.filePath.get() : sample.tempFilePathForRecording.get();
	std::string const wav = readCardFile(path);
	CHECK(wav.starts_with("RIFF"));
	LONGS_EQUAL(sample.audioDataStartPosBytes + kept * frameBytes, wav.size());
	playbackHandler.endPlayback();
	loop.run(0.1);
	f_unlink(path.c_str()); // a take as short as this is none that another test looks for in its song's folder
}

// The button that ends a recording is taken to have been pressed a little before it is heard of, and that much is taken
// off. Ended sooner than that after its start, a recording had less than nothing left, and its file was made as long as
// the card had room for: no song could be saved after (engine patch 0035).
TEST(AudioClipRecording, AResampleEndedAtOnceDoesNotFillTheCard) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	MainLoop loop;
	loop.run(0.1);
	auto const resample = [&loop](int samples) {
		std::string const what = std::to_string(samples) + " samples";
		int const before = roomOnTheCard();
		CHECK_TEXT(audioRecorder.beginOutputRecording(), what.c_str());
		SampleRecorder& recorder = *audioRecorder.recorder;
		capture(recorder, samples);
		audioRecorder.endRecordingSoon(kInternalButtonPressLatency);
		int const length = samples > 0 ? static_cast<int>(recorder.sample->lengthInSamples) : 0;
		loop.run(1);
		CHECK_TEXT(audioRecorder.recordingSource == AudioInputChannel::NONE, what.c_str()); // it has ended
		CHECK_TEXT(before - roomOnTheCard() <= 8, what.c_str());
		return length;
	};
	resample(0); // given up
	for (int const samples : kAboutTheLatency) {
		LONGS_EQUAL(std::max(samples - kInternalButtonPressLatency, 1), resample(samples));
	}
}

// A clip recorded from an input with no tempo yet, ended by a button too: of what is taken off, an input's own delay is
// captured after the end, and with margins some more, so its length could be right and its loop's end below zero.
TEST(AudioClipRecording, OneFromAnInputEndedAtOnceEndsWhereItsLoopDoesOrLater) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	MainLoop loop;
	loop.run(0.1);
	for (bool const margins : {false, true}) {
		for (int const samples : {1, 85, 86, 87, 379, 380, 381}) {
			std::string const what = std::to_string(samples) + (margins ? " samples, with margins" : " samples");
			int const before = roomOnTheCard();
			SampleRecorder* const recorder =
			    AudioEngine::getNewRecorder(2, AudioRecordingFolder::CLIPS, AudioInputChannel::STEREO, false, margins,
			                                kInternalButtonPressLatency, false, nullptr, {.neverUseThreshold = true});
			CHECK_TEXT(recorder != nullptr, what.c_str());
			recorder->autoDeleteWhenDone = true;
			recorder->pointerHeldElsewhere = false;
			capture(*recorder, samples);
			recorder->endSyncedRecording(kInternalButtonPressLatency);
			auto const length = static_cast<int64_t>(recorder->sample->lengthInSamples);
			auto const loopEnd = static_cast<int64_t>(recorder->sample->fileLoopEndSamples);
			int const left = std::max(samples + kAudioRecordLagCompensation - kInternalButtonPressLatency, 1);
			LONGS_EQUAL_TEXT(left, loopEnd, what.c_str());
			LONGS_EQUAL_TEXT(left + (margins ? kAudioClipMarginSizePostEnd : 0), length, what.c_str());
			loop.run(1);
			CHECK_TEXT(AudioEngine::firstRecorder == nullptr, what.c_str());
			CHECK_TEXT(before - roomOnTheCard() <= 8, what.c_str());
		}
	}
}

// A recording given up is deleted by its recorder a little later. A song saved before that moved its file all the same,
// still open: an empty file stayed among the clips' recordings, and what had been recorded was taken by no file (engine
// patch 0027).
TEST(AudioClipRecording, OneGivenUpAsItsSongIsSavedLeavesNothing) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song(120);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	    .audioClip("", 0, 0, 384 * 4, "isArmedForRecording=\"1\"",
	               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
	loadSong(song);
	int before = 0;
	for (int i = 0; i < 2; i++) { // the first makes the folders and the song's file, which stay
		before = roomOnTheCard();
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		loop.run(2);
		Clip* const clip = currentSong->sessionClips.getClipAtIndex(1);
		CHECK(clip->getCurrentlyRecordingLinearly());
		CHECK(roomOnTheCard() < before);
		clip->abortRecording();
		CHECK(AudioEngine::firstRecorder != nullptr); // its file is still there
		currentUIMode = UI_MODE_NONE;
		CHECK(openUI(&saveSongUI));
		saveSongUI.enteredText.set("GIVENUP");
		CHECK(saveSongUI.performSave(true));
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		loop.run(0.5);
		CHECK(AudioEngine::firstRecorder == nullptr);
		loadSong(song);
		loop.run(0.2);
	}
	CHECK_EQUAL(before, roomOnTheCard());
}

namespace {
/// A synth's clip that plays, and an empty audio clip, armed to record the mix, that is off. Both a bar of 2 s long.
SongFile aClipToRecordInto() {
	SongFile song(120);
	song.synth("type=\"sine\"", "", SongFile::row(60, {{0, 384}}))
	    .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"", false);
	return song;
}
int recordings() {
	int count = 0;
	for (SampleRecorder* one = AudioEngine::firstRecorder; one != nullptr; one = one->next) {
		count++;
	}
	return count;
}
} // namespace

// Record is on, and at the next bar a track is to be soloed and an armed audio clip launched. The clip recorded, though the
// solo kept it from playing, and as nothing ends a clip that isn't playing it went on. With the solo over it was launched
// for good and recorded again, and the first recording, no clip's by now, went on until the card was full (engine patch 0073).
TEST(AudioClipRecording, OneLaunchedAsATrackIsSoloedWaitsForTheSolosEnd) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aClipToRecordInto());
	Clip* const synth = currentSong->sessionClips.getClipAtIndex(0);
	Clip* const audio = currentSong->sessionClips.getClipAtIndex(1);
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	session.soloClipAction(synth, false, 0);
	session.toggleClipStatus(audio, nullptr, false, 0);
	loop.run(2); // over the bar's end
	CHECK(synth->soloingInSessionMode);
	CHECK_FALSE(currentSong->isClipActive(audio));
	CHECK_FALSE(audio->getCurrentlyRecordingLinearly());
	CHECK_EQUAL(0, recordings());

	session.soloClipAction(synth, false, 0);
	loop.run(2);
	CHECK(currentSong->isClipActive(audio));
	CHECK(audio->getCurrentlyRecordingLinearly());
	CHECK_EQUAL(1, recordings());

	session.toggleClipStatus(audio, nullptr, false, 0); // its pad: it ends with the bar
	loop.run(2.5);
	CHECK_FALSE(static_cast<AudioClip*>(audio)->isEmpty());
	CHECK_EQUAL(0, recordings());
	playbackHandler.endPlayback();
	loop.run(0.1);
}

// The same with a take: none is made while a track is soloed, but one made while a solo waited for the bar began with it.
TEST(AudioClipRecording, NoTakeIsMadeWhileASoloWaitsForTheBar) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aClipToRecordInto());
	Clip* const synth = currentSong->sessionClips.getClipAtIndex(0);
	Clip* const audio = currentSong->sessionClips.getClipAtIndex(1);
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	session.soloClipAction(synth, false, 0);
	if (Clip* const take = currentSong->createPendingNextOverdubBelowClip(audio, 1, OverDubType::Normal)) {
		session.scheduleOverdubToStartRecording(take, audio);
	}
	loop.run(2);
	CHECK(synth->soloingInSessionMode);
	CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
	CHECK_EQUAL(0, recordings());
	playbackHandler.endPlayback();
	loop.run(0.1);
}

namespace {
/// An empty audio clip, armed to record the mix, is the only one on: Record and Play record it with no clock yet, its length
/// to be the tempo. Then its pad is held and Save pressed, which deletes it.
void recordWithNoClockAndDelete(MainLoop& loop, bool another) {
	using namespace deluge::hid::button;
	char const* const armed = "isArmedForRecording=\"1\"";
	char const* const fromTheMix = "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"";
	SongFile song(120);
	song.audioClip("", 0, 0, 384, armed, fromTheMix).audioClip("", 0, 0, 384, armed, fromTheMix, another);
	loadSong(song);
	changeRootUI(&sessionView);
	loop.run(0.1);
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	CHECK(playbackHandler.playbackState && !playbackHandler.isEitherClockActive());
	CHECK(currentSong->sessionClips.getClipAtIndex(0)->getCurrentlyRecordingLinearly());
	int const row = -currentSong->songViewYScroll;
	sessionView.padAction(3, row, 127);
	Buttons::buttonAction(SAVE, true, false);
	Buttons::buttonAction(SAVE, false, false);
	sessionView.padAction(3, row, 0);
	LONGS_EQUAL(1, currentSong->sessionClips.getNumElements());
	loop.run(0.5);
}
} // namespace

// The clip was deleted with its recording going on: freeze i001 (engine patch 0079). With nothing left that records there is
// nothing to wait for, so playing ends, as it does when Back is pressed then.
TEST(AudioClipRecording, OneWithNoClockYetIsGivenUpWithItsClip) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	recordWithNoClockAndDelete(loop, false);
	CHECK(AudioEngine::firstRecorder == nullptr);
	CHECK_FALSE(playbackHandler.playbackState);
}

// Another that records meanwhile goes on.
TEST(AudioClipRecording, OneGivenUpWithNoClockYetLeavesTheOther) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	recordWithNoClockAndDelete(loop, true);
	auto* const other = static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0));
	CHECK(other->getCurrentlyRecordingLinearly());
	POINTERS_EQUAL(other->recorder, AudioEngine::firstRecorder);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder->next);
	playbackHandler.playButtonPressed(0); // ends it, and playing
	loop.run(0.5);
	CHECK_FALSE(other->isEmpty());
	CHECK(AudioEngine::firstRecorder == nullptr);
}

namespace {
/// Records as many whole clusters more, at once, as the audio routine does a little at a time while the card is waited for.
void captureClusters(SampleRecorder& recorder, int clusters) {
	size_t const frames = clusters * Cluster::size / (recorder.recordingNumChannels * 3);
	std::vector<StereoSample> some(frames, StereoSample{1 << 28, -(1 << 27)});
	recorder.feedAudio(some);
}

/// Records on until the list of the recording's clusters has gone elsewhere to grow, as something is right behind it in memory.
/// There it goes round, and its entries shift as it grows. Else it may just grow on where it is, and no entry move.
void recordUntilTheListMoves(SampleRecorder& recorder, MainLoop& loop) {
	auto& clusters = recorder.sample->clusters;
	Blocks behind;
	{
		Blocks all;
		for (uint32_t const size : {1024, 256, 64}) {
			while (void* const block = GeneralMemoryAllocator::get().allocMaxSpeed(size)) {
				all.push_back(block);
			}
		}
		auto const list = reinterpret_cast<uintptr_t>(clusters.getElement(0));
		std::erase_if(all, [&](void* block) {
			auto const at = reinterpret_cast<uintptr_t>(block);
			bool const isBehind = at > list && at - list < 4096;
			if (isBehind) {
				behind.push_back(block);
			}
			return isBehind;
		});
	}
	// Twice running: where it went it may first have room to grow on, too
	int moves = 0;
	for (int i = 0; i < 200 && moves < 2; i++) {
		SampleCluster const* const before = clusters.getElement(0);
		captureClusters(recorder, 1);
		loop.run(0.02);
		moves = clusters.getElement(0) != before ? moves + 1 : 0;
	}
	CHECK_EQUAL(2, moves);
}
} // namespace

// Every few seconds a recording's header is brought up to date, for which its first cluster is read back if its memory was
// needed meanwhile. On a slow card the recording gets another cluster before that is done, and its list of them may move for
// it. The cluster was then taken from the list's old place, where another one's entry was by now, the one being recorded: its
// reason was given back, freeze E364, and the first one's never was (engine patch 0093).
TEST(AudioClipRecording, AResampleGoesOnWhileItsStartIsReadBack) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	MainLoop loop;
	loop.run(0.1);
	SampleRecorder::millisecondsBetweenSaves = 0;
	CHECK(audioRecorder.beginOutputRecording());
	SampleRecorder& recorder = *audioRecorder.recorder;
	recorder.numSamplesToRunBeforeBeginningCapturing = 0;
	auto& clusters = recorder.sample->clusters;
	recordUntilTheListMoves(recorder, loop);
	loop.run(0.1);
	int moves = 0;
	for (int i = 0; i < 40; i++) {
		{
			Blocks all;
			takeAllMemory(all); // the first cluster's among it: it is written, and nobody holds it
		}
		POINTERS_EQUAL(nullptr, clusters.getElement(0)->cluster);
		host_card::setBeforeOwnTransfer([&] {
			Cluster const* const first = clusters.getElement(0)->cluster;
			if (first != nullptr && !first->loaded) { // it is being read back
				SampleCluster const* const before = clusters.getElement(0);
				captureClusters(recorder, 1 + i % 4);
				moves += clusters.getElement(0) != before ? 1 : 0;
			}
		});
		captureClusters(recorder, 1);
		loop.run(0.05);
		host_card::setBeforeOwnTransfer(nullptr);
		CHECK(clusters.getElement(0)->cluster != nullptr);
		LONGS_EQUAL(0, clusters.getElement(0)->cluster->numReasonsToBeLoaded);
	}
	CHECK(moves > 0);
	std::string const path = recorder.filePathCreated.get();
	audioRecorder.endRecordingSoon();
	size_t const length = recorder.sample->audioDataStartPosBytes + recorder.sample->audioDataLengthBytes;
	loop.run(2);
	CHECK(audioRecorder.recordingSource == AudioInputChannel::NONE);
	std::string const wav = readCardFile(path);
	LONGS_EQUAL(length, wav.size());
	// Its header says so too: what was written there each time was its own
	CHECK(wav.starts_with("RIFF"));
	STRCMP_EQUAL("data", wav.substr(36, 4).c_str());
	uint32_t said = 0;
	std::memcpy(&said, &wav[40], sizeof said);
	LONGS_EQUAL(length - 44, said);
	f_unlink(path.c_str());
}

// A clip that records is drawn as it goes on, and what its picture needs is read back too. If the entry in the list's old
// place had no cluster, there was nothing to draw and nothing to give back: the one read back was held for good, and the
// recording given up, or its song gone, found it so, freeze E078 (engine patch 0093).
TEST(AudioClipRecording, AClipIsDrawnAsItRecordsAndThenGivenUp) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile(120)
	             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}}))
	             .audioClip("", 0, 0, 384 * 64, "isArmedForRecording=\"1\"",
	                        "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
	MainLoop loop;
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.1);
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK(clip.getCurrentlyRecordingLinearly());
	SampleRecorder& recorder = *clip.recorder;
	Sample& sample = *recorder.sample;
	auto& clusters = sample.clusters;
	for (int i = 0; i < 80; i++) { // five to a column of the picture, which reads one of them
		captureClusters(recorder, 1);
		loop.run(0.02);
	}
	recordUntilTheListMoves(recorder, loop); // last: where it goes then, it moves for some while only
	{
		Blocks all;
		takeAllMemory(all); // all but the first two and the one being recorded
	}
	int moves = 0;
	host_card::setBeforeOwnTransfer([&] {
		SampleCluster const* const before = clusters.getElement(0);
		captureClusters(recorder, 1);
		moves += clusters.getElement(0) != before ? 1 : 0;
	});
	auto picture = std::make_unique<deluge::gui::WaveformRenderData>();
	picture->xScroll = -1;
	waveformRenderer.findPeaksPerCol(&sample, 0, recorder.numSamplesCaptured / kDisplayWidth, picture.get(), &recorder);
	host_card::setBeforeOwnTransfer(nullptr);
	CHECK(moves > 0);
	loop.run(1); // what was captured meanwhile is written
	clip.abortRecording();
	loop.run(0.5);
	CHECK(AudioEngine::firstRecorder == nullptr);
	playbackHandler.endPlayback();
	loop.run(0.1);
}

// With no clock yet, a take's length sets the tempo and the clip's own length, which goes into the action that Back undoes.
// There is no such action while the Save Song screen is open: stopped then, the engine crashed (engine patch 0106).
TEST(AudioClipRecording, OneWithNoClockYetIsStoppedWithTheSaveScreenOpen) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(SongFile(120).audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                                 "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
	changeRootUI(&sessionView);
	currentUIMode = UI_MODE_NONE;
	loop.run(0.1);
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.7);
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(0));
	CHECK(clip.getCurrentlyRecordingLinearly());
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK(openUI(&saveSongUI));
	playbackHandler.playButtonPressed(0);
	CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
	CHECK_FALSE(clip.isEmpty());
	LONGS_EQUAL(96, clip.loopLength); // 0.7 s: a beat, at 86 BPM
	CHECK_FALSE(playbackHandler.playbackState);
	getCurrentUI()->close();
	loop.run(0.5);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
}

// The card fills up during a take. The clip has all of it only in memory: once that was needed for something else, its rest
// was read from the card's first sectors, which its clusters without a place there named, and played as sound. It is silent
// from there on, and what was written plays in time (engine patch 0107).
TEST(AudioClipRecording, WhatAFullCardDidNotTakeIsSilent) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SampleRecorder::millisecondsBetweenSaves = 100;
	AudioClip& clip = amidATake(loop, 0.3);
	std::optional<NearlyFull> full(4);
	session.toggleClipStatus(&clip, nullptr, false, 0); // Its pad: the recording ends with the bar
	loop.run(2);
	stopRecording(loop);
	CHECK_FALSE(clip.isEmpty());
	auto& sample = static_cast<Sample&>(*clip.sampleHolder.audioFile);
	int written = 0;
	while (written < sample.clusters.getNumElements() && sample.clusters.getElement(written)->sdAddress != 0) {
		written++;
	}
	CHECK(written < sample.clusters.getNumElements()); // or this shows nothing
	double const seconds = (double)written * Cluster::size / (44100 * 2 * 3);
	CHECK(seconds > 0.6 && seconds < 1.5);
	{
		Blocks all;
		takeAllMemory(all);
	}
	POINTERS_EQUAL(nullptr, sample.clusters.getElement(written)->cluster);
	Heard const heard = playedAlone(loop);
	SOUNDS_AS(441, heard, 0.1, seconds - 0.1);
	IS_SILENT(heard, seconds + 0.05, 1.95);
	SOUNDS_AS(441, heard, 2.1, 2.4);

	// Saved once there is room, and loaded with the take read from its file, which is as short as that: still in time
	full.reset();
	saveAmidATake("FULLTAKE");
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.2);
	LONGS_EQUAL(0, sample.numReasonsToBeLoaded);
	audioFileManager.deleteUnusedAudioFileFromMemoryIndexUnknown(sample); // as after a restart
	loadSong("SONGS/FULLTAKE.XML");
	loop.run(0.2);
	auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK_FALSE(again.isEmpty());
	double const inItsFile = (double)static_cast<Sample*>(again.sampleHolder.audioFile)->lengthInSamples / 44100;
	DOUBLES_EQUAL(seconds, inItsFile, 0.15); // as of its last save
	Heard const later = playedAlone(loop);
	SOUNDS_AS(441, later, 0.1, inItsFile - 0.1);
	IS_SILENT(later, inItsFile + 0.05, 1.95);
}

// Made mono, a resample had fewer clusters, and the last were destroyed also if the sample browser's preview or a kit had it by
// then: freeze E036. Its sound changed under whoever held it too. Such a one stays as it was made (engine patch 0108).
TEST(AudioClipRecording, AResampleThatIsHeldAsItIsFinishedStaysAsItWasMade) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile(120).synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                             "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}})));
	MainLoop loop;
	playbackHandler.playButtonPressed(0);
	loop.run(0.2);
	for (bool const held : {true, false}) {
		CHECK(audioRecorder.beginOutputRecording());
		SampleRecorder& recorder = *audioRecorder.recorder;
		loop.run(0.2);
		audioRecorder.endRecordingSoon(kInternalButtonPressLatency);
		CHECK(recorder.status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING);
		Sample& sample = *recorder.sample;
		LONGS_EQUAL(2, sample.clusters.getNumElements()); // which would be one once it is mono
		SampleHolder holder; // as the preview and a kit's drum have one
		if (held) {
			holder.filePath.set(&sample.filePath);
			CHECK(holder.loadFile(false, true, true) == Error::NONE);
			POINTERS_EQUAL(&sample, holder.audioFile);
			CHECK(holder.clustersForStart[1] != nullptr);
		}
		loop.run(1);
		CHECK(audioRecorder.recordingSource == AudioInputChannel::NONE); // it has ended
		int const channels = held ? 2 : 1;
		LONGS_EQUAL(channels, sample.numChannels);
		LONGS_EQUAL(channels, sample.clusters.getNumElements());
		POINTERS_EQUAL(held ? sample.clusters.getElement(1)->cluster : nullptr, holder.clustersForStart[1]);
		std::string const wav = readCardFile(sample.filePath.get());
		LONGS_EQUAL(channels, wav.at(22));
		LONGS_EQUAL(44 + sample.lengthInSamples * 3 * channels, wav.size());
	}
	playbackHandler.endPlayback();
	loop.run(0.1);
}
