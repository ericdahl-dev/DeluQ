// Tests that are the board's: of the sound card itself, in real time, so they do nothing where no sound card is named
// (HEADLESS_AUDIO; some need the card's image too, HEADLESS_CARD). Such a test says so, a "skipped:" line in the
// suite's output, so that "passed" and "not run" can be told apart (Dex 29h7eb95).
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>

namespace board_only {
/// Why a test of the sound card doesn't run with these settings (the environment's, null if unset); empty if it runs.
inline std::string whySkipped(char const* audio, char const* cardImage, bool needsCardImage) {
	if (audio == nullptr) {
		return "no sound card is named (HEADLESS_AUDIO): this test is the board's";
	}
	if (needsCardImage && cardImage == nullptr) {
		return "no card image is named (HEADLESS_CARD): this test is the board's";
	}
	return "";
}
/// Whether the test does nothing here: then it has printed why, with its name.
inline bool skipped(char const* test, bool needsCardImage = false) {
	std::string const why = whySkipped(std::getenv("HEADLESS_AUDIO"), std::getenv("HEADLESS_CARD"), needsCardImage);
	if (why.empty()) {
		return false;
	}
	std::printf("\nskipped: %s: %s\n", test, why.c_str());
	return true;
}
} // namespace board_only
