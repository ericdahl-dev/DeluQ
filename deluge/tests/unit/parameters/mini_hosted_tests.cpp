// MINI (deluge/hosted/mini) as a hosted engine through the Slot a Sound keeps it in: made by its saved name, its
// record as a file's text and back, its presets. The voice itself is tested without the firmware
// (deluge/hosted/mini/run.sh): pitch, legato, glide, the contours, the filter, block sizes, allocations.
#include "CppUTest/TestHarness.h"
#include "mini/mini_hosted.h"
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

TEST_GROUP(MiniHosted){};

TEST(MiniHosted, twiceOnTheSameKeyIsLegatoAndOneReleaseEndsIt) {
	auto phrase = [](bool repeat) {
		hosted::Slot slot;
		slot.set(hosted::Kind::MINI);
		CHECK(static_cast<hosted::Mini*>(slot.get())->loadPreset(4)); // SAW LEAD, with glide
		std::vector<int32_t> out(2 * 131072, 0);
		slot->noteOn(60, 100);
		slot.renderAdd(out.data(), 4096);
		if (repeat) {
			slot->noteOn(60, 100);
		}
		slot.renderAdd(out.data() + 2 * 4096, 4096);
		slot->noteOff(60);
		slot.renderAdd(out.data() + 2 * 8192, 131072 - 8192);
		CHECK_FALSE(slot.sounding());
		return out;
	};
	CHECK(phrase(false) == phrase(true));
}

TEST(MiniHosted, aRepeatedKeyMovesToTheTopWithoutTakingAnotherPlace) {
	auto phrase = [](bool repeat) {
		hosted::Slot slot;
		slot.set(hosted::Kind::MINI);
		CHECK(static_cast<hosted::Mini*>(slot.get())->loadPreset(4));
		std::vector<int32_t> out(2 * 3 * 4096, 0);
		for (int key = 60; key < 68; key++) {
			slot->noteOn(key, 100);
		}
		slot.renderAdd(out.data(), 4096);
		if (!repeat) {
			slot->noteOff(64); // same glide to 64, from 67, with a place free
		}
		slot->noteOn(64, 100);
		slot.renderAdd(out.data() + 2 * 4096, 4096);
		slot->noteOff(64);
		for (int key = 67; key > 60; key--) {
			if (key != 64) {
				slot->noteOff(key);
			}
		}
		slot.renderAdd(out.data() + 2 * 8192, 4096); // back to 60
		return out;
	};
	CHECK(phrase(false) == phrase(true));
}

TEST(MiniHosted, theSlotMakesItByItsSavedNameAndItIsOneVoice) {
	hosted::Slot slot;
	CHECK(slot.readTag("hostedEngine", "mini"));
	CHECK(slot.kind() == hosted::Kind::MINI);
	STRCMP_EQUAL("mini", slot.savedName());
	STRCMP_EQUAL("MINI", slot->name());
	STRCMP_EQUAL("MINI", hosted::infoOf(hosted::Kind::MINI)->menuName);
	LONGS_EQUAL(1, slot->voiceLimit());
	LONGS_EQUAL(hosted::Mini::kParamCount, slot->paramCount());
	CHECK_FALSE(slot.sounding());
	const auto heard = play(slot, 45, 100);
	bool sound = false;
	for (int32_t v : heard) {
		sound = sound || v > 1000000 || v < -1000000;
	}
	CHECK_TEXT(sound, "a MINI in the slot is silent");
	CHECK_FALSE(slot.sounding()); // allSoundOff cut it
}

TEST(MiniHosted, aNewSoundIsTheFirstPresetAndEveryPresetIsADifferentSound) {
	hosted::Slot slot;
	slot.set(hosted::Kind::MINI);
	for (int32_t id = 0; id < hosted::Mini::kParamCount; id++) {
		LONGS_EQUAL(hosted::Mini::kPreset[0].pots[id], slot->param(id));
	}
	auto* engine = static_cast<hosted::Mini*>(slot.get());
	std::vector<std::vector<int32_t>> heard;
	for (int32_t preset = 0; preset < hosted::Mini::kPresets; preset++) {
		CHECK(engine->loadPreset(preset));
		for (int32_t id = 0; id < hosted::Mini::kParamCount; id++) {
			LONGS_EQUAL(hosted::Mini::kPreset[preset].pots[id], slot->param(id)); // every pot within its range
		}
		heard.push_back(play(slot, 45, 100));
		for (size_t earlier = 0; earlier + 1 < heard.size(); earlier++) {
			CHECK_TEXT(heard[earlier] != heard.back(), hosted::Mini::kPreset[preset].name);
		}
	}
	CHECK_FALSE(engine->loadPreset(hosted::Mini::kPresets));
	CHECK_FALSE(engine->loadPreset(-1));
}

// What a song or a preset file holds: hostedRecord, the params as hex after "MINI" and a version
TEST(MiniHosted, theRecordGoesToAFilesTextAndBack) {
	hosted::Slot slot;
	slot.set(hosted::Kind::MINI);
	static_cast<hosted::Mini*>(slot.get())->loadPreset(4);
	char text[hosted::Slot::kMaxRecordText];
	const size_t length = slot.recordText(text);
	LONGS_EQUAL(2 * hosted::Mini::kRecordBytes, length);
	STRNCMP_EQUAL("4d494e4901", text, 10);

	hosted::Slot other;
	CHECK(other.readTag("hostedEngine", "mini"));
	CHECK(other.readTag("hostedRecord", text));
	for (int32_t id = 0; id < hosted::Mini::kParamCount; id++) {
		LONGS_EQUAL(hosted::Mini::kPreset[4].pots[id], other->param(id));
	}
	CHECK(play(slot, 40, 127) == play(other, 40, 127));

	// text that is not a MINI's record leaves the sound as it was: another engine's, a param over its limit, cut short
	std::string wrong(text);
	wrong[1] = 'f'; // "OINI"
	CHECK_FALSE(other.loadRecordText(wrong.c_str()));
	std::string over(text);
	over[10 + 2 * hosted::Mini::kWave1] = '7'; // wave 0x7n
	CHECK_FALSE(other.loadRecordText(over.c_str()));
	CHECK_FALSE(other.loadRecordText(std::string(text, length - 2).c_str()));
	LONGS_EQUAL(hosted::Mini::kPreset[4].pots[hosted::Mini::kCutoff], other->param(hosted::Mini::kCutoff));
}

// The eight live controls through the slot, as a Sound applies them each render: unset plays the record
TEST(MiniHosted, theSlotAppliesTheEightControlsOnTopOfTheRecord) {
	hosted::Slot slot;
	slot.set(hosted::Kind::MINI);
	auto& engine = *static_cast<hosted::Mini*>(slot.get());
	int32_t positions[hosted::Engine::kControls];
	for (int32_t& position : positions) {
		position = hosted::Slot::kUnset;
	}
	slot.applyControls(positions);
	LONGS_EQUAL(engine.param(hosted::Mini::kEmphasis), engine.playing(hosted::Mini::kEmphasis));
	positions[1] = 0x7FFFFFFF;
	slot.applyControls(positions);
	LONGS_EQUAL(127, engine.playing(hosted::Mini::kEmphasis));
	LONGS_EQUAL(hosted::Mini::kPreset[0].pots[hosted::Mini::kEmphasis], engine.param(hosted::Mini::kEmphasis));
	STRCMP_EQUAL("EMPHASIS", slot->controlInfo(1).name);
}

// With CONTOUR at 0 the contour's ATTACK, DECAY and SUSTAIN say why they do nothing, and no other control says anything
TEST(MiniHosted, theContourKnobsSayContourZeroWhileTheContourIsAtNothing) {
	hosted::Slot slot;
	slot.set(hosted::Kind::MINI);
	auto& engine = *static_cast<hosted::Mini*>(slot.get());
	engine.setParam(hosted::Mini::kContour, 0);
	for (int32_t control = 0; control < 8; control++) {
		const bool contours = control >= 3 && control <= 5;
		STRCMP_EQUAL(contours ? "CONTOUR 0" : "", slot.controlIdleWhy(control));
		CHECK(slot.controlIdle(control) == contours);
		CHECK(std::strlen(slot.controlIdleWhy(control)) <= 9); // as wide as the Push's words go (M24's are the same)
	}
	STRCMP_EQUAL("", slot.controlIdleWhy(-1));
	STRCMP_EQUAL("", slot.controlIdleWhy(8));
	engine.setParam(hosted::Mini::kContour, 64);
	for (int32_t control = 0; control < 8; control++) {
		STRCMP_EQUAL("", slot.controlIdleWhy(control));
		CHECK_FALSE(slot.controlIdle(control));
	}
}
