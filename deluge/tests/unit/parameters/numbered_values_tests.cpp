// The numbers a host outside DeluQ knows the synths' values by (deluge/hosted/numbered_values.h). A host stores automation by them,
// so the first tests hold each number to what it meant when it was released: a line there is never changed and never taken out, only
// added. If one of them fails, the list or the engine is wrong, not the test.
#include "CppUTest/TestHarness.h"
#include "bass303/open303_hosted.h"
#include "control_curves.h"
#include "drum/drum_hosted.h"
#include "fm18p_hosted.h"
#include "m24/m24_hosted.h"
#include "mini/mini_hosted.h"
#include "numbered_values.h"
#include "rxl/rxl_hosted.h"
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {
namespace numbered = hosted::numbered;
namespace curve = hosted::curve;
using hosted::Drum;
using hosted::Engine;
using hosted::Kind;
using hosted::M24;
using hosted::Mini;
using hosted::Open303;
using hosted::Rxl;
using numbered::Value;

struct Released {
	int32_t number;
	int32_t param; // the engine's own name for what it is
	int32_t min, max;
};
const Released kReleased[] = {
    {11000, FM_PARAM_AMP_ATTACK_MS, 0, 40000},
    {11001, FM_PARAM_AMP_DECAY_MS, 0, 32000},
    {11002, FM_PARAM_AMP_SUSTAIN, 0, 1000},
    {11003, FM_PARAM_AMP_RELEASE_MS, 0, 32000},
    {11004, FM_PARAM_BEND_RANGE, 0, 24},
    {11005, FM_PARAM_VOICE_MODE, 0, 1},
    {11006, FM_PARAM_UNISON_DETUNE_CENTS, 0, 100},
    {11007, FM_PARAM_OSC1_WAVE, 0, 4},
    {11008, FM_PARAM_OSC1_PULSE_WIDTH_PCT, 1, 99},
    {11009, FM_PARAM_OSC1_OCTAVE, -2, 2},
    {11010, FM_PARAM_OSC1_FINE_CENTS, -100, 100},
    {11011, FM_PARAM_OSC2_WAVE, 0, 4},
    {11012, FM_PARAM_OSC2_PULSE_WIDTH_PCT, 1, 99},
    {11013, FM_PARAM_OSC2_OCTAVE, -2, 2},
    {11014, FM_PARAM_OSC2_FINE_CENTS, -100, 100},
    {11015, FM_PARAM_OSC2_LEVEL, 0, 1000},
    {11016, FM_PARAM_CHORUS_MODE, 0, 3},
    {11017, FM_PARAM_LFO_WAVE, 0, 3},
    {11018, FM_PARAM_LFO_RATE_CENTIHZ, 1, 3000},
    {11019, FM_PARAM_LFO_DELAY_MS, 0, 5000},
    {11020, FM_PARAM_LFO_PITCH_CENTS, 0, 1200},
    {11021, FM_PARAM_AMP_VELOCITY, 0, 100},
    {11022, FM_PARAM_LFO_PW_PCT, 0, 49},
    {11023, FM_PARAM_OSC_SYNC, 0, 1},
    {11024, FM_PARAM_OSC_XMOD, 0, 1000},
    {11025, FM_PARAM_FILTER_CUTOFF_CENTS, 0, 14400},
    {11026, FM_PARAM_FILTER_RESONANCE, 0, 1000},
    {11027, FM_PARAM_FILTER_KEY_TRACK, 0, 1300},
    {11028, FM_PARAM_FILTER_ENV_ATTACK_MS, 0, 40000},
    {11029, FM_PARAM_FILTER_ENV_DECAY_MS, 0, 32000},
    {11030, FM_PARAM_FILTER_ENV_SUSTAIN, 0, 1000},
    {11031, FM_PARAM_FILTER_ENV_RELEASE_MS, 0, 32000},
    {11032, FM_PARAM_FILTER_ENV_AMOUNT_CENTS, -16400, 16400},
    {11033, FM_PARAM_HIGHPASS_STEP, 0, 4},
    {11034, FM_PARAM_OSC2_COARSE_SEMIS, -12, 12},
    {11035, FM_PARAM_OSC_MIX_ENV, -1000, 1000},
    {11036, FM_PARAM_OSC_MIX_ENV_SOURCE, 0, 1},
    {11037, FM_PARAM_FILTER_ENV_SOURCE, 0, 1},
    {11038, FM_PARAM_LFO_PITCH_OSC2_CENTS, -1, 1200},
    {11039, FM_PARAM_PITCH_ENV_OSC1_CENTS, -3200, 3200},
    {11040, FM_PARAM_PITCH_ENV_OSC2_CENTS, -3200, 3200},
    {11041, FM_PARAM_PITCH_ENV_SOURCE, 0, 1},
    {11042, FM_PARAM_PITCH_ENV_DYNA, 0, 3},
    {11043, FM_PARAM_OSC1_LEVEL, 0, 1000},
    {11044, FM_PARAM_OSC_RING, 0, 1},
    {11045, FM_PARAM_FILTER_ENV_DYNA, 0, 3},
    {11046, FM_PARAM_AMP_KEY_FOLLOW, 0, 1000},
    {11047, FM_PARAM_FILTER_ENV_KEY_FOLLOW, 0, 1000},
    {11048, FM_PARAM_AMP_DYNA, 0, 3},
    {11049, FM_PARAM_OSC_MIX_ENV_DYNA, 0, 3},
    {11050, FM_PARAM_AMP_LEVEL, 0, 1000},
    {11051, FM_PARAM_SETTING_GLIDE, 0, 1},
    {11052, FM_PARAM_AMP_GATE, 0, 1},
    {11053, FM_PARAM_WHEEL_PITCH_CENTS, 0, 1200},
    {11054, FM_PARAM_WHEEL_PW_PCT, 0, 49},
    {11055, FM_PARAM_OSC1_COARSE_SEMIS, -12, 12},
    {11056, FM_PARAM_PORTAMENTO_MS, 0, 10000},
    {11057, FM_PARAM_LFO_CUTOFF_CENTS, 0, 5600},
    {11058, FM_PARAM_WHEEL_CUTOFF_CENTS, 0, 5600},

    {12000, Open303::kCutoff, 0, 127},
    {12001, Open303::kResonance, 0, 127},
    {12002, Open303::kEnvMod, 0, 127},
    {12003, Open303::kDecay, 0, 127},
    {12004, Open303::kAccent, 0, 127},
    {12005, Open303::kWave, 0, 1},
    {12006, Open303::kTune, 0, 127},
    {12007, Open303::kVolume, 0, 127},
    {12008, Open303::kDrive, 0, 127},
    {12009, Open303::kDriveType, 0, 2},
    {12010, Open303::kSlideTime, 0, 127},
    {12011, Open303::kAccentDecay, 0, 127},

    {13000, Mini::kCutoff, 0, 127},
    {13001, Mini::kEmphasis, 0, 127},
    {13002, Mini::kContour, 0, 127},
    {13003, Mini::kFilterAttack, 0, 127},
    {13004, Mini::kFilterDecay, 0, 127},
    {13005, Mini::kFilterSustain, 0, 127},
    {13006, Mini::kGlide, 0, 127},
    {13007, Mini::kDrive, 0, 127},
    {13008, Mini::kLoudAttack, 0, 127},
    {13009, Mini::kLoudDecay, 0, 127},
    {13010, Mini::kLoudSustain, 0, 127},
    {13011, Mini::kDecaySwitch, 0, 1},
    {13012, Mini::kRange1, 0, 5},
    {13013, Mini::kRange2, 0, 5},
    {13014, Mini::kRange3, 0, 5},
    {13015, Mini::kWave1, 0, 5},
    {13016, Mini::kWave2, 0, 5},
    {13017, Mini::kWave3, 0, 5},
    {13018, Mini::kLevel1, 0, 127},
    {13019, Mini::kLevel2, 0, 127},
    {13020, Mini::kLevel3, 0, 127},
    {13021, Mini::kNoise, 0, 127},
    {13022, Mini::kNoisePink, 0, 1},
    {13023, Mini::kSemi2, 0, 14},
    {13024, Mini::kSemi3, 0, 14},
    {13025, Mini::kFine2, 0, 127},
    {13026, Mini::kFine3, 0, 127},
    {13027, Mini::kKeyTrack, 0, 3},
    {13028, Mini::kVolume, 0, 127},

    {14000, Drum::kPitch, 0, 127},
    {14001, Drum::kDrop, 0, 127},
    {14002, Drum::kDropTime, 0, 127},
    {14003, Drum::kToneDecay, 0, 127},
    {14004, Drum::kNoiseFilter, 0, 127},
    {14005, Drum::kNoiseDecay, 0, 127},
    {14006, Drum::kMix, 0, 127},
    {14007, Drum::kDrive, 0, 127},
    {14008, Drum::kWave, 0, 3},
    {14009, Drum::kFine, 0, 127},
    {14010, Drum::kToneAttack, 0, 127},
    {14011, Drum::kFilterType, 0, 127},
    {14012, Drum::kFilterQ, 0, 127},
    {14013, Drum::kNoiseAttack, 0, 127},
    {14014, Drum::kClap, 0, 4},
    {14015, Drum::kVibratoRate, 0, 127},
    {14016, Drum::kVibratoDepth, 0, 127},
    {14017, Drum::kVolume, 0, 127},
    {14018, Drum::kClick, 0, 127},
    {14019, Drum::kNoiseSlope, 0, 127},
    {14020, Drum::kEqFreq, 0, 127},
    {14021, Drum::kEqGain, 0, 127},
    {14022, Drum::kNoiseWidth, 0, 127},

    {15000, Rxl::kPitch, 0, 127},
    {15001, Rxl::kSweep, 0, 127},
    {15002, Rxl::kSweepTime, 0, 127},
    {15003, Rxl::kDecay, 0, 127},
    {15004, Rxl::kCutoff, 0, 127},
    {15005, Rxl::kColor, 0, 127},
    {15006, Rxl::kAmount, 0, 127},
    {15007, Rxl::kClick, 0, 127},
    {15008, Rxl::kDrive, 0, 127},
    {15009, Rxl::kType, 0, 3},
    {15010, Rxl::kWave, 0, 4},
    {15011, Rxl::kWave2, 0, 4},
    {15012, Rxl::kWave3, 0, 4},
    {15013, Rxl::kMixed, 0, 1},
    {15014, Rxl::kAttack, 0, 127},
    {15015, Rxl::kSlope, 0, 127},
    {15016, Rxl::kSweepSlope, 0, 127},
    {15017, Rxl::kFilterType, 0, 6},
    {15018, Rxl::kResonance, 0, 127},
    {15019, Rxl::kFilterDrive, 0, 127},
    {15020, Rxl::kClickType, 0, 4},
    {15021, Rxl::kClickPitch, 0, 127},
    {15022, Rxl::kRepeat, 0, 7},
    {15023, Rxl::kRepeatTime, 0, 127},
    {15024, Rxl::kFine, 0, 127},
    {15025, Rxl::kLevel, 0, 127},

    {16000, M24::kModel, 1, 63},
    {16001, M24::kKnob2, 0, 1000},
    {16002, M24::kKnob3, 0, 1000},
    {16003, M24::kKnob4, 0, 1000},
    {16004, M24::kEnv, 0, 1000},
    {16005, M24::kDecay, 0, 1000},
    {16006, M24::kSustain, 0, 1000},
    {16007, M24::kSecond, 0, 1000},
    {16008, M24::kAttack, 0, 127},
    {16009, M24::kRelease, 0, 127},
    {16010, M24::kDarken, 0, 100},
    {16011, M24::kVelTone, 0, 100},
    {16012, M24::kVoices, 0, 7},
    {16013, M24::kGlide, 0, 127},
    {16014, M24::kFine, 0, 127},
    {16015, M24::kLevel, 0, 127},
};

int32_t middle(const Value& value) {
	return value.min + (value.max - value.min) / 2;
}
std::string recordOf(const hosted::Slot& slot) {
	char text[hosted::Slot::kMaxRecordText];
	CHECK(slot.recordText(text) != 0);
	return text;
}
std::string name(const Value& value) {
	return std::to_string(value.number) + " " + value.name;
}
// Up to `most` values of a range, both ends among them
std::vector<int32_t> spread(const Value& value, int32_t most) {
	std::vector<int32_t> out;
	const int32_t steps = value.max - value.min;
	const int32_t parts = steps < most - 1 ? steps : most - 1;
	for (int32_t i = 0; i <= parts; i++) {
		out.push_back(value.min + static_cast<int32_t>(static_cast<int64_t>(steps) * i / parts));
	}
	return out;
}
std::vector<int32_t> played(Engine& engine) {
	std::vector<int32_t> out(2 * 768, 0);
	engine.noteOn(60, 100);
	engine.renderAdd(out.data(), out.size() / 2);
	return out;
}
} // namespace

TEST_GROUP(NumberedValues){};

// Red here: a released number is gone, stands for another thing, or has another range
TEST(NumberedValues, aReleasedNumberKeepsItsMeaningAndItsRange) {
	for (const Released& was : kReleased) {
		const Value* const value = numbered::find(was.number);
		CHECK_TEXT(value != nullptr, std::to_string(was.number).c_str());
		LONGS_EQUAL_TEXT(was.param, was.number - numbered::firstOf(numbered::kindOf(was.number)), name(*value).c_str());
		LONGS_EQUAL_TEXT(was.min, value->min, name(*value).c_str());
		LONGS_EQUAL_TEXT(was.max, value->max, name(*value).c_str());
	}
	LONGS_EQUAL(11000, numbered::firstOf(Kind::FM1_8P));
	LONGS_EQUAL(12000, numbered::firstOf(Kind::BASS_303));
	LONGS_EQUAL(13000, numbered::firstOf(Kind::MINI));
	LONGS_EQUAL(14000, numbered::firstOf(Kind::DRUM));
	LONGS_EQUAL(15000, numbered::firstOf(Kind::RXL));
	LONGS_EQUAL(16000, numbered::firstOf(Kind::M24));
	LONGS_EQUAL(10001, numbered::numberOfKnob(0));
	LONGS_EQUAL(10008, numbered::numberOfKnob(7));
}

// Red here: a number used twice, one in another's range, or a value of the list that isn't among the released above (add its line)
TEST(NumberedValues, everyNumberIsUsedOnceAndIsAmongTheReleased) {
	std::set<int32_t> released;
	for (const Released& was : kReleased) {
		CHECK_TEXT(released.insert(was.number).second, std::to_string(was.number).c_str());
	}
	std::set<int32_t> seen;
	std::set<uint32_t> ids;
	for (int32_t control = 0; control < Engine::kControls; control++) {
		CHECK(seen.insert(numbered::numberOfKnob(control)).second);
		CHECK(ids.insert(numbered::vst3Id(numbered::numberOfKnob(control))).second);
		CHECK(numbered::kindOf(numbered::numberOfKnob(control)) == Kind::NONE);
	}
	for (const hosted::EngineInfo& engine : hosted::kEngines) {
		CHECK_TEXT(!numbered::valuesOf(engine.kind).empty(), engine.menuName);
		for (const Value& value : numbered::valuesOf(engine.kind)) {
			CHECK_TEXT(seen.insert(value.number).second, name(value).c_str());
			CHECK_TEXT(ids.insert(numbered::vst3Id(value.number)).second, name(value).c_str());
			CHECK_TEXT(numbered::kindOf(value.number) == engine.kind, name(value).c_str());
			CHECK_TEXT(released.count(value.number) == 1, name(value).c_str());
		}
	}
	LONGS_EQUAL(released.size() + Engine::kControls, seen.size());
}

// What a JUCE plugin gives a VST3 host for the IDs "10001" and "16015" (Java's hash of the text, worked out apart from this code)
TEST(NumberedValues, theNumberAVst3HostHasIsTheHashOfTheDigits) {
	UNSIGNED_LONGS_EQUAL(46730162, numbered::vst3Id(10001));
	UNSIGNED_LONGS_EQUAL(46730169, numbered::vst3Id(10008));
	UNSIGNED_LONGS_EQUAL(46908943, numbered::vst3Id(16015));
}

TEST(NumberedValues, everyParamOfEveryRecordIsInTheListWithTheEnginesOwnRange) {
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		hosted::Slot slot;
		slot.set(info.kind);
		for (int32_t param = 0; param < slot->paramCount(); param++) {
			const Value* const value = numbered::find(numbered::firstOf(info.kind) + param);
			if (info.kind == Kind::M24 && param == M24::kByHand) {
				CHECK(value == nullptr);
				continue;
			}
			CHECK_TEXT(value != nullptr, (std::string(info.menuName) + " " + std::to_string(param)).c_str());
			slot->setParam(param, -1000000);
			LONGS_EQUAL_TEXT(value->min, slot->param(param), name(*value).c_str());
			slot->setParam(param, 1000000);
			LONGS_EQUAL_TEXT(value->max, slot->param(param), name(*value).c_str());
		}
	}
}

TEST(NumberedValues, everyValueIsReadBackAtItsLowestMiddleAndHighestAndAfterSaving) {
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		const std::span<const Value> values = numbered::valuesOf(info.kind);
		for (const Value& value : values) {
			for (const int32_t to : {value.min, middle(value), value.max}) {
				hosted::Slot slot;
				slot.set(info.kind);
				std::vector<int32_t> before;
				for (const Value& other : values) {
					before.push_back(numbered::read(*slot.get(), other));
				}
				numbered::write(*slot.get(), value, to);
				LONGS_EQUAL_TEXT(to, numbered::read(*slot.get(), value), name(value).c_str());
				hosted::Slot loaded;
				loaded.set(info.kind);
				CHECK(loaded.loadRecordText(recordOf(slot).c_str()));
				LONGS_EQUAL_TEXT(to, numbered::read(*loaded.get(), value), name(value).c_str());
				if (value.unit == numbered::Unit::MODEL) {
					continue; // a model this build can't play is heard, and its settings read, as another
				}
				for (size_t i = 0; i < values.size(); i++) { // and nothing else moved
					if (values[i].number != value.number) {
						LONGS_EQUAL_TEXT(before[i], numbered::read(*loaded.get(), values[i]), name(value).c_str());
					}
				}
			}
		}
	}
}

TEST(NumberedValues, allValuesOfASoundAtOnceSurviveSaving) {
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		for (const int32_t end : {0, 1}) {
			hosted::Slot slot;
			slot.set(info.kind);
			const auto wanted = [&](const Value& value) {
				return value.unit == numbered::Unit::MODEL ? (end == 0 ? 1 : 24) : (end == 0 ? value.min : value.max);
			};
			for (const Value& value : numbered::valuesOf(info.kind)) {
				numbered::write(*slot.get(), value, wanted(value));
			}
			hosted::Slot loaded;
			loaded.set(info.kind);
			CHECK(loaded.loadRecordText(recordOf(slot).c_str()));
			for (const Value& value : numbered::valuesOf(info.kind)) {
				LONGS_EQUAL_TEXT(wanted(value), numbered::read(*loaded.get(), value), name(value).c_str());
			}
		}
	}
}

// With another model on top of the record's, a setting set by its number is one set by hand: it is what plays, and is kept
TEST(NumberedValues, aSettingOfM24SetUnderAnotherModelIsKept) {
	hosted::Slot slot;
	slot.set(Kind::M24);
	slot->setControl(M24::kModel, M24::positionOfNumber(14));
	const Value& attack = *numbered::find(16008);
	numbered::write(*slot.get(), attack, 77);
	LONGS_EQUAL(77, numbered::read(*slot.get(), attack));
	hosted::Slot loaded;
	loaded.set(Kind::M24);
	CHECK(loaded.loadRecordText(recordOf(slot).c_str()));
	loaded->setControl(M24::kModel, M24::positionOfNumber(14));
	LONGS_EQUAL(77, numbered::read(*loaded.get(), attack));
}

TEST(NumberedValues, theListSaysWhatTheEnginesPagesSay) {
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		hosted::Slot slot;
		slot.set(info.kind);
		std::set<std::string> names;
		std::set<int> onPages;
		for (const Value& value : numbered::valuesOf(info.kind)) {
			CHECK_TEXT(names.insert(value.name).second, name(value).c_str());
			CHECK_TEXT(std::strlen(value.name) <= 24 && value.group[0] != 0, name(value).c_str());
			CHECK_TEXT((value.unit == numbered::Unit::CHOICE) == !value.choices.empty(), name(value).c_str());
			if (!value.choices.empty()) {
				LONGS_EQUAL_TEXT(value.max - value.min + 1, value.choices.size(), name(value).c_str());
			}
			if (value.setting < 0) {
				continue;
			}
			onPages.insert(value.setting);
			const int32_t page = value.setting / Engine::kSettingsAPage;
			const int32_t place = value.setting % Engine::kSettingsAPage;
			const hosted::SettingInfo setting = slot->settingInfo(page, place);
			LONGS_EQUAL_TEXT(value.max + 1, setting.values, name(value).c_str());
			LONGS_EQUAL_TEXT(value.center, setting.center, name(value).c_str());
			for (size_t i = 0; i < value.choices.size(); i++) {
				char text[16];
				slot->settingText(page, place, static_cast<int32_t>(i), text);
				STRCMP_EQUAL(text, value.choices[i]);
			}
			// the same thing: set by its param, it is what the page shows
			slot->setParam(value.number - numbered::firstOf(info.kind), value.min);
			LONGS_EQUAL_TEXT(value.min, slot->setting(page, place), name(value).c_str());
			slot->setParam(value.number - numbered::firstOf(info.kind), value.max);
			LONGS_EQUAL_TEXT(value.max, slot->setting(page, place), name(value).c_str());
		}
		for (int32_t page = 0; page < slot->settingPages(); page++) {
			for (int32_t place = 0; place < Engine::kSettingsAPage; place++) {
				CHECK((slot->settingInfo(page, place).name[0] != 0) == (onPages.count(page * Engine::kSettingsAPage + place) == 1));
			}
		}
	}
}

// ---- the eight knobs ----

// The names and the order of the Push's Device page, for the first sound of each synth (the RXL's is a TONE with FM, the M24's
// the model FILTER)
TEST(NumberedValues, theEightKnobsAreThePushs) {
	const struct {
		Kind kind;
		const char* names[Engine::kControls];
	} kPush[] = {
	    {Kind::FM1_8P, {"CUTOFF", "RES", "ENV AMT", "ATTACK", "DECAY", "RELEASE", "OSC MIX", "CHORUS"}},
	    {Kind::BASS_303, {"CUTOFF", "RES", "ENV MOD", "DECAY", "ACCENT", "DRIVE", "SLIDE", "WAVE"}},
	    {Kind::MINI, {"CUTOFF", "EMPHASIS", "CONTOUR", "ATTACK", "DECAY", "SUSTAIN", "GLIDE", "DRIVE"}},
	    {Kind::DRUM, {"PITCH", "DROP", "DROPTIME", "T DECAY", "N FILTER", "N DECAY", "MIX", "DRIVE"}},
	    {Kind::RXL, {"PITCH", "SWEEP", "SWP TIME", "DECAY", "FILTER", "FM PITCH", "FM", "CLICK"}},
	    {Kind::M24, {"MODEL", "RES", "CUTOFF", "WAVE", "ENV AMT", "DECAY", "SUSTAIN", "HIGHS"}},
	};
	for (const auto& synth : kPush) {
		hosted::Slot slot;
		slot.set(synth.kind);
		for (int32_t control = 0; control < Engine::kControls; control++) {
			STRCMP_EQUAL(synth.names[control], slot->controlInfo(control).name);
		}
	}
}

// A value of the list that says it lies under a knob moves that knob's place and no other's, and every knob has one
TEST(NumberedValues, aKnobLiesOnTheValuesTheListSays) {
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		std::set<int> knobs;
		for (const Value& value : numbered::valuesOf(info.kind)) {
			if (value.unit == numbered::Unit::MODEL) {
				knobs.insert(value.knob); // a model moves the others too
				continue;
			}
			hosted::Slot slot;
			slot.set(info.kind);
			numbered::write(*slot.get(), value, value.min);
			int32_t low[Engine::kControls];
			for (int32_t control = 0; control < Engine::kControls; control++) {
				low[control] = slot->patchPosition(control);
			}
			numbered::write(*slot.get(), value, value.max);
			for (int32_t control = 0; control < Engine::kControls; control++) {
				CHECK_TEXT((slot->patchPosition(control) != low[control]) == (control == value.knob), name(value).c_str());
			}
			if (value.knob >= 0) {
				knobs.insert(value.knob);
			}
		}
		LONGS_EQUAL_TEXT(Engine::kControls, knobs.size(), info.menuName);
	}
}

// Where a knob stands for a value is part of what its number means: automation holds places, not values. Red here: a curve, a range or
// a number of choices under a knob has changed, and every set with automation on it would sound different.
// (The hashes were worked out from the curves' definitions by another program.)
TEST(NumberedValues, whereAKnobStandsForAValueNeverChanges) {
	const struct {
		Kind kind;
		uint32_t hash;
	} kPlaces[] = {
	    {Kind::FM1_8P, 0xbc8abb9f}, {Kind::BASS_303, 0x70cb8b4d}, {Kind::MINI, 0xebac3405}, {Kind::DRUM, 0xebac3405},
	    {Kind::RXL, 0xebac3405}, {Kind::M24, 0xe359d902},
	};
	for (const auto& synth : kPlaces) {
		uint32_t hash = 2166136261u;
		for (const Value& value : numbered::valuesOf(synth.kind)) {
			if (value.knob < 0) {
				continue;
			}
			hosted::Slot slot;
			slot.set(synth.kind);
			if (synth.kind == Kind::FM1_8P) { // OSC MIX stands where the two levels put it: against the other at its most
				slot->setParam(FM_PARAM_OSC1_LEVEL, 1000);
				slot->setParam(FM_PARAM_OSC2_LEVEL, 1000);
			}
			for (const int32_t to : spread(value, 257)) {
				numbered::write(*slot.get(), value, to);
				auto place = static_cast<uint32_t>(slot->patchPosition(value.knob));
				for (int byte = 0; byte < 4; byte++, place >>= 8) {
					hash = (hash ^ (place & 0xFF)) * 16777619u;
				}
			}
		}
		UNSIGNED_LONGS_EQUAL_TEXT(synth.hash, hash, hosted::infoOf(synth.kind)->menuName);
	}
}

// A host has a knob as a float from 0 to 1. The place of any value a record can have must come back from it as that value.
TEST(NumberedValues, everyValueComesBackFromTheHostsFloat) {
	const auto back = [](int32_t position) { return numbered::positionOf(numbered::hostValueOf(position)); };
	for (const int32_t top : {127, 1000, 14400, 32800}) {
		for (int32_t value = 0; value <= top; value++) {
			LONGS_EQUAL(value, curve::linear(back(curve::linearPosition(value, 0, top)), 0, top));
		}
	}
	for (int32_t ms = 0; ms <= 40000; ms++) {
		LONGS_EQUAL(ms, curve::table(back(curve::tablePosition(ms, curve::kAttackMs)), curve::kAttackMs));
	}
	for (int32_t ms = 0; ms <= 32000; ms++) {
		LONGS_EQUAL(ms, curve::table(back(curve::tablePosition(ms, curve::kDecayMs)), curve::kDecayMs));
	}
	for (const int32_t choices : {2, 4, 64}) {
		for (int32_t value = 0; value < choices; value++) {
			LONGS_EQUAL(value, curve::choice(back(curve::choicePosition(value, choices)), choices));
		}
	}
	for (int32_t level = 0; level <= 1000; level++) {
		for (const curve::Pair pair : {curve::Pair{1000, level}, curve::Pair{level, 1000}}) {
			const curve::Pair got = curve::balance(back(curve::balancePosition(pair)), 1000);
			LONGS_EQUAL(pair.first, got.first);
			LONGS_EQUAL(pair.second, got.second);
		}
	}
	LONGS_EQUAL(INT32_MIN, numbered::positionOf(0.0f));
	LONGS_EQUAL(INT32_MAX, numbered::positionOf(1.0f));
	LONGS_EQUAL(0, numbered::positionOf(0.5f));
	LONGS_EQUAL(INT32_MIN, numbered::positionOf(-1.0f));
	LONGS_EQUAL(INT32_MIN, numbered::positionOf(__builtin_nanf("")));
	LONGS_EQUAL(INT32_MAX, numbered::positionOf(2.0f));
	CHECK(numbered::hostValueOf(INT32_MIN) == 0.0f);
	CHECK(numbered::hostValueOf(INT32_MAX) == 1.0f);
	CHECK(numbered::positionOf(numbered::hostValueOf(hosted::Slot::kUnset)) != hosted::Slot::kUnset);
}

// And in the engines: a preset with a value, and another sound with the knob where a host has it for that preset, make the same samples
TEST(NumberedValues, aKnobAtThePresetsPlaceSoundsAsThePreset) {
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		for (const Value& value : numbered::valuesOf(info.kind)) {
			if (value.knob < 0 || value.unit == numbered::Unit::MODEL || (info.kind == Kind::FM1_8P && value.knob == 6)) {
				continue; // a model brings its own homes; OSC MIX fades between the record's own two levels
			}
			for (const int32_t to : spread(value, 5)) {
				hosted::Slot preset;
				preset.set(info.kind);
				numbered::write(*preset.get(), value, to);
				hosted::Slot turned;
				turned.set(info.kind);
				const float host = numbered::hostValueOf(preset->patchPosition(value.knob));
				turned->setControl(value.knob, numbered::positionOf(host));
				CHECK_TEXT(played(*preset.get()) == played(*turned.get()), name(value).c_str());
			}
		}
	}
}

TEST(NumberedValues, aKnobsTextHasTheSynthsNameForIt) {
	const auto text = [](const hosted::Slot& slot, int32_t control) {
		char shown[32];
		numbered::knobText(*slot.get(), control, slot->patchPosition(control), shown);
		return std::string(shown);
	};
	hosted::Slot slot;
	slot.set(Kind::BASS_303);
	STRCMP_EQUAL("WAVE SAW", text(slot, 7).c_str());
	slot.set(Kind::M24);
	STRCMP_EQUAL("MODEL FILTER", text(slot, 0).c_str());
	slot->setControl(0, M24::positionOfNumber(22)); // KICK has no DECAY
	STRCMP_EQUAL("--", text(slot, 5).c_str());
	char small[6];
	numbered::knobText(*slot.get(), 0, 0, small);
	STRCMP_EQUAL("MODEL", small);
	char one[1] = {'x'};
	numbered::knobText(*slot.get(), 0, 0, one);
	LONGS_EQUAL(0, one[0]);
	// every text whole in 32
	for (const hosted::EngineInfo& info : hosted::kEngines) {
		hosted::Slot any;
		any.set(info.kind);
		for (int32_t number = 1; number < (info.kind == Kind::M24 ? 64 : 2); number++) {
			if (info.kind == Kind::M24) {
				any->setControl(0, M24::positionOfNumber(number));
			}
			for (int32_t control = 0; control < Engine::kControls; control++) {
				for (int32_t step = 0; step <= 32; step++) {
					char shown[64];
					numbered::knobText(*any.get(), control, numbered::positionOf(static_cast<float>(step) / 32.0f), shown);
					CHECK_TEXT(std::strlen(shown) < 32, shown);
				}
			}
		}
	}
}
