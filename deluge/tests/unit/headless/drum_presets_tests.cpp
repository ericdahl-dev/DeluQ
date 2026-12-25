// DRUM's card files (scripts/drum-presets.py): each of the engine's sounds loads from SYNTHS/DRUM as the preset browser
// loads it and is the engine's own under that name; KITS/DRUM KIT loads as a kit whose every row has a DRUM engine of
// its own; and a kit's choke ends a hosted drum's sound (engine patch 0056), DRUM's and another engine's.
// Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "drum/drum_hosted.h"
#include "model/instrument/kit.h"
#include "preset_from_the_card.h"
#include "processing/sound/sound_drum.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace {
constexpr char const* kPresetsDrum = "SYNTHS/DRUM";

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
	hosted::Drum engine;
	CHECK(engine.loadPreset(index));
	uint8_t record[hosted::Drum::kRecordBytes];
	size_t const bytes = engine.save(record);
	CHECK(bytes != 0);
	char text[2 * sizeof record + 1];
	CHECK(hosted::recordToHex(std::span<uint8_t const>(record, bytes), text) != 0);
	return text;
}

/// A kit loaded from a file of the card, as the kit browser loads it; deleted with this.
struct KitFromTheCard {
	Kit* kit = nullptr;
	KitFromTheCard(char const* folderName, char const* fileName) {
		std::string const path = std::string(folderName) + "/" + fileName + ".XML";
		FilePointer pointer{};
		CHECK(StorageManager::fileExists(path.c_str(), &pointer));
		String name;
		String folder;
		CHECK(name.set(fileName) == Error::NONE);
		CHECK(folder.set(folderName) == Error::NONE);
		Instrument* loaded = nullptr;
		CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::KIT, false, &loaded, &pointer,
		                                             &name, &folder)
		      == Error::NONE);
		kit = static_cast<Kit*>(loaded);
	}
	~KitFromTheCard() { currentSong->deleteOutput(kit); }
	std::vector<SoundDrum*> drums() const {
		std::vector<SoundDrum*> all;
		for (Drum* drum = kit->firstDrum; drum != nullptr; drum = drum->next) {
			CHECK(drum->type == DrumType::SOUND);
			all.push_back(static_cast<SoundDrum*>(drum));
		}
		return all;
	}
};

/// The loudest sample of the next `frames` frames of a drum's hosted engine.
int32_t loudest(SoundDrum* drum, size_t frames) {
	std::vector<int32_t> block(2 * frames, 0);
	drum->hosted_.renderAdd(block.data(), frames);
	int32_t most = 0;
	for (int32_t sample : block) {
		most = std::max(most, sample < 0 ? -sample : sample);
	}
	return most;
}
} // namespace

TEST_GROUP(DrumPresets){};

TEST(DrumPresets, EverySoundIsOnTheCardAndEachLoadsAsTheEnginesOwnAndPlays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	std::vector<std::string> const files = filesIn(kPresetsDrum);
	LONGS_EQUAL(hosted::Drum::kPresets, files.size());
	std::set<std::string> records;
	for (int32_t index = 0; index < hosted::Drum::kPresets; index++) {
		std::string const& file = files[index];
		// "Dnn NAME.XML", in the engine's order
		char number[4];
		snprintf(number, sizeof number, "D%02d", static_cast<int>(index + 1));
		STRCMP_EQUAL_TEXT((std::string(number) + " " + hosted::Drum::kPreset[index].name + ".XML").c_str(),
		                  file.c_str(), file.c_str());
		PresetFromTheCard preset("DRUM" + file.substr(1, 2), textOf(std::string(kPresetsDrum) + "/" + file));
		CHECK_TEXT(preset.synth->synthMode == SynthMode::FM, file.c_str());
		CHECK_TEXT(preset.synth->hosted_.kind() == hosted::Kind::DRUM, file.c_str());
		CHECK_TEXT(static_cast<bool>(preset.synth->hosted_), file.c_str());

		char record[hosted::Slot::kMaxRecordText];
		CHECK(preset.synth->hosted_.recordText(record) != 0);
		STRCMP_EQUAL_TEXT(enginesRecord(index).c_str(), record, file.c_str());
		records.insert(record);

		double most = 0;
		for (double sample : preset.play(60, 8192)) {
			most = std::max(most, std::abs(sample));
		}
		CHECK_TEXT(most > 0, file.c_str());
		LONGS_EQUAL(0, preset.synth->numActiveVoices()); // played by the engine, not by a Deluge Voice
	}
	LONGS_EQUAL(hosted::Drum::kPresets, records.size()); // all different
}

// Can a kit's row hold a hosted engine's sound? By loading: the kit file, read by the firmware as the kit browser does.
TEST(DrumPresets, TheKitLoadsWithAnEngineOfItsOwnOnEveryRow) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	KitFromTheCard card("KITS", "DRUM KIT");
	std::vector<SoundDrum*> const drums = card.drums();
	LONGS_EQUAL(hosted::Drum::kKitPresets, drums.size()); // the first sixteen: the later ones are presets alone
	std::set<hosted::Engine*> engines;
	for (int32_t index = 0; index < hosted::Drum::kKitPresets; index++) {
		SoundDrum* drum = drums[index];
		char const* name = hosted::Drum::kPreset[index].name;
		STRCMP_EQUAL(name, drum->getDrumName().c_str());
		CHECK_TEXT(drum->hosted_.kind() == hosted::Kind::DRUM, name);
		CHECK_TEXT(static_cast<bool>(drum->hosted_), name);
		char record[hosted::Slot::kMaxRecordText];
		CHECK(drum->hosted_.recordText(record) != 0);
		STRCMP_EQUAL_TEXT(enginesRecord(index).c_str(), record, name);
		engines.insert(drum->hosted_.get());

		drum->hosted_->noteOn(60, 127); // and it plays: a hit of its own engine
		CHECK_TEXT(loudest(drum, 2048) > 100000, name);
		drum->hosted_->allSoundOff();
		bool const hat = index == 2 || index == 3; // the two hats choke each other, and nothing else chokes
		CHECK_TEXT((drum->polyphonic == PolyphonyMode::CHOKE) == hat, name);
		if (hat) {
			LONGS_EQUAL(2, drum->chokeGroup);
		}
	}
	LONGS_EQUAL(hosted::Drum::kKitPresets, engines.size()); // each row its own instance
}

// A hit of a drum in choke mode chokes its group (SoundDrum::noteOn -> Kit::choke). That must end a hosted drum's
// sound too, which is no Deluge Voice (engine patch 0056): the open hat stops, the kick rings on.
TEST(DrumPresets, AChokeEndsTheOpenHatAndNothingElse) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	KitFromTheCard card("KITS", "DRUM KIT");
	std::vector<SoundDrum*> const drums = card.drums();
	SoundDrum* kick = drums[0];
	SoundDrum* openHat = drums[3];
	kick->hosted_->noteOn(60, 127);
	openHat->hosted_->noteOn(60, 127);
	CHECK(loudest(openHat, 2048) > 100000);
	CHECK(loudest(kick, 2048) > 100000);

	card.kit->choke(drums[2]->chokeGroup); // what the closed hat's hit does first
	loudest(openHat, 1323);                // DRUM damps: gone within 30 ms
	loudest(kick, 1323);
	LONGS_EQUAL(0, loudest(openHat, 2048));
	CHECK_FALSE(openHat->hosted_->sounding());
	CHECK(loudest(kick, 512) > 100000);
	CHECK(kick->hosted_->sounding());
}

// The same for any hosted engine in a kit: an FM1-8P sound as a drum in choke mode is cut by its group's choke.
TEST(DrumPresets, AChokeEndsAnotherHostedEnginesDrumToo) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	auto const drumOf = [](char const* name, char const* polyphonic) {
		return std::string("<sound name=\"") + name + "\" polyphonic=\"" + polyphonic
		       + "\" voicePriority=\"1\" mode=\"fm\" hostedEngine=\"fm1-8p\">\n"
		         "<osc1 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
		         "<osc2 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
		         "<unison num=\"1\" detune=\"8\" />\n<defaultParams volume=\"0x4CCCCCA8\" pan=\"0x00000000\">\n"
		         "</defaultParams>\n</sound>\n";
	};
	std::string const sound = drumOf("CHOKED", "choke") + drumOf("RINGING", "poly");
	std::string const xml = "<kit firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\">\n"
	                        "<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n</defaultParams>\n<soundSources>\n"
	                        + sound + "</soundSources>\n</kit>\n";
	std::string const path = std::string(kFolder) + "/FMKIT.XML";
	writeToCard(path, xml.data(), xml.size());
	{
		KitFromTheCard card(kFolder, "FMKIT");
		std::vector<SoundDrum*> const drums = card.drums();
		LONGS_EQUAL(2, drums.size());
		for (SoundDrum* drum : drums) {
			CHECK(drum->hosted_.kind() == hosted::Kind::FM1_8P);
			drum->hosted_->noteOn(60, 127);
			CHECK(loudest(drum, 2048) > 0);
		}
		card.kit->choke(drums[0]->chokeGroup);
		CHECK_FALSE(drums[0]->hosted_->sounding());
		LONGS_EQUAL(0, loudest(drums[0], 2048));
		CHECK(drums[1]->hosted_->sounding()); // not in choke mode: it rings on
		CHECK(loudest(drums[1], 2048) > 0);
	}
	f_unlink(path.c_str());
}
