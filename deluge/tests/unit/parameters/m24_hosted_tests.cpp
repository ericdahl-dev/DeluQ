// M24 (deluge/hosted/m24) as a hosted engine through the Slot a Sound keeps it in: made by its saved name, its record as a
// file's text and back, a model this build doesn't have, the map and the homes as the Slot tells them, and a hash of what its
// presets sound like that every build must give. The voice, the notes, the texts and the loudness are tested without the
// firmware (deluge/hosted/m24/run.sh).
#include "CppUTest/TestHarness.h"
#include "hosted_slot.h"
#include "m24/m24_hosted.h"
#include <array>
#include <cstring>
#include <string>
#include <vector>

using hosted::M24;

namespace {
// 0.4 s of a chord through the slot, as a Sound renders it: blocks of 128 frames.
std::vector<int32_t> play(hosted::Slot& slot, int32_t velocity = 100) {
	std::vector<int32_t> out(2 * 17664, 0);
	for (int32_t note : {48, 60, 67}) {
		slot->noteOn(note, velocity);
	}
	for (size_t at = 0; at < out.size() / 2; at += 128) {
		if (at == 12800) {
			slot->allNotesOff();
		}
		slot.renderAdd(out.data() + 2 * at, 128);
	}
	slot->allSoundOff();
	return out;
}
std::array<int32_t, hosted::Engine::kControls> unset() {
	std::array<int32_t, hosted::Engine::kControls> values;
	values.fill(hosted::Slot::kUnset);
	return values;
}

// One second of the left channel. Add in double so even a bad sample can't overflow the sum.
double pluckEnergy(hosted::Slot& slot, int blocks = 100) {
	double energy = 0.0;
	for (int i = 0; i < blocks; i++) {
		int32_t block[2 * 441] = {};
		slot.renderAdd(block, 441);
		for (int j = 0; j < 441; j++) {
			const double sample = block[2 * j];
			energy += sample * sample;
		}
	}
	return energy;
}
} // namespace

TEST_GROUP(M24Hosted){};

TEST(M24Hosted, longStringsKeepLosingEnergy) {
	// STEEL WIRE as saved, then a straight string with the fastest growth and one with a growing third partial.
	for (int key : {66, 74, 47}) {
		hosted::Slot slot;
		slot.set(hosted::Kind::M24);
		CHECK(static_cast<M24*>(slot.get())->loadPreset(23));
		if (key != 66) {
			slot->setParam(M24::kKnob2, 250);
			slot->setParam(M24::kKnob3, 1000);
			slot->setParam(M24::kKnob4, 1000);
		}
		slot->noteOn(key, key == 66 ? 55 : 100);
		pluckEnergy(slot, 8); // 80 ms
		slot->noteOff(key);
		pluckEnergy(slot, 2000);
		const double early = pluckEnergy(slot);
		pluckEnergy(slot, 900);
		const double late = pluckEnergy(slot);
		CHECK(early > 0.0 && late > 0.0); // still ringing, not cut off
		CHECK_TEXT(late < early * 0.95, key == 66 ? "STEEL WIRE" : (key == 74 ? "key 74" : "key 47"));
	}
}

TEST(M24Hosted, fullLengthWithDispersionStillRings) {
	hosted::Slot slot;
	slot.set(hosted::Kind::M24);
	CHECK(static_cast<M24*>(slot.get())->loadPreset(23));
	slot->setParam(M24::kKnob4, 1000);
	slot->noteOn(66, 100);
	pluckEnergy(slot);
	slot->noteOff(66);
	CHECK(pluckEnergy(slot) > 0.0);
}

TEST(M24Hosted, aKeyReleasedWithMoreVoicesDoesNotComeBackWithOne) {
	hosted::Slot slot;
	slot.set(hosted::Kind::M24);
	CHECK(static_cast<M24*>(slot.get())->loadPreset(2)); // SQUARE LEAD, one voice with sustain
	auto playBlock = [&] {
		int32_t block[2 * 256] = {};
		slot.renderAdd(block, 256);
	};
	slot->noteOn(60, 100);
	playBlock();
	slot->setSetting(0, 4, 2);
	slot->noteOff(60);
	slot->setSetting(0, 4, 0);
	slot->noteOn(67, 100);
	playBlock();
	slot->noteOff(67);
	for (int i = 0; i < 200; i++) {
		playBlock();
	}
	CHECK_FALSE(slot.sounding());
}

TEST(M24Hosted, theSlotMakesItByItsSavedNameAndAFilesTextComesBack) {
	hosted::Slot slot;
	CHECK(slot.readTag("hostedEngine", "m24"));
	CHECK(slot.kind() == hosted::Kind::M24);
	STRCMP_EQUAL("m24", slot.savedName());
	STRCMP_EQUAL("M24", slot->name());
	CHECK(static_cast<M24*>(slot.get())->loadPreset(17)); // HOUSE STAB
	char text[hosted::Slot::kMaxRecordText];
	LONGS_EQUAL(2 * M24::kRecordBytes, slot.recordText(text));
	STRNCMP_EQUAL("4d3234010f", text, 10); // "M24", version 1, model 15
	hosted::Slot other;
	CHECK(other.readTag("hostedEngine", "m24"));
	CHECK(other.readTag("hostedRecord", text));
	CHECK(play(slot) == play(other));
	CHECK_FALSE(other.loadRecordText("4d323401"));
}

// A song of a later DeluQ, with a model this one hasn't: it sounds, and is saved as it was
TEST(M24Hosted, aLaterModelSoundsAndIsWrittenBackUnchanged) {
	hosted::Slot slot;
	slot.set(hosted::Kind::M24);
	char text[hosted::Slot::kMaxRecordText];
	CHECK(slot.recordText(text) != 0);
	for (char const* number : {"03", "2a"}) { // kept for FM BASS, and one nobody has thought of
		std::string later(text);
		later.replace(8, 2, number);
		CHECK(slot.loadRecordText(later.c_str()));
		int32_t most = 0;
		for (int32_t sample : play(slot)) {
			most = std::max(most, sample);
		}
		CHECK_TEXT(most > 1000000, number);
		char again[hosted::Slot::kMaxRecordText];
		STRCMP_EQUAL(later.c_str(), slot.savedRecord(again));
	}
}

// The map by the Slot: places in their order, a param value for each, and what is looked at
TEST(M24Hosted, theMapAndTheHomesAreToldForTheModelLookedAt) {
	hosted::Slot slot;
	slot.set(hosted::Kind::M24);
	LONGS_EQUAL(21, slot.places(0));
	LONGS_EQUAL(0, slot.places(1));
	STRCMP_EQUAL("ANALOG", slot.placeInfo(0, 0).group);
	STRCMP_EQUAL("FILTER", slot.placeInfo(0, 0).name);
	STRCMP_EQUAL("DRUMS", slot.placeInfo(0, 20).group);
	STRCMP_EQUAL("", slot.placeInfo(0, 21).name);
	LONGS_EQUAL(0, slot.placeOf(0, hosted::Slot::kUnset));
	const int32_t bell = slot.placePosition(0, 14);
	LONGS_EQUAL(14, slot.placeOf(0, bell));
	STRCMP_EQUAL("CUTOFF", slot.controlName(2));
	LONGS_EQUAL(0, slot.loadedSetting(0, 4)); // RUBBER BASS has one voice
	{
		const hosted::Slot::Look look(slot, bell);
		STRCMP_EQUAL("BRIGHT", slot.controlName(2));
		CHECK(slot.controlIdle(5));
		LONGS_EQUAL(7, slot.setting(0, 4));
		LONGS_EQUAL(7, slot.loadedSetting(0, 4)); // so nothing is marked as changed
		LONGS_EQUAL(0, slot.placeOf(0, hosted::Slot::kUnset)); // the sound's own is still where it was
	}
	STRCMP_EQUAL("CUTOFF", slot.controlName(2));
	// what plays: set, and unset again
	auto values = unset();
	slot.applyControls(values);
	const auto bass = play(slot);
	values[0] = bell;
	slot.applyControls(values);
	STRCMP_EQUAL("BRIGHT", slot.controlName(2));
	CHECK(play(slot) != bass);
	values[0] = hosted::Slot::kUnset;
	slot.applyControls(values);
	STRCMP_EQUAL("CUTOFF", slot.controlName(2));
	// an engine without a map
	hosted::Slot drum;
	drum.set(hosted::Kind::DRUM);
	LONGS_EQUAL(0, drum.places(0));
	const hosted::Slot::Look nothing(drum, 5);
	STRCMP_EQUAL("PITCH", drum.controlName(0));
}

// The sound, pinned: every preset through the slot, hashed. x86 and armhf must both give this number; CI runs this test on
// both. A change here is a change of the sound, and of the songs that have it: say so in the pull request and raise
// kSoundRevision.
TEST(M24Hosted, everyBuildMakesTheSameSamples) {
	uint64_t hash = 1469598103934665603ULL;
	for (int32_t preset = 0; preset < M24::kPresets; preset++) {
		hosted::Slot slot;
		slot.set(hosted::Kind::M24);
		static_cast<M24*>(slot.get())->loadPreset(preset);
		for (int32_t sample : play(slot)) {
			hash = (hash ^ static_cast<uint32_t>(sample)) * 1099511628211ULL;
		}
	}
	if (hash != 0x390b77109afd40d1ULL) {
		char text[64];
		snprintf(text, sizeof text, "the presets hash to 0x%016llxULL", static_cast<unsigned long long>(hash));
		FAIL(text);
	}
}
