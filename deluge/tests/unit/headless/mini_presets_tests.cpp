// The card's MINI presets (SYNTHS/MINI): each of the eight loads from the card as the preset browser loads it, is played
// by the hosted MINI with the sound the engine itself has under that name, and plays through the Sound without a Deluge
// Voice. Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "mini/mini_hosted.h"
#include "preset_from_the_card.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace {
constexpr char const* kPresetsMini = "SYNTHS/MINI";

std::vector<std::string> filesIn(char const* folder) {
	std::vector<std::string> names;
	DIR dir;
	FILINFO info;
	CHECK_EQUAL(FR_OK, f_opendir(&dir, folder));
	while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
		names.emplace_back(info.fname);
	}
	f_closedir(&dir);
	std::sort(names.begin(), names.end());
	return names;
}

std::string textOf(std::string const& path) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	CHECK_EQUAL(text.size(), read);
	f_close(&file);
	return text;
}

/// The record the engine itself saves for its preset of this number, as a file holds it.
std::string enginesRecord(int32_t index) {
	hosted::Mini engine;
	CHECK(engine.loadPreset(index));
	uint8_t record[hosted::Mini::kRecordBytes];
	CHECK_EQUAL(sizeof record, engine.save(record));
	char text[2 * sizeof record + 1];
	CHECK(hosted::recordToHex(record, text) != 0);
	return text;
}
} // namespace

TEST_GROUP(MiniPresets){};

TEST(MiniPresets, TheEightSoundsAreOnTheCardAndEachLoadsAsTheEnginesOwnAndPlays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	std::vector<std::string> const files = filesIn(kPresetsMini);
	LONGS_EQUAL(hosted::Mini::kPresets, files.size());
	std::set<std::string> records;
	for (int32_t index = 0; index < hosted::Mini::kPresets; index++) {
		std::string const& file = files[index];
		// "Ann NAME.XML", in the engine's order
		char number[4];
		snprintf(number, sizeof number, "A%02d", static_cast<int>(index + 1));
		STRCMP_EQUAL_TEXT((std::string(number) + " " + hosted::Mini::kPreset[index].name + ".XML").c_str(),
		                  file.c_str(), file.c_str());
		PresetFromTheCard preset("MINI" + file.substr(1, 2), textOf(std::string(kPresetsMini) + "/" + file));
		CHECK_TEXT(preset.synth->synthMode == SynthMode::FM, file.c_str());
		CHECK_TEXT(preset.synth->hosted_.kind() == hosted::Kind::MINI, file.c_str());
		CHECK_TEXT(static_cast<bool>(preset.synth->hosted_), file.c_str());

		char record[hosted::Slot::kMaxRecordText];
		CHECK(preset.synth->hosted_.recordText(record) != 0);
		STRCMP_EQUAL_TEXT(enginesRecord(index).c_str(), record, file.c_str());
		records.insert(record);

		double loudest = 0;
		for (double sample : preset.play(45, 8192)) {
			loudest = std::max(loudest, std::abs(sample));
		}
		CHECK_TEXT(loudest > 0, file.c_str());
		LONGS_EQUAL(0, preset.synth->numActiveVoices()); // played by the engine, not by a Deluge Voice
	}
	LONGS_EQUAL(hosted::Mini::kPresets, records.size()); // eight different sounds
}
