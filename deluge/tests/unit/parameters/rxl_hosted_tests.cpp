// RXL (deluge/hosted/rxl) as a hosted engine through the Slot a Sound keeps it in: made by its saved name, its record
// as a file's text and back, its controls and settings with the type, and a hash of what its presets sound like that
// every build must give. The voice itself is tested without the firmware (deluge/hosted/rxl/run.sh): the types, FM,
// the filter, the clip's ten sounds, block sizes, allocations, and that whatever is said to be idle is.
#include "CppUTest/TestHarness.h"
#include "hosted_slot.h"
#include "rxl/rxl_hosted.h"
#include <cstring>
#include <string>
#include <vector>

using hosted::Rxl;

namespace {
// 0.5 s of a hit through the slot, as a Sound renders it: blocks of 128 frames.
std::vector<int32_t> play(hosted::Slot& slot, int32_t note, int32_t velocity) {
	std::vector<int32_t> out(2 * 22016, 0);
	slot->noteOn(note, velocity);
	for (size_t at = 0; at < out.size() / 2; at += 128) {
		slot.renderAdd(out.data() + 2 * at, 128);
	}
	slot->allSoundOff();
	return out;
}
std::string settingText(const hosted::Slot& slot, int32_t page, int32_t place, int32_t value) {
	char text[16];
	slot.settingText(page, place, value, text);
	return text;
}
std::string controlText(const hosted::Slot& slot, int32_t control) {
	char text[16];
	slot->controlText(control, slot->patchPosition(control), text);
	return text;
}
} // namespace

TEST_GROUP(RxlHosted){};

TEST(RxlHosted, theSlotMakesItByItsSavedNameAndItIsOneVoice) {
	hosted::Slot slot;
	CHECK(slot.readTag("hostedEngine", "rxl"));
	CHECK(slot.kind() == hosted::Kind::RXL);
	STRCMP_EQUAL("rxl", slot.savedName());
	STRCMP_EQUAL("RXL", slot->name());
	LONGS_EQUAL(1, slot->voiceLimit());
	LONGS_EQUAL(Rxl::kParamCount, slot->paramCount());
	CHECK_FALSE(slot.sounding());
	bool sound = false;
	for (int32_t v : play(slot, 60, 100)) {
		sound = sound || v > 1000000 || v < -1000000;
	}
	CHECK_TEXT(sound, "an RXL in the slot is silent");
	CHECK_FALSE(slot.sounding()); // allSoundOff cut it
}

TEST(RxlHosted, aNewSoundIsTheFirstPresetAndEveryPresetIsADifferentSound) {
	hosted::Slot slot;
	slot.set(hosted::Kind::RXL);
	for (int32_t id = 0; id < Rxl::kParamCount; id++) {
		LONGS_EQUAL(Rxl::kPreset[0].pots[id], slot->param(id));
	}
	auto* engine = static_cast<Rxl*>(slot.get());
	std::vector<std::vector<int32_t>> heard;
	for (int32_t preset = 0; preset < Rxl::kPresets; preset++) {
		CHECK(engine->loadPreset(preset));
		heard.push_back(play(slot, 60, 100));
		for (size_t earlier = 0; earlier + 1 < heard.size(); earlier++) {
			CHECK_TEXT(heard[earlier] != heard.back(), Rxl::kPreset[preset].name);
		}
	}
}

// The sound, pinned: a loud and a soft hit of every preset through the slot, hashed. x86 and armhf must both give
// this number; CI runs this test on both. A change here is a change of the sound: say so in the pull request and raise
// kSoundRevision.
TEST(RxlHosted, everyBuildMakesTheSameSamples) {
	uint64_t hash = 1469598103934665603ULL;
	for (int32_t preset = 0; preset < Rxl::kPresets; preset++) {
		hosted::Slot slot;
		slot.set(hosted::Kind::RXL);
		static_cast<Rxl*>(slot.get())->loadPreset(preset);
		for (int32_t velocity : {127, 70}) {
			for (int32_t sample : play(slot, velocity == 127 ? 60 : 53, velocity)) {
				hash = (hash ^ static_cast<uint32_t>(sample)) * 1099511628211ULL;
			}
		}
	}
	if (hash != 0x2d827035c683a417ULL) {
		char text[64];
		snprintf(text, sizeof text, "the presets hash to 0x%016llxULL", static_cast<unsigned long long>(hash));
		FAIL(text);
	}
}

// What a song or a preset file holds: hostedRecord, the params as hex after "RXL" and a version
TEST(RxlHosted, theRecordGoesToAFilesTextAndBack) {
	hosted::Slot slot;
	slot.set(hosted::Kind::RXL);
	static_cast<Rxl*>(slot.get())->loadPreset(8);
	char text[hosted::Slot::kMaxRecordText];
	const size_t length = slot.recordText(text);
	LONGS_EQUAL(2 * Rxl::kRecordBytes, length);
	STRNCMP_EQUAL("52584c01", text, 8);

	hosted::Slot other;
	CHECK(other.readTag("hostedEngine", "rxl"));
	CHECK(other.readTag("hostedRecord", text));
	for (int32_t id = 0; id < Rxl::kParamCount; id++) {
		LONGS_EQUAL(Rxl::kPreset[8].pots[id], other->param(id));
	}
	CHECK(play(slot, 60, 127) == play(other, 60, 127));

	// text that is not an RXL's record leaves the sound as it was: another engine's, a param over its limit, cut short
	std::string wrong(text);
	wrong[1] = '4';
	CHECK_FALSE(other.loadRecordText(wrong.c_str()));
	std::string over(text);
	over[8 + 2 * Rxl::kType] = '7';
	CHECK_FALSE(other.loadRecordText(over.c_str()));
	CHECK_FALSE(other.loadRecordText(std::string(text, length - 2).c_str()));
	LONGS_EQUAL(Rxl::kPreset[8].pots[Rxl::kPitch], other->param(Rxl::kPitch));
}

// Pitch, decay, filter and click are at the same encoders in every type; what the other four do goes with it
TEST(RxlHosted, theControlsNamesGoWithTheType) {
	hosted::Slot slot;
	slot.set(hosted::Kind::RXL);
	const char* names[4][8] = {{"PITCH", "SWEEP", "SWP TIME", "DECAY", "FILTER", "FM PITCH", "FM", "CLICK"},
	                           {"PITCH", "SWEEP", "SWP TIME", "DECAY", "FILTER", "N PITCH", "MIX", "CLICK"},
	                           {"PITCH", "PITCH 2", "PITCH 3", "DECAY", "FILTER", "FM 3", "FM 2", "CLICK"},
	                           {"PITCH", "PITCH 2", "PITCH 3", "DECAY", "FILTER", "FM 3", "FM 2", "CLICK"}};
	for (int32_t type = 0; type < 4; type++) {
		slot.setSetting(0, 1, type);
		for (int32_t control = 0; control < 8; control++) {
			STRCMP_EQUAL(names[type][control], slot->controlInfo(control).name);
			CHECK(!controlText(slot, control).empty());
			CHECK(controlText(slot, control).size() <= 9);
		}
	}
	slot.setSetting(0, 1, Rxl::kTone);
	slot.setSetting(0, 5, 1); // the two oscillators mixed
	STRCMP_EQUAL("PITCH 2", slot->controlInfo(5).name);
	STRCMP_EQUAL("MIX", slot->controlInfo(6).name);

	auto* engine = static_cast<Rxl*>(slot.get());
	engine->loadPreset(0); // the KICK's, as a screen has them
	const char* kick[8] = {"46 Hz", "28.5 st", "157 ms", "417 ms", "13.2 kHz", "195 Hz", "0 %", "100 %"};
	for (int32_t control = 0; control < 8; control++) {
		STRCMP_EQUAL(kick[control], controlText(slot, control).c_str());
	}
	engine->loadPreset(1); // the SNARE's
	STRCMP_EQUAL("21.0 kHz", controlText(slot, 5).c_str());
	STRCMP_EQUAL("62 % N", controlText(slot, 6).c_str());
}

TEST(RxlHosted, theSettingsAreThreePagesWithDriveFirst) {
	hosted::Slot slot;
	slot.set(hosted::Kind::RXL);
	LONGS_EQUAL(3, slot.settingPages());
	const char* pages[3] = {"VOICE", "COLOR", "TRIM"};
	const char* names[3][8] = {
	    {"DRIVE", "TYPE", "WAVE", "WAVE 2", "WAVE 3", "FM/MIX", "ATTACK", "SLOPE"},
	    {"SWP SLOP", "FLT TYPE", "FLT RES", "FLT DRV", "CLK TYPE", "CLK PIT", "REPEAT", "REP TIME"},
	    {"FINE", "", "", "", "", "", "", "LEVEL"}};
	int32_t settings = 0;
	for (int32_t page = 0; page < 3; page++) {
		STRCMP_EQUAL(pages[page], slot.settingPageName(page));
		for (int32_t place = 0; place < 8; place++) {
			const hosted::SettingInfo about = slot.settingInfo(page, place);
			STRCMP_EQUAL(names[page][place], about.name);
			CHECK(std::strlen(about.name) <= 8);
			if (about.name[0] == 0) {
				CHECK_FALSE(slot.setSetting(page, place, 1));
				continue;
			}
			settings++;
			CHECK(about.stepped ? about.values <= 8 : about.values == 128);
			for (int32_t value = 0; value < about.values; value++) {
				slot.setSetting(page, place, value);
				LONGS_EQUAL(value, slot.setting(page, place));
				CHECK(!settingText(slot, page, place, value).empty());
				CHECK(settingText(slot, page, place, value).size() <= 9);
			}
			slot.setSetting(page, place, 1000);
			LONGS_EQUAL(about.values - 1, slot.setting(page, place));
		}
	}
	LONGS_EQUAL(Rxl::kParamCount - 8, settings); // every param of the record is a control or a setting
	STRCMP_EQUAL("", slot.settingPageName(3));
	STRCMP_EQUAL("", slot.settingInfo(3, 0).name);
}

TEST(RxlHosted, theSettingsTexts) {
	hosted::Slot slot;
	slot.set(hosted::Kind::RXL);
	STRCMP_EQUAL("100 %", settingText(slot, 0, 0, 127).c_str());
	const char* types[4] = {"TONE", "SNARE", "CYMBAL", "HAT"};
	for (int32_t type = 0; type < 4; type++) {
		STRCMP_EQUAL(types[type], settingText(slot, 0, 1, type).c_str());
	}
	const char* waves[5] = {"SINE", "TRI", "SAW", "SQUARE", "NOISE"};
	for (int32_t wave = 0; wave < 5; wave++) {
		STRCMP_EQUAL(waves[wave], settingText(slot, 0, 2, wave).c_str());
	}
	STRCMP_EQUAL("FM", settingText(slot, 0, 5, 0).c_str());
	STRCMP_EQUAL("MIX", settingText(slot, 0, 5, 1).c_str());
	STRCMP_EQUAL("OFF", settingText(slot, 0, 6, 0).c_str());
	STRCMP_EQUAL("256 ms", settingText(slot, 0, 6, 127).c_str());
	STRCMP_EQUAL("-64", settingText(slot, 0, 7, 0).c_str());
	STRCMP_EQUAL("0", settingText(slot, 0, 7, 64).c_str());
	STRCMP_EQUAL("+63", settingText(slot, 0, 7, 127).c_str());
	const char* filters[7] = {"LOW", "HIGH", "BAND", "NOTCH", "PEAK", "LOW 2", "OFF"};
	for (int32_t type = 0; type < 7; type++) {
		STRCMP_EQUAL(filters[type], settingText(slot, 1, 1, type).c_str());
	}
	const char* clicks[5] = {"SNAP", "STEP", "TICK", "KNOCK", "STICK"};
	for (int32_t type = 0; type < 5; type++) {
		STRCMP_EQUAL(clicks[type], settingText(slot, 1, 4, type).c_str());
	}
	STRCMP_EQUAL("-24.0 st", settingText(slot, 1, 5, 0).c_str());
	STRCMP_EQUAL("0 st", settingText(slot, 1, 5, 64).c_str());
	STRCMP_EQUAL("OFF", settingText(slot, 1, 6, 0).c_str());
	STRCMP_EQUAL("3", settingText(slot, 1, 6, 3).c_str());
	STRCMP_EQUAL("3.0 ms", settingText(slot, 1, 7, 0).c_str());
	STRCMP_EQUAL("192 ms", settingText(slot, 1, 7, 127).c_str());
	STRCMP_EQUAL("-50 ct", settingText(slot, 2, 0, 0).c_str());
	STRCMP_EQUAL("127", settingText(slot, 2, 7, 127).c_str());
}

// What changes nothing at the next hit says why (rxl_tests.cpp checks that it is so)
TEST(RxlHosted, anIdleSettingOrControlSaysWhy) {
	hosted::Slot slot;
	slot.set(hosted::Kind::RXL);
	auto* engine = static_cast<Rxl*>(slot.get());
	const auto idle = [&slot](int32_t page, int32_t place) -> std::string {
		const char* why = slot.settingIdle(page, place);
		return why != nullptr ? why : "-";
	};
	// a KICK: one oscillator, a tick, no repeats
	STRCMP_EQUAL("NO FM", slot.controlIdleWhy(5));
	STRCMP_EQUAL("", slot.controlIdleWhy(6));
	STRCMP_EQUAL("2 WAVES", idle(0, 4).c_str());
	STRCMP_EQUAL("NO REPEAT", idle(1, 7).c_str());
	STRCMP_EQUAL("-", idle(1, 5).c_str());
	engine->setParam(Rxl::kClick, 0);
	STRCMP_EQUAL("NO CLICK", idle(1, 4).c_str());
	engine->setParam(Rxl::kSweep, 0);
	STRCMP_EQUAL("NO SWEEP", slot.controlIdleWhy(2));
	engine->setParam(Rxl::kAmount, 50); // FM fades with the sweep's time, so that does something again
	STRCMP_EQUAL("", slot.controlIdleWhy(2));
	STRCMP_EQUAL("", slot.controlIdleWhy(5));
	engine->loadPreset(1); // a SNARE
	STRCMP_EQUAL("TONE ONLY", idle(0, 5).c_str());
	STRCMP_EQUAL("SNARE", idle(0, 3).c_str());
	engine->setParam(Rxl::kAmount, 127);
	STRCMP_EQUAL("MIX NOISE", slot.controlIdleWhy(0));
	engine->setParam(Rxl::kAmount, 0);
	STRCMP_EQUAL("MIX TONE", slot.controlIdleWhy(4));
	engine->loadPreset(3); // an OPEN HAT
	STRCMP_EQUAL("NO SWEEP", idle(1, 0).c_str());
	engine->setParam(Rxl::kFilterType, Rxl::kFilterOff);
	STRCMP_EQUAL("FLT OFF", slot.controlIdleWhy(4));
	engine->setParam(Rxl::kColor, 0);
	STRCMP_EQUAL("NO FM 3", slot.controlIdleWhy(2));
}
