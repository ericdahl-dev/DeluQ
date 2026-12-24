// FM1-8P as a hosted engine, through the seam a Sound will play it through (deluge/hosted/hosted_engine.h).
#include "CppUTest/TestHarness.h"
#include "fm18p_hosted.h"
#include "hosted_slot.h"
#include "fm18p_vector_expected.h"
#include "fm18p_vector_records.h"
#include "processing/sound/synth_mode_traits.h"
#include "util/functions.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <new>
#include <cstring>
#include <vector>

namespace {
hosted::Fm18p* fresh() {
	// An fm_engine is about 9 KiB: static storage, made anew for each test
	alignas(hosted::Fm18p) static unsigned char storage[sizeof(hosted::Fm18p)];
	return new (storage) hosted::Fm18p();
}

int32_t loudest(const std::vector<int32_t>& buffer) {
	int32_t most = 0;
	for (int32_t sample : buffer) {
		most = std::max(most, std::abs(sample));
	}
	return most;
}

std::vector<int32_t> play(hosted::Engine& engine, size_t frames, size_t block) {
	std::vector<int32_t> out(2 * frames, 0);
	for (size_t at = 0; at < frames; at += block) {
		engine.renderAdd(&out[2 * at], std::min(block, frames - at));
	}
	return out;
}
} // namespace

TEST_GROUP(Fm18pHosted){};

TEST(Fm18pHosted, aNewOneStartsWithSoundtrackAndSixVoices) {
	hosted::Engine& engine = *fresh();
	STRCMP_EQUAL("SOUNDTRACK", engine.name());
	LONGS_EQUAL(6, engine.voiceLimit());
	LONGS_EQUAL(1, engine.soundRevision());
}

TEST(Fm18pHosted, itIsSilentUntilANoteThenSoundsThenFallsSilentAfterTheRelease) {
	hosted::Engine& engine = *fresh();
	CHECK_FALSE(engine.sounding());
	LONGS_EQUAL(0, loudest(play(engine, 4410, 32)));

	engine.noteOn(60, 100);
	CHECK(engine.sounding());
	CHECK(loudest(play(engine, 44100, 32)) > (1000 << hosted::Fm18p::kOutputShift));

	engine.noteOff(60);
	for (int second = 0; second < 30 && engine.sounding(); second++) {
		play(engine, 44100, 128);
	}
	CHECK_FALSE(engine.sounding());
	// and by then the tail is out: what follows is silence, so a Sound that stops rendering now cuts nothing
	LONGS_EQUAL(0, loudest(play(engine, 44100, 32)));
}

TEST(Fm18pHosted, allSoundOffSilencesAtOnceAndAllNotesOffLeavesTheTail) {
	hosted::Engine& engine = *fresh();
	engine.noteOn(60, 100);
	engine.noteOn(64, 100);
	play(engine, 22050, 32);
	engine.allNotesOff();
	CHECK(engine.sounding()); // Soundtrack's release rings on
	engine.allSoundOff();
	CHECK_FALSE(engine.sounding());
}

TEST(Fm18pHosted, renderAddsToWhatIsThereAndDoesNotDependOnTheBlockSize) {
	hosted::Engine& a = *fresh();
	a.noteOn(48, 90);
	a.noteOn(55, 90);
	std::vector<int32_t> inThirtyTwos = play(a, 8192, 32);

	hosted::Engine& b = *fresh();
	b.noteOn(48, 90);
	b.noteOn(55, 90);
	std::vector<int32_t> out(2 * 8192, 1000);
	for (size_t at = 0; at < 8192; at += 128) {
		b.renderAdd(&out[2 * at], 128);
	}
	for (size_t i = 0; i < out.size(); i++) {
		LONGS_EQUAL(inThirtyTwos[i] + 1000, out[i]);
	}
}

TEST(Fm18pHosted, aSaveLoadsBackAsTheSameRecordAndEveryFactoryToneRoundTrips) {
	for (int32_t tone = 0; tone < hosted::Fm18p::kFactoryTones; tone++) {
		hosted::Fm18p& engine = *fresh();
		CHECK(engine.loadFactoryTone(tone));
		uint8_t saved[PATCH_REC_BYTES];
		size_t n = engine.save(saved);
		CHECK(n > 0);
		char hex[2 * PATCH_REC_BYTES + 1];
		CHECK(hosted::recordToHex(std::span<const uint8_t>(saved, n), hex) == 2 * n);

		hosted::Fm18p& other = *fresh();
		uint8_t back[PATCH_REC_BYTES];
		size_t m = hosted::hexToRecord(hex, back);
		LONGS_EQUAL(n, m);
		CHECK(other.load(std::span<const uint8_t>(back, m)));
		for (int32_t id = 0; id < other.paramCount(); id++) {
			store_patch expected;
			uint8_t factory[PATCH_REC_BYTES];
			size_t f = hosted::hexToRecord(hosted::Fm18p::factoryToneHex(tone), factory);
			CHECK(store_decode(factory, f, &expected) == 0);
			LONGS_EQUAL(expected.v[id], other.param(id)); // fm1-8p's own decode is the reference
		}
	}
	CHECK_FALSE(fresh()->loadFactoryTone(32));
	CHECK_FALSE(fresh()->loadFactoryTone(-1));
}

TEST(Fm18pHosted, bytesThatAreNotARecordAreRefusedAndTheSoundStays) {
	hosted::Fm18p& engine = *fresh();
	const uint8_t empty[4] = {0xFF, 0xFF, 0xFF, 0xFF};
	const uint8_t oneByte[1] = {0xC0}; // fm1-8p: a 1-byte record has no version, skip it as unknown
	CHECK_FALSE(engine.load(empty));
	CHECK_FALSE(engine.load(oneByte));
	CHECK_FALSE(engine.load(std::span<const uint8_t>()));
	STRCMP_EQUAL("SOUNDTRACK", engine.name());
	uint8_t small[8];
	LONGS_EQUAL(0, engine.save(small));
}

TEST(Fm18pHosted, hexThatIsNotWholeBytesIsRefused) {
	uint8_t record[4];
	LONGS_EQUAL(0, hosted::hexToRecord("", record));
	LONGS_EQUAL(0, hosted::hexToRecord("c0f", record));
	LONGS_EQUAL(0, hosted::hexToRecord("c0zz", record));
	LONGS_EQUAL(0, hosted::hexToRecord("0102030405", record)); // five bytes into four
	LONGS_EQUAL(2, hosted::hexToRecord("C0fE", record));
	BYTES_EQUAL(0xC0, record[0]);
	BYTES_EQUAL(0xFE, record[1]);
	char text[4];
	LONGS_EQUAL(0, hosted::recordToHex(std::span<const uint8_t>(record, 2), text)); // needs five
}

TEST(Fm18pHosted, namesAreMadeSafeForXmlAndTheScreens) {
	char name[13];
	hosted::sanitizeName("  A<B>&\"C'  ", name, "FM1-8P");
	STRCMP_EQUAL("A_B___C_", name);
	hosted::sanitizeName("   ", name, "FM1-8P");
	STRCMP_EQUAL("FM1-8P", name);
	hosted::sanitizeName("T O M S", name, "FM1-8P");
	STRCMP_EQUAL("T O M S", name);
	hosted::sanitizeName("A NAME THAT IS FAR TOO LONG", name, "FM1-8P");
	STRCMP_EQUAL("A NAME THAT", name); // cut at 12, and the space left at the end goes
	hosted::sanitizeName("caf\xC3\xA9\x01", name, "FM1-8P");
	STRCMP_EQUAL("caf___", name);
}

// fm1-8p's frozen records (tests/vectors/records.txt), value by value: each of the 40 loads, every param the file
// lists for it has that value by the engine's own param name, and its name is the file's, made safe. The expected
// values are fm1-8p's own text, not their decoder's answer.
TEST(Fm18pHosted, everyVectorRecordLoadsWithTheValuesFm18pWroteDown) {
	int records = 0;
	int values = 0;
	for (const auto& vector : fm18p_vector_records) {
		uint8_t record[PATCH_REC_BYTES];
		size_t n = hosted::hexToRecord(vector.hex, record);
		CHECK_TEXT(n != 0, vector.id);
		hosted::Fm18p& engine = *fresh();
		CHECK_TEXT(engine.load(std::span<const uint8_t>(record, n)), vector.id);
		records++;
		int listed = 0;
		for (const auto& expected : fm18p_vector_expected) {
			if (std::strcmp(expected.id, vector.id) != 0) {
				continue;
			}
			if (expected.param == nullptr) {
				char name[STORE_NAME_LEN + 1];
				hosted::sanitizeName(expected.name, name, "FM1-8P");
				STRCMP_EQUAL_TEXT(name, engine.name(), vector.id);
				continue;
			}
			int32_t id = -1;
			for (int32_t candidate = 0; candidate < engine.paramCount(); candidate++) {
				const fm_param_info* info = fm_param_info_get(static_cast<uint16_t>(candidate));
				if (info != nullptr && std::strcmp(info->name, expected.param) == 0) {
					id = candidate;
				}
			}
			std::string where = std::string(vector.id) + " " + expected.param;
			CHECK_TEXT(id >= 0, where.c_str());
			LONGS_EQUAL_TEXT(expected.value, engine.param(id), where.c_str());
			listed++;
			values++;
		}
		CHECK_TEXT(listed > 0, vector.id);
	}
	LONGS_EQUAL(40, records);
	CHECK(values >= 40 * 50);
}

// Eric chose the cleaner output over the FM-1's soft clip (2026-12-24). Until fm1-8p has a render before its soft clip
// (its #500), the engine's int16 output is used at the engine's own level, where the soft clip's knee is at -2.85 dBFS
// (about 23600; fm1_8p.h). Six voices of SOUNDTRACK at full velocity, the loudest a track gets outside unison, peak
// at about 24950: half a dB into the knee, so the soft clip only touches the highest peaks of the loudest chord. At
// velocity 100, as recorded notes usually are, they stay under it. Level is made up after the engine (kOutputShift).
TEST(Fm18pHosted, sixVoicesOfSoundtrackBarelyReachTheSoftClipsKnee) {
	const int32_t knee = 23600;
	for (int velocity : {127, 100}) {
		hosted::Engine& engine = *fresh();
		for (int note : {45, 52, 57, 60, 64, 69}) {
			engine.noteOn(note, velocity);
		}
		int32_t peak = loudest(play(engine, 4 * 44100, 32)) >> hosted::Fm18p::kOutputShift;
		char text[64];
		snprintf(text, sizeof text, "velocity %d: peak %d of 32767, knee %d", velocity, (int)peak, (int)knee);
		CHECK_TEXT(peak > 2000, text);
		CHECK_TEXT(peak < (velocity == 127 ? knee + knee / 8 : knee), text); // at most 1 dB over at full velocity
	}
}

// The trap: inside the audio routine (hosted::InAudioRoutine, held by AudioEngine::routine) no engine is made or
// freed; the call is refused and counted
TEST(Fm18pHosted, insideTheAudioRoutineNoEngineIsMadeOrFreed) {
	hosted::Slot slot;
	const uint32_t before = hosted::Slot::refusedSets();
	{
		hosted::InAudioRoutine inRoutine;
		slot.set(hosted::Kind::FM1_8P);
		CHECK_FALSE(slot);
		LONGS_EQUAL(before + 1, hosted::Slot::refusedSets());
	}
	slot.set(hosted::Kind::FM1_8P);
	CHECK(static_cast<bool>(slot));
	{
		hosted::InAudioRoutine inRoutine;
		slot.set(hosted::Kind::NONE);
		CHECK(static_cast<bool>(slot)); // still there
		LONGS_EQUAL(before + 2, hosted::Slot::refusedSets());
	}
	slot.set(hosted::Kind::NONE);
	CHECK_FALSE(slot);
}

// Engine patch 0019: the mode has a name in files, and a real Deluge, which doesn't know it, reads it as subtractive
// (stringToSynthMode's answer for any name it doesn't know), so the song opens there with its notes.
TEST(Fm18pHosted, theSynthModeIsSavedAsFm18pAndIsTheOnlyHostedMode) {
	STRCMP_EQUAL("fm18p", synthModeToString(SynthMode::FM1_8P));
	CHECK(stringToSynthMode("fm18p") == SynthMode::FM1_8P);
	CHECK(synth_mode::isHosted(SynthMode::FM1_8P));
	for (SynthMode mode : {SynthMode::SUBTRACTIVE, SynthMode::FM, SynthMode::RINGMOD, SynthMode::VIRTUAL_ANALOG,
	                       SynthMode::PHYSICAL}) {
		CHECK_FALSE(synth_mode::isHosted(mode));
	}
	LONGS_EQUAL(6, kNumSynthModes);
	CHECK(SynthMode::PHYSICAL == static_cast<SynthMode>(kNumSynthModes - 1)); // the synth mode menu needs it last
	CHECK(hosted::kindOfSynthMode(util::to_underlying(SynthMode::FM1_8P)) == hosted::Kind::FM1_8P);
}
