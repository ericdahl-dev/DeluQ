// The card's FM1-8P presets (SYNTHS/FM1-8P, made by scripts/fm18p-presets.py from the vendored engine's records):
// each of the 32 loads from the card as the preset browser loads it, is played by the hosted engine with its own tone, and
// plays through the Sound. Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "fm18p_hosted.h"
#include "preset_from_the_card.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {
constexpr char const* kPresets = "SYNTHS/FM1-8P";

std::vector<std::string> presetFiles() {
	std::vector<std::string> names;
	DIR dir;
	FILINFO info;
	CHECK_EQUAL(FR_OK, f_opendir(&dir, kPresets));
	while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
		names.emplace_back(info.fname);
	}
	f_closedir(&dir);
	std::sort(names.begin(), names.end());
	return names;
}

std::string readFromCard(std::string const& path) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	CHECK_EQUAL(text.size(), read);
	f_close(&file);
	return text;
}

double loudest(std::vector<double> const& heard) {
	double most = 0;
	for (double sample : heard) {
		most = std::max(most, std::abs(sample));
	}
	return most;
}
} // namespace

TEST_GROUP(Fm18pPresets){};

TEST(Fm18pPresets, TheThirtyTwoFactoryTonesAreOnTheCardAndEachLoadsAsItsToneAndPlays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	std::vector<std::string> const files = presetFiles();
	LONGS_EQUAL(32, files.size());
	std::set<std::string> records;
	for (int tone = 0; tone < 32; tone++) {
		std::string const& file = files[tone];
		// "Tnn NAME.XML", in the JX-8P's order
		char number[4];
		snprintf(number, sizeof number, "T%02d", tone + 1);
		STRCMP_EQUAL_TEXT(number, file.substr(0, 3).c_str(), file.c_str());
		PresetFromTheCard preset("FM8P" + file.substr(1, 2), readFromCard(std::string(kPresets) + "/" + file));
		CHECK_TEXT(preset.synth->synthMode == SynthMode::FM, file.c_str());
		CHECK_TEXT(preset.synth->hosted_.kind() == hosted::Kind::FM1_8P, file.c_str());
		CHECK_TEXT(static_cast<bool>(preset.synth->hosted_), file.c_str());
		LONGS_EQUAL(0, preset.synth->numActiveVoices());

		// its tone is the engine's own factory tone of that number, and the file is named after it
		char record[hosted::Slot::kMaxRecordText];
		CHECK(preset.synth->hosted_.recordText(record) != 0);
		STRCMP_EQUAL_TEXT(hosted::Fm18p::factoryToneHex(tone), record, file.c_str());
		records.insert(record);
		STRCMP_EQUAL_TEXT((std::string(number) + " " + preset.synth->hosted_->name() + ".XML").c_str(), file.c_str(),
		                  file.c_str());

		CHECK_TEXT(loudest(preset.play(60, 8192)) > 0, file.c_str());
		LONGS_EQUAL(0, preset.synth->numActiveVoices()); // played by the engine, not by a Deluge Voice
	}
	LONGS_EQUAL(32, records.size()); // 32 different tones
	STRCMP_EQUAL("T17 SOUNDTRACK.XML", files[16].c_str());
}

// A preset's hosted tags wherever they fall in the file: the reader loads the file a card cluster at a time, and a
// tag's name or value can lie across a cluster's edge (the name is in the reader's buffer, which the next cluster is
// loaded over). With the tags moved a character at a time from before an edge to past it, the engine and its sound
// always load: never the default in place of the file's sound.
TEST(Fm18pPresets, TheHostedTagsLoadWhereverACardClustersEdgeFallsInThem) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	FATFS* fs = nullptr;
	DWORD freeClusters = 0;
	CHECK_EQUAL(FR_OK, f_getfree("", &freeClusters, &fs));
	const size_t cluster = static_cast<size_t>(fs->csize) * 512;

	const std::string preset = readFromCard(std::string(kPresets) + "/T01 PIANO 1.XML"); // not the engine's first sound
	const size_t tags = preset.find("hostedEngine=");
	const size_t tagsEnd = preset.find("hostedVoices=") + 20;
	CHECK(tags != std::string::npos && tagsEnd > tags);
	const size_t span = tagsEnd - tags; // the four tags, names and values
	const size_t edge = cluster * ((tags + span + 8 + cluster - 1) / cluster);
	const uint32_t unread = hosted::Slot::unreadRecords();
	int positions = 0;
	// from the edge just after the last tag, to the edge just before the first
	for (size_t tagsAt = edge - span - 8; tagsAt <= edge + 8; tagsAt++) {
		std::string moved = preset;
		moved.insert(tags, std::string(tagsAt - tags, ' '));
		PresetFromTheCard loaded("FM8PEDGE", moved);
		const std::string where = "tags at " + std::to_string(tagsAt) + ", cluster " + std::to_string(cluster);
		CHECK_TEXT(loaded.synth->hosted_.kind() == hosted::Kind::FM1_8P, where.c_str());
		STRCMP_EQUAL_TEXT("PIANO 1", loaded.synth->hosted_->name(), where.c_str());
		char record[hosted::Slot::kMaxRecordText];
		STRCMP_EQUAL_TEXT(hosted::Fm18p::factoryToneHex(0), loaded.synth->hosted_.savedRecord(record), where.c_str());
		positions++;
	}
	LONGS_EQUAL(unread, hosted::Slot::unreadRecords());
	LONGS_EQUAL(span + 17, positions); // every place from the edge after the last tag to the edge before the first
	CHECK(span > std::strlen(hosted::Fm18p::factoryToneHex(0)));
}
