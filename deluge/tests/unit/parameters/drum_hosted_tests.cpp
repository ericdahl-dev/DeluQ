// DRUM (deluge/hosted/drum) as a hosted engine through the Slot a Sound keeps it in: made by its saved name, its
// record as a file's text and back, its presets, and a hash of what they sound like that every build must give. The
// voice itself is tested without the firmware (deluge/hosted/drum/run.sh): pitch, the drop, the noise, the clap,
// the clip's eight sounds, block sizes, allocations.
#include "CppUTest/TestHarness.h"
#include "drum/drum_hosted.h"
#include "hosted_slot.h"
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

// The sound, pinned: a loud and a soft hit of every preset through the slot, hashed. The voice is single-precision
// float built without fused multiply-add and with no libm, so x86 and armhf must both give this number; CI runs this
// test on both. A change here is a change of the sound: say so in the pull request and raise kSoundRevision.
TEST(DrumHosted, everyBuildMakesTheSameSamples) {
	uint64_t hash = 1469598103934665603ULL;
	for (int32_t preset = 0; preset < hosted::Drum::kPresets; preset++) {
		hosted::Slot slot;
		slot.set(hosted::Kind::DRUM);
		static_cast<hosted::Drum*>(slot.get())->loadPreset(preset);
		for (int32_t velocity : {127, 70}) {
			for (int32_t sample : play(slot, velocity == 127 ? 60 : 53, velocity)) {
				hash = (hash ^ static_cast<uint32_t>(sample)) * 1099511628211ULL;
			}
		}
	}
	if (hash != 0x280aba42652f11c7ULL) {
		char text[64];
		snprintf(text, sizeof text, "the presets hash to 0x%016llxULL", static_cast<unsigned long long>(hash));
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
	LONGS_EQUAL(2 * hosted::Drum::kRecordBytes, length);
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
