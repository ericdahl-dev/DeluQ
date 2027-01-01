// A track that two audio tracks let through at once, as two empty samplers or loopers do that are set to record it: it is rendered
// once a block, whatever listens to it (engine patch 0137). Needs a card like a real one's (HEADLESS_CARD, 32 KiB clusters).
#include "saved_midway.h"
#include "shared_renders.h"
#include <array>
#include <cmath>
#include <string>

using namespace saved_midway;

namespace {
SongFile aToneThrough(int monitors, char const* mode) {
	SongFile song(120);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, kBar}}));
	for (int i = 0; i < monitors; i++) {
		song.audioClip("", 0, 0, kBar, i + 1 == monitors ? "isArmedForRecording=\"1\"" : "",
		               std::string("mode=\"") + mode + "\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
	}
	return song;
}
Heard soundOf(Sample& sample) {
	String& path = sample.tempFilePathForRecording.isEmpty() ? sample.filePath : sample.tempFilePathForRecording;
	std::string const wav = readCardFile(path.get());
	Heard heard;
	for (size_t at = soundAt(wav); at + 6 <= wav.size(); at += 6) {
		heard.left.push_back((int32_t)((uint32_t)(uint8_t)wav[at] << 8 | (uint32_t)(uint8_t)wav[at + 1] << 16
		                               | (uint32_t)(uint8_t)wav[at + 2] << 24)
		                     / 2147483648.0);
	}
	return heard;
}
} // namespace

TEST_GROUP(SharedSource) {
	void setup() override {
		if (!noRealCard()) { // which mounts it, and so starts the firmware
			changeRootUI(&sessionView);
		}
	}
	void teardown() override {
		playbackHandler.recording = RecordingMode::OFF;
		display->cancelPopup();
	}
};

// Its sound ran on as many times as fast as there were tracks that let it through, each with every so many blocks of it; and its
// recording had every so many too.
TEST(SharedSource, ItRunsAtItsOwnSpeed) {
	if (noRealCard()) {
		return;
	}
	for (char const* const mode : {"Sampler", "Looper/FX"}) {
		double alone = 0;
		for (int const monitors : {1, 2, 3}) {
			std::string const what = std::string(mode) + " " + std::to_string(monitors);
			MainLoop loop;
			loadSong(aToneThrough(monitors, mode));
			AudioClip& clip = audioClip(monitors);
			record();
			Heard const heard = loop.hear(1);
			CHECK_TEXT(clip.getCurrentlyRecordingLinearly(), what.c_str());
			endWithTheLoop(clip);
			loop.run(1.5);
			stop(loop);
			DOUBLES_EQUAL_TEXT(441, heard.hz(0.1, 0.9), 1, (what + ", heard").c_str());
			CHECK_TEXT(heard.biggestStep(0.1, 0.9) < 0.15 * heard.rms(0.1, 0.9), (what + ", smooth").c_str());
			alone = monitors == 1 ? heard.rms(0.1, 0.9) : alone;
			DOUBLES_EQUAL_TEXT(monitors * alone, heard.rms(0.1, 0.9), 0.05 * monitors * alone, (what + ", each lets it through").c_str());
			CHECK_FALSE_TEXT(clip.isEmpty(), what.c_str());
			Heard const take = soundOf(static_cast<Sample&>(*clip.sampleHolder.audioFile));
			SOUNDS_AS(441, take, 0.1, 1.9);
		}
	}
}

// A second one that is muted changes nothing.
TEST(SharedSource, AMutedOneTakesNoPart) {
	if (noRealCard()) {
		return;
	}
	double alone = 0;
	for (int const monitors : {1, 2}) {
		MainLoop loop;
		loadSong(aToneThrough(monitors, "Looper/FX"));
		if (monitors == 2) {
			audioClip(1).output->mutedInArrangementMode = true;
		}
		playbackHandler.playButtonPressed(0);
		Heard const heard = loop.hear(1);
		stop(loop);
		DOUBLES_EQUAL(441, heard.hz(0.1, 0.9), 1);
		alone = monitors == 1 ? heard.rms(0.1, 0.9) : alone;
		DOUBLES_EQUAL(alone, heard.rms(0.1, 0.9), 0.01 * alone);
	}
}

// Room for eight such tracks at once. More are rendered for each, as on a Deluge, and in the next block there is room again.
TEST(SharedSource, ThereIsRoomForEight) {
	static hosted::SharedRenders renders;
	std::array<int, 9> tracks{};
	for (int round = 0; round < 2; round++) {
		renders.nextBlock();
		for (int i = 0; i < 8; i++) {
			POINTERS_EQUAL(nullptr, renders.of(&tracks[i]));
			auto* const render = renders.begin(&tracks[i], 128);
			CHECK(render != nullptr);
			CHECK_EQUAL(0, render->sound[255]);
			CHECK_EQUAL(0, render->reverb[127]);
			render->sound[255] = render->reverb[127] = i + 1;
		}
		for (int i = 0; i < 8; i++) {
			CHECK_EQUAL(i + 1, renders.of(&tracks[i])->sound[255]);
		}
		POINTERS_EQUAL(nullptr, renders.begin(&tracks[8], 128));
	}
	renders.nextBlock();
	POINTERS_EQUAL(nullptr, renders.begin(&tracks[0], 129));
}
