// RXL's card files (scripts/rxl-presets.py): each of the fifteen sounds loads from SYNTHS/RXL as the preset browser
// loads it and is the engine's own under that name; KITS/RXL KIT has an RXL of its own on every row; KITS/DRUM RXL KIT
// has both drum synths in one kit; in both the closed hat ends the open one and nothing else; and SONGS/RXLBEAT opens
// with the Device page on its first drum.
// Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "command_path_engine.h"
#include "engine_status.h"
#include "gui/ui/load/load_song_ui.h"
#include "model/instrument/kit.h"
#include "preset_from_the_card.h"
#include "processing/sound/sound_drum.h"
#include "rxl/rxl_hosted.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

using hosted::Rxl;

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

/// The record the engine itself saves for its preset of this number, as a file holds it.
std::string enginesRecord(int32_t index) {
	Rxl engine;
	CHECK(engine.loadPreset(index));
	uint8_t record[Rxl::kRecordBytes];
	CHECK_EQUAL(sizeof record, engine.save(record));
	char text[2 * sizeof record + 1];
	CHECK(hosted::recordToHex(record, text) != 0);
	return text;
}
int32_t presetOf(std::string const& name) {
	for (int32_t index = 0; index < Rxl::kPresets; index++) {
		if (name == Rxl::kPreset[index].name) {
			return index;
		}
	}
	FAIL(name.c_str());
	return -1;
}

/// A kit loaded from a file of the card, as the kit browser loads it; deleted with this.
struct KitFromTheCard {
	Kit* kit = nullptr;
	explicit KitFromTheCard(char const* fileName) {
		std::string const path = std::string("KITS/") + fileName + ".XML";
		FilePointer pointer{};
		CHECK(StorageManager::fileExists(path.c_str(), &pointer));
		String name;
		String folder;
		CHECK(name.set(fileName) == Error::NONE);
		CHECK(folder.set("KITS") == Error::NONE);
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

void checkRxlRow(SoundDrum* drum) {
	std::string const name = drum->getDrumName().c_str();
	CHECK_TEXT(drum->hosted_.kind() == hosted::Kind::RXL, name.c_str());
	STRCMP_EQUAL("SYNTHS/RXL", drum->path.get());
	char record[hosted::Slot::kMaxRecordText];
	CHECK(drum->hosted_.recordText(record) != 0);
	STRCMP_EQUAL_TEXT(enginesRecord(presetOf(name)).c_str(), record, name.c_str());
}

/// The two hats choke each other, and no other row chokes or is choked.
void checkTheHatsChoke(KitFromTheCard const& card) {
	SoundDrum* closed = nullptr;
	SoundDrum* open = nullptr;
	SoundDrum* kick = nullptr;
	for (SoundDrum* drum : card.drums()) {
		std::string const name = drum->getDrumName().c_str();
		closed = name == "CLOSED HAT" ? drum : closed;
		open = name == "OPEN HAT" ? drum : open;
		kick = name == "KICK" ? drum : kick;
		CHECK_TEXT((drum->polyphonic == PolyphonyMode::CHOKE) == (name == "CLOSED HAT" || name == "OPEN HAT"), name.c_str());
	}
	CHECK(closed != nullptr && open != nullptr && kick != nullptr);
	LONGS_EQUAL(closed->chokeGroup, open->chokeGroup);
	kick->hosted_->noteOn(60, 127);
	open->hosted_->noteOn(60, 127);
	CHECK(loudest(open, 2048) > 100000);
	CHECK(loudest(kick, 2048) > 100000);
	card.kit->choke(closed->chokeGroup); // what the closed hat's hit does first
	loudest(open, 662);                  // RXL's fade: gone within 15 ms
	loudest(kick, 662);
	LONGS_EQUAL(0, loudest(open, 2048));
	CHECK_FALSE(open->hosted_->sounding());
	CHECK(loudest(kick, 512) > 100000);
	CHECK(kick->hosted_->sounding());
	kick->hosted_->allSoundOff();
}
} // namespace

TEST_GROUP(RxlPresets){};

TEST(RxlPresets, TheFifteenSoundsAreOnTheCardAndEachLoadsAsTheEnginesOwnAndPlays) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	for (int32_t index = 0; index < Rxl::kPresets; index++) {
		char number[4];
		snprintf(number, sizeof number, "R%02d", static_cast<int>(index + 1));
		std::string const file = std::string(number) + " " + Rxl::kPreset[index].name + ".XML";
		PresetFromTheCard preset("RXL" + std::string(number + 1), textOf("SYNTHS/RXL/" + file));
		CHECK_TEXT(preset.synth->synthMode == SynthMode::FM, file.c_str());
		CHECK_TEXT(preset.synth->hosted_.kind() == hosted::Kind::RXL, file.c_str());
		char record[hosted::Slot::kMaxRecordText];
		CHECK(preset.synth->hosted_.recordText(record) != 0);
		STRCMP_EQUAL_TEXT(enginesRecord(index).c_str(), record, file.c_str());
		double most = 0;
		for (StereoSample const& frame : preset.playStereo({60}, 8192, 0)) { // from the hit: the closed hat lasts 86 ms
			most = std::max(most, std::abs(static_cast<double>(frame.l)));
		}
		CHECK_TEXT(most > 0, file.c_str());
		LONGS_EQUAL(0, preset.synth->numActiveVoices()); // played by the engine, not by a Deluge Voice
	}
}

TEST(RxlPresets, TheKitHasAnEngineOfItsOwnOnEveryRow) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	KitFromTheCard card("RXL KIT");
	std::vector<SoundDrum*> const drums = card.drums();
	LONGS_EQUAL(Rxl::kPresets, drums.size());
	std::set<hosted::Engine*> engines;
	for (int32_t index = 0; index < Rxl::kPresets; index++) {
		STRCMP_EQUAL(Rxl::kPreset[index].name, drums[index]->getDrumName().c_str());
		checkRxlRow(drums[index]);
		engines.insert(drums[index]->hosted_.get());
	}
	LONGS_EQUAL(Rxl::kPresets, engines.size());
	checkTheHatsChoke(card);
}

TEST(RxlPresets, TheMixedKitHasBothDrumSynths) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	KitFromTheCard card("DRUM RXL KIT");
	std::vector<SoundDrum*> const drums = card.drums();
	std::vector<std::string> const names = {"KICK", "SNARE",    "CLAP", "CLOSED HAT",
	                                        "OPEN HAT", "RIDE", "COWBELL", "RIM"};
	LONGS_EQUAL(names.size(), drums.size());
	for (size_t row = 0; row < names.size(); row++) {
		STRCMP_EQUAL(names[row].c_str(), drums[row]->getDrumName().c_str());
		if (row < 3) {
			CHECK_TEXT(drums[row]->hosted_.kind() == hosted::Kind::DRUM, names[row].c_str());
			STRCMP_EQUAL("SYNTHS/DRUM", drums[row]->path.get());
			drums[row]->hosted_->noteOn(60, 127);
			CHECK_TEXT(loudest(drums[row], 2048) > 100000, names[row].c_str());
			drums[row]->hosted_->allSoundOff();
		}
		else {
			checkRxlRow(drums[row]);
		}
	}
	checkTheHatsChoke(card);
}

// The song's kit clip has Affect Entire off and the kit's selected drum is the KICK, so the Device page is on that drum
TEST(RxlPresets, TheBeatOpensWithTheDevicePageOnTheKick) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	currentSong->setSongFullPath("SONGS/RXLBEAT.XML");
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
	command_path::install();
	command_path::poll();
	engine_status::Status status{};
	engine_status::collect(status);
	command_path::uninstall();
	CHECK(status.device.kit);
	CHECK_EQUAL(int(hosted::Kind::RXL), int(status.device.engine));
	STRCMP_EQUAL("RXL", status.device.engineName);
	STRCMP_EQUAL("KICK", status.device.soundName);
	STRCMP_EQUAL("PITCH", status.device.controls[0].name);
	STRCMP_EQUAL("CLICK", status.device.controls[7].name);
	int32_t rows = 0;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type == OutputType::KIT) {
			for (Drum* drum = static_cast<Kit*>(output)->firstDrum; drum != nullptr; drum = drum->next) {
				checkRxlRow(static_cast<SoundDrum*>(drum));
				rows++;
			}
		}
	}
	LONGS_EQUAL(Rxl::kPresets, rows);
}
