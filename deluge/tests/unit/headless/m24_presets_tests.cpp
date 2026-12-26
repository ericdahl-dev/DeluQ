// The card's M24 presets (SYNTHS/M24, scripts/m24-presets.py): each loads from the card as the preset browser loads it, is
// the engine's own under that name and plays without a Deluge Voice; a model chosen by the first control plays and is saved
// with the sound; a kit's row can be an M24, and a choke ends it.
// Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "m24/m24_hosted.h"
#include "model/instrument/kit.h"
#include "modulation/params/param_set.h"
#include "preset_from_the_card.h"
#include "processing/sound/sound_drum.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using hosted::M24;

namespace {
std::string textOf(std::string const& path) {
	FIL file;
	LONGS_EQUAL_TEXT(FR_OK, f_open(&file, path.c_str(), FA_READ), path.c_str());
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	CHECK_EQUAL(text.size(), read);
	f_close(&file);
	return text;
}
std::string pathOf(int32_t index) {
	char number[8];
	snprintf(number, sizeof number, "M%02d ", static_cast<int>(index + 1));
	return std::string("SYNTHS/M24/") + number + M24::kPreset[index].name + ".XML";
}
/// The record the engine itself saves for its preset of this number, as a file holds it.
std::string enginesRecord(int32_t index) {
	M24 engine;
	CHECK(engine.loadPreset(index));
	uint8_t record[M24::kRecordBytes];
	CHECK_EQUAL(sizeof record, engine.save(record));
	char text[2 * sizeof record + 1];
	CHECK(hosted::recordToHex(record, text) != 0);
	return text;
}
double loudest(std::vector<StereoSample> const& heard) {
	double most = 0;
	for (StereoSample const& frame : heard) {
		most = std::max({most, std::abs(static_cast<double>(frame.l)), std::abs(static_cast<double>(frame.r))});
	}
	return most;
}
} // namespace

TEST_GROUP(M24Presets){};

TEST(M24Presets, EachIsOnTheCardAndLoadsAsTheEnginesOwnAndPlays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	for (int32_t index = 0; index < M24::kPresets; index++) {
		std::string const path = pathOf(index);
		PresetFromTheCard preset("M24" + std::to_string(index), textOf(path));
		CHECK_TEXT(preset.synth->hosted_.kind() == hosted::Kind::M24, path.c_str());
		char record[hosted::Slot::kMaxRecordText];
		CHECK(preset.synth->hosted_.recordText(record) != 0);
		STRCMP_EQUAL_TEXT(enginesRecord(index).c_str(), record, path.c_str());
		CHECK_TEXT(loudest(preset.playStereo({60, 64, 67}, 8192, 0)) > 0, path.c_str());
		LONGS_EQUAL(0, preset.synth->numActiveVoices()); // played by the engine, not by a Deluge Voice
	}
}

// The first control as the param a clip has: the sound is that model's
TEST(M24Presets, TheMapsParamChoosesTheModelThatPlays) {
	if (noCard()) {
		return;
	}
	auto const at = [](char const* where) { // which step a freeze is in: the firmware's own message doesn't say
		printf(" [%s]", where);
		fflush(stdout);
	};
	mountTheCard();
	at("mounted");
	std::vector<double> bass;
	{
		PresetFromTheCard preset("M24A", textOf(pathOf(0)));
		at("first loaded");
		for (StereoSample const& frame : preset.playStereo({48}, 4096, 0)) {
			bass.push_back(frame.l);
		}
		at("first played");
	}
	PresetFromTheCard preset("M24B", textOf(pathOf(0)));
	at("second loaded");
	preset.params().getUnpatchedParamSet()->params[deluge::modulation::params::UNPATCHED_HOSTED_1].setCurrentValueBasicForSetup(
	    M24::positionOfNumber(21));
	at("model set");
	std::vector<double> bell;
	for (StereoSample const& frame : preset.playStereo({48}, 4096, 0)) {
		bell.push_back(frame.l);
	}
	STRCMP_EQUAL("MATERIAL", preset.synth->hosted_.controlName(1));
	CHECK(bell != bass);
}

TEST(M24Presets, AKitsRowCanBeAnM24AndAChokeEndsIt) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	auto const row = [](char const* name, int32_t preset) {
		return std::string("<sound name=\"") + name + "\" polyphonic=\"choke\" voicePriority=\"1\" mode=\"fm\" hostedEngine=\"m24\" "
		       "hostedRecord=\"" + enginesRecord(preset) + "\">\n"
		         "<osc1 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
		         "<osc2 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
		         "<unison num=\"1\" detune=\"8\" />\n<defaultParams volume=\"0x4CCCCCA8\" pan=\"0x00000000\">\n"
		         "</defaultParams>\n</sound>\n";
	};
	std::string const xml = "<kit firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\">\n"
	                        "<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n</defaultParams>\n<soundSources>\n"
	                        + row("KICK", 29) + row("BELL", 24) + "</soundSources>\n</kit>\n";
	std::string const path = std::string(kFolder) + "/M24KIT.XML";
	writeToCard(path, xml.data(), xml.size());
	{
		FilePointer pointer{};
		CHECK(StorageManager::fileExists(path.c_str(), &pointer));
		String name;
		String folder;
		CHECK(name.set("M24KIT") == Error::NONE);
		CHECK(folder.set(kFolder) == Error::NONE);
		Instrument* loaded = nullptr;
		CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::KIT, false, &loaded, &pointer, &name,
		                                             &folder)
		      == Error::NONE);
		auto* const kit = static_cast<Kit*>(loaded);
		int rows = 0;
		for (Drum* drum = kit->firstDrum; drum != nullptr; drum = drum->next) {
			auto* const sound = static_cast<SoundDrum*>(drum);
			CHECK(sound->hosted_.kind() == hosted::Kind::M24);
			sound->hosted_->noteOn(60, 100);
			std::vector<int32_t> block(2 * 1024, 0);
			sound->hosted_.renderAdd(block.data(), 1024);
			CHECK(*std::max_element(block.begin(), block.end()) > 1000000);
			CHECK(sound->hosted_->sounding());
			rows++;
		}
		LONGS_EQUAL(2, rows);
		kit->choke(kit->firstDrum == nullptr ? 0 : static_cast<SoundDrum*>(kit->firstDrum)->chokeGroup);
		for (Drum* drum = kit->firstDrum; drum != nullptr; drum = drum->next) {
			std::vector<int32_t> block(2 * 256, 0);
			static_cast<SoundDrum*>(drum)->hosted_.renderAdd(block.data(), 256); // 3 ms and a little
			CHECK_FALSE(static_cast<SoundDrum*>(drum)->hosted_->sounding());
		}
		currentSong->deleteOutput(kit);
	}
	f_unlink(path.c_str());
}
