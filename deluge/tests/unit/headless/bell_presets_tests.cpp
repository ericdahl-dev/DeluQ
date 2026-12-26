// The card's bell presets (SYNTHS/BELLS): each of the eight loads from the card as the preset browser loads it, with a DX7
// patch of its own, and a note of it plays. Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "dsp/dx/dx7note.h"
#include "preset_from_the_card.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>

TEST_GROUP(BellPresets){};

TEST(BellPresets, TheEightSoundsLoadEachWithItsOwnPatchAndPlay) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	std::set<std::string> patches;
	for (char const* name : {"B01 GLASS BELL", "B02 TUBE BELL", "B03 MUSIC BOX", "B04 KALIMBA", "B05 MARIMBA", "B06 BRONZE BOWL",
	                         "B07 TINE PIANO", "B08 METAL HIT"}) {
		std::string const path = std::string("SYNTHS/BELLS/") + name + ".XML";
		FIL file;
		CHECK_EQUAL_TEXT(FR_OK, f_open(&file, path.c_str(), FA_READ), name);
		std::string text(f_size(&file), '\0');
		UINT read = 0;
		CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
		f_close(&file);
		PresetFromTheCard preset(std::string("BELL") + name[2], text);
		CHECK_TEXT(preset.synth->sources[0].oscType == OscType::DX7, name);
		DxPatch const* const patch = preset.synth->sources[0].dxPatch;
		CHECK_TEXT(patch != nullptr, name);
		patches.emplace(reinterpret_cast<char const*>(patch->params), 145); // without the patch's name
		double loudest = 0;
		for (double sample : preset.play(60, 8192)) {
			loudest = std::max(loudest, std::abs(sample));
		}
		CHECK_TEXT(loudest > 0, name);
	}
	LONGS_EQUAL(8, patches.size());
}
