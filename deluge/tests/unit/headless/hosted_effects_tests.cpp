// The effects of a Sound that a hosted engine plays (engine patch 0019). Sound::render() decides which effects run before
// anything has sounded (EffectsPlan), and asks whether sound is coming in: of a hosted engine too, which has no Voice.
// Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "preset_from_the_card.h"
#include <string>

namespace {
constexpr int kSecond = 345; // blocks of 128 frames

/// The card's Soundtrack preset with one thing about it changed.
std::string soundtrackWith(std::string const& from, std::string const& to) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, "SYNTHS/FM1-8P/T17 SOUNDTRACK.XML", FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	f_close(&file);
	size_t const at = text.find(from);
	CHECK(at != std::string::npos);
	return text.replace(at, from.size(), to);
}
} // namespace

TEST_GROUP(HostedEffects){};

// The delay only starts for sound that comes in. The engine is cut, so that all that is heard after it is the repeats
TEST(HostedEffects, TheDelayRepeatsAHostedSound) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	for (bool delayed : {false, true}) {
		PresetFromTheCard preset("HOSTFX", soundtrackWith("delayFeedback=\"0x80000000\"",
		                                                  delayed ? "delayFeedback=\"0x10000000\""
		                                                          : "delayFeedback=\"0x80000000\""));
		preset.note(true, 60);
		CHECK_TRUE(preset.loudestOf(kSecond) > 0);
		preset.synth->killAllVoices();
		CHECK_FALSE(preset.synth->isSounding());
		preset.loudestOf(1); // the block the cut falls in
		CHECK_EQUAL(delayed, preset.loudestOf(kSecond / 2) > 0);
	}
}

// The modulation effects stop when their tail is over, 0.9 s after the last sound came in: never under a held note
TEST(HostedEffects, AModulationEffectGoesOnUnderAHeldHostedNote) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	PresetFromTheCard preset("HOSTFX", soundtrackWith("modFXType=\"none\"", "modFXType=\"phaser\""));
	preset.note(true, 60);
	preset.loudestOf(2 * kSecond);
	CHECK_TRUE(preset.synth->isSounding());
	LONGS_EQUAL(0, preset.synth->modfx.samplesWithoutInput);
	// and the tail is counted from when the engine has fallen silent
	preset.synth->killAllVoices();
	preset.loudestOf(10);
	CHECK_TRUE(preset.synth->modfx.samplesWithoutInput > 0);
}
