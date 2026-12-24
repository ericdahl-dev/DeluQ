// The card's 303 presets (SYNTHS/303): each of the five loads from the card as the preset browser loads it, is played by
// the hosted 303 with the sound the engine itself has under that name, and plays through the Sound without a Deluge
// Voice. Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "bass303/open303_hosted.h"
#include "preset_from_the_card.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace {
constexpr char const* kPresets303 = "SYNTHS/303";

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
	hosted::Open303 engine;
	CHECK(engine.loadPreset(index));
	uint8_t record[hosted::Open303::kRecordBytes];
	CHECK_EQUAL(sizeof record, engine.save(record));
	char text[2 * sizeof record + 1];
	CHECK(hosted::recordToHex(record, text) != 0);
	return text;
}
} // namespace

TEST_GROUP(Open303Presets){};

TEST(Open303Presets, TheFiveSoundsAreOnTheCardAndEachLoadsAsTheEnginesOwnAndPlays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	std::vector<std::string> const files = filesIn(kPresets303);
	LONGS_EQUAL(hosted::Open303::kPresets, files.size());
	std::set<std::string> records;
	for (int32_t index = 0; index < hosted::Open303::kPresets; index++) {
		std::string const& file = files[index];
		// "Ann NAME.XML", in the engine's order
		char number[4];
		snprintf(number, sizeof number, "A%02d", static_cast<int>(index + 1));
		STRCMP_EQUAL_TEXT((std::string(number) + " " + hosted::Open303::kPreset[index].name + ".XML").c_str(),
		                  file.c_str(), file.c_str());
		PresetFromTheCard preset("O303" + file.substr(1, 2), textOf(std::string(kPresets303) + "/" + file));
		CHECK_TEXT(preset.synth->synthMode == SynthMode::FM, file.c_str());
		CHECK_TEXT(preset.synth->hosted_.kind() == hosted::Kind::BASS_303, file.c_str());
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
	LONGS_EQUAL(hosted::Open303::kPresets, records.size()); // five different sounds
}
