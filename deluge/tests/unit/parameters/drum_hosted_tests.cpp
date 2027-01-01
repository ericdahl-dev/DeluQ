// DRUM (deluge/hosted/drum) as a hosted engine through the Slot a Sound keeps it in: made by its saved name, its
// record as a file's text and back, its presets, and a hash of what they sound like that every build must give. The
// voice itself is tested without the firmware (deluge/hosted/drum/run.sh): pitch, the drop, the noise, the clap,
// the clip's eight sounds, block sizes, allocations.
#include "CppUTest/TestHarness.h"
#include "drum/drum_hosted.h"
#include "hosted_slot.h"
#include "settings_test_engine.h"
#include <cstring>
#include <string>
#include <vector>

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
} // namespace

TEST_GROUP(DrumHosted){};

TEST(DrumHosted, theSlotMakesItByItsSavedNameAndItIsOneVoice) {
	hosted::Slot slot;
	CHECK(slot.readTag("hostedEngine", "drum"));
	CHECK(slot.kind() == hosted::Kind::DRUM);
	STRCMP_EQUAL("drum", slot.savedName());
	STRCMP_EQUAL("DRUM", slot->name());
	STRCMP_EQUAL("DRUM", hosted::infoOf(hosted::Kind::DRUM)->menuName);
	LONGS_EQUAL(1, slot->voiceLimit());
	LONGS_EQUAL(hosted::Drum::kParamCount, slot->paramCount());
	CHECK_FALSE(slot.sounding());
	const auto heard = play(slot, 60, 100);
	bool sound = false;
	for (int32_t v : heard) {
		sound = sound || v > 1000000 || v < -1000000;
	}
	CHECK_TEXT(sound, "a DRUM in the slot is silent");
	CHECK_FALSE(slot.sounding()); // allSoundOff cut it
}

TEST(DrumHosted, aNewSoundIsTheFirstPresetAndEveryPresetIsADifferentSound) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	for (int32_t id = 0; id < hosted::Drum::kParamCount; id++) {
		LONGS_EQUAL(hosted::Drum::kPreset[0].pots[id], slot->param(id));
	}
	auto* engine = static_cast<hosted::Drum*>(slot.get());
	std::vector<std::vector<int32_t>> heard;
	for (int32_t preset = 0; preset < hosted::Drum::kPresets; preset++) {
		CHECK(engine->loadPreset(preset));
		for (int32_t id = 0; id < hosted::Drum::kParamCount; id++) {
			LONGS_EQUAL(hosted::Drum::kPreset[preset].pots[id], slot->param(id)); // every pot within its range
		}
		heard.push_back(play(slot, 60, 100));
		for (size_t earlier = 0; earlier + 1 < heard.size(); earlier++) {
			CHECK_TEXT(heard[earlier] != heard.back(), hosted::Drum::kPreset[preset].name);
		}
	}
	CHECK_FALSE(engine->loadPreset(hosted::Drum::kPresets));
	CHECK_FALSE(engine->loadPreset(-1));
}

// The sound, pinned: a loud and a soft hit of each preset through the slot, hashed: the first sixteen (none has CLICK, and
// the number is the one from before there was one), and those added later. The voice is single-precision float built
// without fused multiply-add and with no libm, so x86 and armhf must both give these numbers; CI runs this test on both.
// A change here is a change of the sound: say so in the pull request and raise kSoundRevision.
TEST(DrumHosted, everyBuildMakesTheSameSamples) {
	const auto hits = [](int32_t first, int32_t end) {
		uint64_t hash = 1469598103934665603ULL;
		for (int32_t preset = first; preset < end; preset++) {
			hosted::Slot slot;
			slot.set(hosted::Kind::DRUM);
			static_cast<hosted::Drum*>(slot.get())->loadPreset(preset);
			for (int32_t velocity : {127, 70}) {
				for (int32_t sample : play(slot, velocity == 127 ? 60 : 53, velocity)) {
					hash = (hash ^ static_cast<uint32_t>(sample)) * 1099511628211ULL;
				}
			}
		}
		return hash;
	};
	const uint64_t kit = hits(0, hosted::Drum::kKitPresets);
	const uint64_t later = hits(hosted::Drum::kKitPresets, hosted::Drum::kPresets);
	if (kit != 0xab970e0e765f36bbULL || later != 0xdc9f17e397d187d3ULL) {
		char text[112];
		snprintf(text, sizeof text, "the kit's presets hash to 0x%016llxULL, the later ones to 0x%016llxULL",
		         static_cast<unsigned long long>(kit), static_cast<unsigned long long>(later));
		FAIL(text);
	}
}

// What a song or a preset file holds: hostedRecord, the params as hex after "DRUM" and a version
TEST(DrumHosted, theRecordGoesToAFilesTextAndBack) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	static_cast<hosted::Drum*>(slot.get())->loadPreset(6);
	char text[hosted::Slot::kMaxRecordText];
	const size_t length = slot.recordText(text);
	LONGS_EQUAL(2 * (5 + hosted::Drum::kClick), length); // without CLICK, as before there was one
	STRNCMP_EQUAL("4452554d01", text, 10);

	hosted::Slot other;
	CHECK(other.readTag("hostedEngine", "drum"));
	CHECK(other.readTag("hostedRecord", text));
	for (int32_t id = 0; id < hosted::Drum::kParamCount; id++) {
		LONGS_EQUAL(hosted::Drum::kPreset[6].pots[id], other->param(id));
	}
	CHECK(play(slot, 60, 127) == play(other, 60, 127));

	// text that is not a DRUM's record leaves the sound as it was: another engine's, a param over its limit, cut short
	std::string wrong(text);
	wrong[1] = 'f'; // "ORUM"
	CHECK_FALSE(other.loadRecordText(wrong.c_str()));
	std::string over(text);
	over[10 + 2 * hosted::Drum::kWave] = '7'; // wave 0x7n
	CHECK_FALSE(other.loadRecordText(over.c_str()));
	CHECK_FALSE(other.loadRecordText(std::string(text, length - 2).c_str()));
	LONGS_EQUAL(hosted::Drum::kPreset[6].pots[hosted::Drum::kPitch], other->param(hosted::Drum::kPitch));
}

// CLICK through a file's text: kept, and a file from before there was one has none.
TEST(DrumHosted, clickIsSavedAndAnOlderFileHasNone) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	char old[hosted::Slot::kMaxRecordText];
	CHECK(slot.recordText(old) != 0);
	STRCMP_EQUAL("4452554d011f3c40475813" "2b14004000660e000000" "0060", old); // a KICK as #260 saves it
	const auto plain = play(slot, 60, 127);
	CHECK(slot.setSetting(1, 1, 90));
	char text[hosted::Slot::kMaxRecordText];
	LONGS_EQUAL(2 * (5 + hosted::Drum::kClick + 1), slot.recordText(text));
	STRNCMP_EQUAL("4452554d02", text, 10);
	hosted::Slot other;
	other.set(hosted::Kind::DRUM);
	CHECK(other.loadRecordText(text));
	LONGS_EQUAL(90, other.setting(1, 1));
	CHECK(play(other, 60, 127) != plain);
	CHECK(other.loadRecordText(old));
	LONGS_EQUAL(0, other.setting(1, 1));
	hosted::Slot fresh;
	fresh.set(hosted::Kind::DRUM);
	CHECK(fresh.loadRecordText(old));
	CHECK(play(fresh, 60, 127) == plain);
}

// N SLOPE, the EQ peak and N WIDTH: saved in the third version of the record, not in the files from before them, and the
// same samples on x86 and armhf, left and right (the hash is of these samples alone: a new number is a changed sound).
TEST(DrumHosted, slopePeakAndWidthAreSavedAndEveryBuildMakesTheSameSamples) {
	uint64_t hash = 1469598103934665603ULL;
	for (int32_t preset : {1, 3, 4, 7, 17}) {
		hosted::Slot slot;
		slot.set(hosted::Kind::DRUM);
		static_cast<hosted::Drum*>(slot.get())->loadPreset(preset);
		char old[hosted::Slot::kMaxRecordText];
		CHECK(slot.recordText(old) != 0);
		const auto plain = play(slot, 60, 127);
		CHECK(slot.setSetting(1, 2, 90));
		CHECK(slot.setSetting(1, 3, 100));
		CHECK(slot.setSetting(1, 4, 80));
		CHECK(slot.setSetting(1, 5, 100));
		char text[hosted::Slot::kMaxRecordText];
		LONGS_EQUAL(2 * hosted::Drum::kRecordBytes, slot.recordText(text));
		STRNCMP_EQUAL("4452554d03", text, 10);
		hosted::Slot other;
		other.set(hosted::Kind::DRUM);
		CHECK(other.loadRecordText(text));
		const auto shaped = play(other, 60, 127);
		CHECK(shaped != plain);
		bool wide = false;
		for (size_t i = 0; i < shaped.size(); i++) {
			wide = wide || (i % 2 == 1 && shaped[i] != shaped[i - 1]);
			CHECK_EQUAL(plain[i & ~size_t{1}], plain[i]); // the plain one is mono
			hash = (hash ^ static_cast<uint32_t>(shaped[i])) * 1099511628211ULL;
		}
		CHECK(wide);
		hosted::Slot fresh;
		fresh.set(hosted::Kind::DRUM);
		CHECK(fresh.loadRecordText(text));
		CHECK(fresh.loadRecordText(old)); // over a shaped one: nothing of it is left
		CHECK(play(fresh, 60, 127) == plain);
	}
	if (hash != 0xc0f8aaa3d619f758ULL) {
		char text[80];
		snprintf(text, sizeof text, "the shaped presets hash to 0x%016llxULL", static_cast<unsigned long long>(hash));
		FAIL(text);
	}
}

// The eight live controls through the slot, as a Sound applies them each render: unset plays the record
TEST(DrumHosted, theSlotAppliesTheEightControlsOnTopOfTheRecord) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	auto& engine = *static_cast<hosted::Drum*>(slot.get());
	int32_t positions[hosted::Engine::kControls];
	for (int32_t& position : positions) {
		position = hosted::Slot::kUnset;
	}
	slot.applyControls(positions);
	LONGS_EQUAL(engine.param(hosted::Drum::kToneDecay), engine.playing(hosted::Drum::kToneDecay));
	positions[3] = 0x7FFFFFFF;
	slot.applyControls(positions);
	LONGS_EQUAL(127, engine.playing(hosted::Drum::kToneDecay));
	LONGS_EQUAL(hosted::Drum::kPreset[0].pots[hosted::Drum::kToneDecay], engine.param(hosted::Drum::kToneDecay));
	const char* names[8] = {"PITCH", "DROP", "DROPTIME", "T DECAY", "N FILTER", "N DECAY", "MIX", "DRIVE"};
	for (int32_t control = 0; control < 8; control++) {
		STRCMP_EQUAL(names[control], slot->controlInfo(control).name);
	}
}

namespace {
std::string settingText(const hosted::Slot& slot, int32_t page, int32_t place, int32_t value) {
	char text[16];
	slot.settingText(page, place, value, text);
	return text;
}
struct Place {
	int32_t page, place;
};
// Where a param is on the settings' pages
Place placeOf(int32_t param) {
	constexpr int32_t kOn[2][8] = {
	    {hosted::Drum::kWave, hosted::Drum::kToneAttack, hosted::Drum::kVibratoRate, hosted::Drum::kVibratoDepth,
	     hosted::Drum::kFilterType, hosted::Drum::kFilterQ, hosted::Drum::kNoiseAttack, hosted::Drum::kClap},
	    {hosted::Drum::kFine, hosted::Drum::kClick, hosted::Drum::kEqFreq, hosted::Drum::kEqGain, hosted::Drum::kNoiseWidth,
	     hosted::Drum::kNoiseSlope, -1, hosted::Drum::kVolume}};
	for (int32_t page = 0; page < 2; page++) {
		for (int32_t place = 0; place < 8; place++) {
			if (kOn[page][place] == param) {
				return {page, place};
			}
		}
	}
	return {-1, -1};
}
} // namespace

// The settings' two pages as the design has them (docs/ux/push-device-page-2.md section 2): the tone on the left, the
// noise on the right, and what trims a drum on a page of its own under PITCH's and DRIVE's encoders
TEST(DrumHosted, theSettingsAreTwoPagesShapeAndTrim) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	LONGS_EQUAL(2, slot.settingPages());
	STRCMP_EQUAL("SHAPE", slot.settingPageName(0));
	STRCMP_EQUAL("TRIM", slot.settingPageName(1));
	STRCMP_EQUAL("", slot.settingPageName(2));
	const char* names[2][8] = {{"WAVE", "T ATTACK", "VIB RATE", "VIB DPTH", "FLT TYPE", "FLT RES", "N ATTACK", "CLAP"},
	                           {"FINE", "CLICK", "EQ FREQ", "EQ GAIN", "N WIDTH", "N SLOPE", "", "LEVEL"}};
	for (int32_t page = 0; page < 2; page++) {
		for (int32_t place = 0; place < 8; place++) {
			const hosted::SettingInfo about = slot.settingInfo(page, place);
			STRCMP_EQUAL(names[page][place], about.name);
			CHECK(std::strlen(about.name) <= 8);
			LONGS_EQUAL(about.name[0] != 0 ? (about.stepped ? (place == 0 ? 4 : 5) : 128) : 0, about.values);
		}
	}
	CHECK(slot.settingInfo(0, 0).stepped); // the wave
	CHECK(slot.settingInfo(0, 7).stepped); // the clap
	LONGS_EQUAL(64, slot.settingInfo(0, 4).center); // the filter's type: band
	LONGS_EQUAL(64, slot.settingInfo(1, 0).center); // no detuning
	LONGS_EQUAL(64, slot.settingInfo(1, 3).center); // no peak
	LONGS_EQUAL(-1, slot.settingInfo(0, 1).center);
	// past the pages and the places: nothing, and nothing set
	STRCMP_EQUAL("", slot.settingInfo(2, 0).name);
	STRCMP_EQUAL("", slot.settingInfo(0, 8).name);
	STRCMP_EQUAL("", slot.settingInfo(-1, 0).name);
	CHECK_FALSE(slot.setSetting(1, 6, 5));
	CHECK_FALSE(slot.setSetting(2, 0, 1));
}

// Any of the presets can be made from any other by hand: every param of the record is one of the eight live
// controls or one setting, and none is both
TEST(DrumHosted, everyParamIsALiveControlOrASetting) {
	for (int32_t param = 0; param < hosted::Drum::kParamCount; param++) {
		int32_t live = 0;
		for (int32_t control : hosted::Drum::kLiveControls) {
			live += control == param;
		}
		LONGS_EQUAL(1, live + (placeOf(param).page >= 0));
	}
	// and by the settings' own road: a KICK's settings set to a COWBELL's are a COWBELL's in the record
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	const auto& cowbell = hosted::Drum::kPreset[14];
	STRCMP_EQUAL("COWBELL", cowbell.name);
	for (int32_t param = hosted::Drum::kWave; param < hosted::Drum::kParamCount; param++) {
		const Place at = placeOf(param);
		slot.setSetting(at.page, at.place, cowbell.pots[param]);
		LONGS_EQUAL(cowbell.pots[param], slot.setting(at.page, at.place));
		LONGS_EQUAL(cowbell.pots[param], slot->param(param));
	}
	for (int32_t control = 0; control < 8; control++) { // the live eight are the KICK's still
		LONGS_EQUAL(hosted::Drum::kPreset[0].pots[control], slot->param(control));
	}
}

// A setting is the record's value: every value of each can be set and read, one out of range is clamped, the saved
// text has it, and the sound as loaded is remembered beside it
TEST(DrumHosted, aSettingIsTheRecordsAndTheLoadedSoundIsKept) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	for (int32_t param = hosted::Drum::kWave; param < hosted::Drum::kParamCount; param++) {
		const Place at = placeOf(param);
		const int32_t loaded = slot.setting(at.page, at.place);
		LONGS_EQUAL(hosted::Drum::kPreset[0].pots[param], loaded);
		LONGS_EQUAL(loaded, slot.loadedSetting(at.page, at.place));
		const int32_t values = slot.settingInfo(at.page, at.place).values;
		LONGS_EQUAL(hosted::Drum::paramMax(param) + 1, values);
		for (int32_t value = 0; value < values; value++) {
			const bool changes = value != slot.setting(at.page, at.place); // asked before it is set
			LONGS_EQUAL(changes, slot.setSetting(at.page, at.place, value));
			LONGS_EQUAL(value, slot.setting(at.page, at.place));
			CHECK(!settingText(slot, at.page, at.place, value).empty());
			CHECK(settingText(slot, at.page, at.place, value).size() <= 15);
		}
		slot.setSetting(at.page, at.place, 1000);
		LONGS_EQUAL(values - 1, slot.setting(at.page, at.place));
		slot.setSetting(at.page, at.place, -3);
		LONGS_EQUAL(0, slot.setting(at.page, at.place));
		LONGS_EQUAL(loaded, slot.loadedSetting(at.page, at.place)); // what was loaded stays what was loaded
	}
	// saved and loaded into another slot: there the edited sound is the loaded one
	slot.setSetting(0, 0, 2);
	slot.setSetting(1, 7, 77);
	char text[hosted::Slot::kMaxRecordText];
	CHECK(slot.recordText(text) != 0);
	hosted::Slot other;
	other.set(hosted::Kind::DRUM);
	CHECK(other.loadRecordText(text));
	LONGS_EQUAL(2, other.setting(0, 0));
	LONGS_EQUAL(2, other.loadedSetting(0, 0));
	LONGS_EQUAL(77, other.loadedSetting(1, 7));
	LONGS_EQUAL(96, slot.loadedSetting(1, 7));
}

// What each setting reads as (docs/ux/push-device-page-2.md section 4)
TEST(DrumHosted, theSettingsTexts) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	STRCMP_EQUAL("SINE", settingText(slot, 0, 0, 0).c_str());
	STRCMP_EQUAL("TRI", settingText(slot, 0, 0, 1).c_str());
	STRCMP_EQUAL("SAW", settingText(slot, 0, 0, 2).c_str());
	STRCMP_EQUAL("SQUARE", settingText(slot, 0, 0, 3).c_str());
	for (int32_t place : {1, 6}) { // the attacks: 0.5 ms and eight octaves
		STRCMP_EQUAL("OFF", settingText(slot, 0, place, 0).c_str());
		STRCMP_EQUAL("0.5 ms", settingText(slot, 0, place, 1).c_str());
		STRCMP_EQUAL("1.9 ms", settingText(slot, 0, place, 30).c_str());
		STRCMP_EQUAL("128 ms", settingText(slot, 0, place, 127).c_str());
	}
	STRCMP_EQUAL("1.0 Hz", settingText(slot, 0, 2, 0).c_str());
	STRCMP_EQUAL("36 Hz", settingText(slot, 0, 2, 60).c_str());
	STRCMP_EQUAL("2.02 kHz", settingText(slot, 0, 2, 127).c_str());
	STRCMP_EQUAL("OFF", settingText(slot, 0, 3, 0).c_str());
	STRCMP_EQUAL("0.1 st", settingText(slot, 0, 3, 1).c_str());
	STRCMP_EQUAL("12.7 st", settingText(slot, 0, 3, 127).c_str());
	// the filter's type, as the hit mixes its three outputs: two parts that are 100 together
	STRCMP_EQUAL("LOW", settingText(slot, 0, 4, 0).c_str());
	STRCMP_EQUAL("BAND", settingText(slot, 0, 4, 64).c_str());
	STRCMP_EQUAL("HIGH", settingText(slot, 0, 4, 127).c_str());
	STRCMP_EQUAL("LOW:98 BAND:2", settingText(slot, 0, 4, 1).c_str());
	STRCMP_EQUAL("LOW:37 BAND:63", settingText(slot, 0, 4, 40).c_str());
	STRCMP_EQUAL("LOW:1 BAND:99", settingText(slot, 0, 4, 63).c_str());
	STRCMP_EQUAL("BAND:98 HIGH:2", settingText(slot, 0, 4, 65).c_str());
	STRCMP_EQUAL("BAND:39 HIGH:61", settingText(slot, 0, 4, 102).c_str());
	STRCMP_EQUAL("BAND:2 HIGH:98", settingText(slot, 0, 4, 126).c_str());
	STRCMP_EQUAL("0.5 Q", settingText(slot, 0, 5, 0).c_str());
	STRCMP_EQUAL("11.3 Q", settingText(slot, 0, 5, 127).c_str());
	STRCMP_EQUAL("OFF", settingText(slot, 0, 7, 0).c_str());
	STRCMP_EQUAL("1 BURST", settingText(slot, 0, 7, 1).c_str());
	STRCMP_EQUAL("4 BURSTS", settingText(slot, 0, 7, 4).c_str());
	STRCMP_EQUAL("-50 ct", settingText(slot, 1, 0, 0).c_str());
	STRCMP_EQUAL("0 ct", settingText(slot, 1, 0, 64).c_str());
	STRCMP_EQUAL("+12 ct", settingText(slot, 1, 0, 80).c_str());
	STRCMP_EQUAL("+49 ct", settingText(slot, 1, 0, 127).c_str());
	STRCMP_EQUAL("0", settingText(slot, 1, 7, 0).c_str());
	STRCMP_EQUAL("127", settingText(slot, 1, 7, 127).c_str());
	STRCMP_EQUAL("OFF", settingText(slot, 1, 1, 0).c_str());
	STRCMP_EQUAL("1 %", settingText(slot, 1, 1, 1).c_str());
	STRCMP_EQUAL("63 %", settingText(slot, 1, 1, 80).c_str());
	STRCMP_EQUAL("100 %", settingText(slot, 1, 1, 127).c_str());
	STRCMP_EQUAL("41 Hz", settingText(slot, 1, 2, 0).c_str()); // as N FILTER has it
	STRCMP_EQUAL("16.7 kHz", settingText(slot, 1, 2, 127).c_str());
	STRCMP_EQUAL("-15 dB", settingText(slot, 1, 3, 0).c_str());
	STRCMP_EQUAL("-15 dB", settingText(slot, 1, 3, 1).c_str());
	STRCMP_EQUAL("+9.8 dB", settingText(slot, 1, 3, 105).c_str());
	STRCMP_EQUAL("+10 dB", settingText(slot, 1, 3, 106).c_str());
	STRCMP_EQUAL("-0.2 dB", settingText(slot, 1, 3, 63).c_str());
	STRCMP_EQUAL("0 dB", settingText(slot, 1, 3, 64).c_str());
	STRCMP_EQUAL("+15 dB", settingText(slot, 1, 3, 127).c_str());
	STRCMP_EQUAL("MONO", settingText(slot, 1, 4, 0).c_str());
	STRCMP_EQUAL("1 %", settingText(slot, 1, 4, 1).c_str());
	STRCMP_EQUAL("100 %", settingText(slot, 1, 4, 127).c_str());
	STRCMP_EQUAL("CURVE", settingText(slot, 1, 5, 0).c_str());
	STRCMP_EQUAL("50 %", settingText(slot, 1, 5, 64).c_str());
	STRCMP_EQUAL("LINE", settingText(slot, 1, 5, 127).c_str());
	STRCMP_EQUAL("", settingText(slot, 1, 6, 5).c_str());
}

// A setting, or a control, that changes nothing at the next hit says why: the first reason that holds
TEST(DrumHosted, anIdleSettingOrControlSaysWhy) {
	hosted::Slot slot;
	slot.set(hosted::Kind::DRUM);
	auto& engine = *static_cast<hosted::Drum*>(slot.get());
	const auto idle = [&](int32_t param) -> std::string {
		const Place at = placeOf(param);
		const char* why = slot.settingIdle(at.page, at.place);
		return why != nullptr ? why : "-";
	};
	// a KICK: tone and noise, no vibrato
	for (int32_t param = hosted::Drum::kWave; param < hosted::Drum::kParamCount; param++) {
		STRCMP_EQUAL(param == hosted::Drum::kVibratoRate ? "NO DEPTH" : (param == hosted::Drum::kEqFreq ? "NO GAIN" : "-"),
		             idle(param).c_str());
	}
	engine.setParam(hosted::Drum::kEqGain, 80);
	STRCMP_EQUAL("-", idle(hosted::Drum::kEqFreq).c_str());
	engine.setParam(hosted::Drum::kVibratoDepth, 1);
	STRCMP_EQUAL("-", idle(hosted::Drum::kVibratoRate).c_str());
	for (int32_t control = 0; control < 8; control++) {
		STRCMP_EQUAL("", slot.controlIdleWhy(control));
		CHECK_FALSE(slot.controlIdle(control));
	}
	engine.setParam(hosted::Drum::kDrop, 0);
	STRCMP_EQUAL("NO DROP", slot.controlIdleWhy(2));
	CHECK(slot.controlIdle(2));
	engine.setParam(hosted::Drum::kMix, 127); // all noise: the tone's are idle, the noise's not
	for (int32_t param : {hosted::Drum::kWave, hosted::Drum::kFine, hosted::Drum::kToneAttack, hosted::Drum::kVibratoRate,
	                      hosted::Drum::kVibratoDepth}) {
		STRCMP_EQUAL("MIX NOISE", idle(param).c_str());
	}
	for (int32_t param : {hosted::Drum::kFilterType, hosted::Drum::kFilterQ, hosted::Drum::kNoiseAttack,
	                      hosted::Drum::kClap, hosted::Drum::kVolume, hosted::Drum::kNoiseSlope, hosted::Drum::kNoiseWidth}) {
		STRCMP_EQUAL("-", idle(param).c_str());
	}
	for (int32_t control = 0; control < 4; control++) {
		STRCMP_EQUAL("MIX NOISE", slot.controlIdleWhy(control));
	}
	STRCMP_EQUAL("", slot.controlIdleWhy(4));
	engine.setParam(hosted::Drum::kMix, 0); // all tone
	for (int32_t param : {hosted::Drum::kFilterType, hosted::Drum::kFilterQ, hosted::Drum::kNoiseAttack,
	                      hosted::Drum::kClap, hosted::Drum::kNoiseSlope, hosted::Drum::kNoiseWidth}) {
		STRCMP_EQUAL("MIX TONE", idle(param).c_str());
	}
	STRCMP_EQUAL("-", idle(hosted::Drum::kWave).c_str());
	STRCMP_EQUAL("-", idle(hosted::Drum::kVolume).c_str());
	STRCMP_EQUAL("MIX TONE", slot.controlIdleWhy(4));
	STRCMP_EQUAL("MIX TONE", slot.controlIdleWhy(5));
	// a live control on MIX counts, as it is what plays
	int32_t positions[hosted::Engine::kControls];
	for (int32_t& position : positions) {
		position = hosted::Slot::kUnset;
	}
	positions[6] = 0x7FFFFFFF;
	slot.applyControls(positions);
	STRCMP_EQUAL("MIX NOISE", idle(hosted::Drum::kWave).c_str());
}

// An engine without settings has no pages: the Device page stays as it is for it
TEST(DrumHosted, theOtherEnginesHaveNoSettings) {
	for (hosted::Kind kind : {hosted::Kind::FM1_8P, hosted::Kind::BASS_303, hosted::Kind::MINI}) {
		hosted::Slot slot;
		slot.set(kind);
		CHECK(bool(slot));
		LONGS_EQUAL(0, slot.settingPages());
		STRCMP_EQUAL("", slot.settingPageName(0));
		STRCMP_EQUAL("", slot.settingInfo(0, 0).name);
		CHECK_FALSE(slot.setSetting(0, 0, 1));
		CHECK(slot.settingIdle(0, 0) == nullptr);
		for (int32_t control = 0; control < 8; control++) {
			STRCMP_EQUAL("", slot.controlIdleWhy(control));
		}
	}
	hosted::Slot empty;
	LONGS_EQUAL(0, empty.settingPages());
	CHECK_FALSE(empty.setSetting(0, 0, 1));
}

// The pages are the engine's to say: one with eighteen settings on three pages (settings_test_engine.h) is taken as
// it says, each page by its name, and a host shows at most Engine::kSettingPages of them
TEST(DrumHosted, anEngineOfEighteenSettingsHasThreePagesOfItsOwn) {
	hosted::Slot slot;
	auto* engine = new hosted::SettingsTestEngine();
	slot.adoptForTest(engine);
	CHECK(bool(slot));
	LONGS_EQUAL(3, slot.settingPages());
	STRCMP_EQUAL("TONE", slot.settingPageName(0));
	STRCMP_EQUAL("NOISE", slot.settingPageName(1));
	STRCMP_EQUAL("TRIM", slot.settingPageName(2));
	int32_t settings = 0;
	for (int32_t page = 0; page < 3; page++) {
		for (int32_t place = 0; place < 8; place++) {
			const hosted::SettingInfo about = slot.settingInfo(page, place);
			if (about.name[0] == 0) {
				CHECK_FALSE(slot.setSetting(page, place, 1));
				continue;
			}
			settings++;
			const int32_t loaded = slot.setting(page, place);
			LONGS_EQUAL(loaded, slot.loadedSetting(page, place));
			const int32_t other = loaded == 0 ? 1 : loaded - 1;
			CHECK(slot.setSetting(page, place, other));
			LONGS_EQUAL(other, slot.setting(page, place));
			LONGS_EQUAL(loaded, slot.loadedSetting(page, place));
			char text[16];
			slot.settingText(page, place, other, text);
			STRCMP_EQUAL((std::to_string(page + 1) + "." + std::to_string(other)).c_str(), text);
		}
	}
	LONGS_EQUAL(18, settings);
	LONGS_EQUAL(64, slot.settingInfo(2, 0).center);
	CHECK(slot.settingInfo(1, 0).stepped);
	engine->says = 5; // more than a host has keys for: the first three
	LONGS_EQUAL(hosted::Engine::kSettingPages, slot.settingPages());
	STRCMP_EQUAL("", slot.settingInfo(3, 0).name);
}
