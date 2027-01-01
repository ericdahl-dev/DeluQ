// What a clip plays while it is overdubbed in place for more rounds than it is long: the recording it has, once a round, at the
// speed it plays at any other time (engine patch 0137). Needs a card like a real one's (HEADLESS_CARD, 32 KiB clusters).
#include "saved_midway.h"
#include <cmath>
#include <string>

using namespace saved_midway;

namespace {
/// A bar of 2 s: 300 Hz in its first half, 700 in its second.
std::string twoTones() {
	return putWav("TWOHALVES", 2, [](double t, int) { return 0.4 * std::sin(2 * M_PI * (t < 1 ? 300 : 700) * t); });
}
void isOnceARound(Heard const& heard, int rounds, std::string const& what) {
	for (int round = 0; round < rounds; round++) {
		std::string const which = what + ", round " + std::to_string(round + 1);
		double const at = 2.0 * round;
		DOUBLES_EQUAL_TEXT(300, heard.hz(at + 0.2, at + 0.8), 6, which.c_str());
		DOUBLES_EQUAL_TEXT(700, heard.hz(at + 1.2, at + 1.8), 14, which.c_str());
	}
}
} // namespace

TEST_GROUP(OverdubRounds) {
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

// It was stretched over all the rounds there were so far: half as fast in the second, a third in the third, and so in the overdub.
TEST(OverdubRounds, WhatTheClipHadIsPlayedOnceARound) {
	if (noRealCard()) {
		return;
	}
	for (bool const linked : {true, false}) {
		std::string const what = linked ? "speed linked to pitch" : "time-stretched";
		MainLoop loop;
		std::string text = aSong(twoTones(), 88200, kBar, "Looper/FX").text();
		if (linked) {
			text.insert(text.find("filePath=", text.find("<audioClip")), "pitchSpeedIndependent=\"0\" ");
		}
		writeCardFile("SONGS/ROUNDS.XML", text.data(), text.size());
		loadSong("SONGS/ROUNDS.XML");
		CHECK_EQUAL(!linked, audioClip().sampleControls.pitchAndSpeedAreIndependent);
		currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = false; // the clip alone, over itself
		record();
		Heard const heard = loop.hear(5);
		CHECK(audioClip().getCurrentlyRecordingLinearly());
		endWithTheLoop(audioClip());
		loop.run(2);
		stop(loop);
		CHECK_EQUAL(3 * kBar, audioClip().loopLength);
		isOnceARound(heard, 2, what + ", heard");
		isOnceARound(playedAlone(loop, 6.2), 3, what + ", the overdub");
	}
}
