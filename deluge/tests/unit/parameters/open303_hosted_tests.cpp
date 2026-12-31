// The 303 (Open303, deluge/hosted/bass303) as a hosted engine through the Slot a Sound keeps it in: made by its
// saved name, its record as a file's text and back, its presets. The voice itself is tested without the firmware
// (deluge/hosted/bass303/run.sh): pitch, slide, accent, the pots, block sizes.
#include "CppUTest/TestHarness.h"
#include "bass303/open303_hosted.h"
#include "hosted_slot.h"
#include <cstring>
#include <string>
#include <vector>

namespace {
// 0.5 s of a note through the slot, as a Sound renders it: blocks of 128 frames.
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

TEST_GROUP(Open303Hosted){};

TEST(Open303Hosted, oneReleaseEndsARepeatedKeyEvenWhenTheEnvelopeIsQuiet) {
	hosted::Slot slot;
	slot.set(hosted::Kind::BASS_303);
	for (int i = 0; i < 2; i++) {
		slot->noteOn(60, 100);
		int32_t block[2 * 256] = {};
		slot.renderAdd(block, 256);
	}
	slot->noteOff(60);
	for (int i = 0; i < 1000 && slot.sounding(); i++) {
		int32_t block[2 * 256] = {};
		slot.renderAdd(block, 256);
	}
	CHECK_FALSE(slot.sounding());
}

TEST(Open303Hosted, theSlotMakesItByItsSavedNameAndItIsOneVoice) {
	hosted::Slot slot;
	CHECK(slot.readTag("hostedEngine", "303"));
	CHECK(slot.kind() == hosted::Kind::BASS_303);
	STRCMP_EQUAL("303", slot.savedName());
	STRCMP_EQUAL("303", slot->name());
	LONGS_EQUAL(1, slot->voiceLimit());
	LONGS_EQUAL(hosted::Open303::kParamCount, slot->paramCount());
	CHECK_FALSE(slot.sounding());
	const auto heard = play(slot, 45, 100);
	bool sound = false;
	for (int32_t v : heard) {
		sound = sound || v > 1000000 || v < -1000000;
	}
	CHECK_TEXT(sound, "a 303 in the slot is silent");
	CHECK_FALSE(slot.sounding()); // allSoundOff cut it
}

TEST(Open303Hosted, aNewSoundIsTheFirstPresetAndEveryPresetIsADifferentSound) {
	hosted::Slot slot;
	slot.set(hosted::Kind::BASS_303);
	for (int32_t id = 0; id < hosted::Open303::kParamCount; id++) {
		LONGS_EQUAL(hosted::Open303::kPreset[0].pots[id], slot->param(id));
	}
	auto* engine = static_cast<hosted::Open303*>(slot.get());
	std::vector<std::vector<int32_t>> heard;
	for (int32_t preset = 0; preset < hosted::Open303::kPresets; preset++) {
		CHECK(engine->loadPreset(preset));
		for (int32_t id = 0; id < hosted::Open303::kParamCount; id++) {
			LONGS_EQUAL(hosted::Open303::kPreset[preset].pots[id], slot->param(id)); // every pot within its range
		}
		heard.push_back(play(slot, 45, 100));
		for (size_t earlier = 0; earlier + 1 < heard.size(); earlier++) {
			CHECK_TEXT(heard[earlier] != heard.back(), hosted::Open303::kPreset[preset].name);
		}
	}
	CHECK_FALSE(engine->loadPreset(hosted::Open303::kPresets));
	CHECK_FALSE(engine->loadPreset(-1));
}

// What a song or a preset file holds: hostedRecord, the pots as hex after "O303" and a version
TEST(Open303Hosted, theRecordGoesToAFilesTextAndBack) {
	hosted::Slot slot;
	slot.set(hosted::Kind::BASS_303);
	static_cast<hosted::Open303*>(slot.get())->loadPreset(4);
	char text[hosted::Slot::kMaxRecordText];
	const size_t length = slot.recordText(text);
	LONGS_EQUAL(2 * hosted::Open303::kRecordBytes, length);
	STRNCMP_EQUAL("4f33303301", text, 10);

	hosted::Slot other;
	CHECK(other.readTag("hostedEngine", "303"));
	CHECK(other.readTag("hostedRecord", text));
	for (int32_t id = 0; id < hosted::Open303::kParamCount; id++) {
		LONGS_EQUAL(hosted::Open303::kPreset[4].pots[id], other->param(id));
	}
	CHECK(play(slot, 40, 127) == play(other, 40, 127));

	// text that is not a 303's record leaves the sound as it was: another engine's, a pot over its limit, cut short
	std::string wrong(text);
	wrong[1] = '6'; // "F303"
	CHECK_FALSE(other.loadRecordText(wrong.c_str()));
	std::string over(text);
	over[10 + 2 * hosted::Open303::kWave] = '7'; // waveform 0x7n
	CHECK_FALSE(other.loadRecordText(over.c_str()));
	CHECK_FALSE(other.loadRecordText(std::string(text, length - 2).c_str()));
	LONGS_EQUAL(hosted::Open303::kPreset[4].pots[hosted::Open303::kCutoff], other->param(hosted::Open303::kCutoff));
}
