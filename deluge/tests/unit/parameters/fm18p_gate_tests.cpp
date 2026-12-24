// The hosted fm1-8p engine, as DeluQ builds it, plays what fm1-8p's own build plays: the no-sound gate
// (deluge/hosted/README.md). The expected hashes come from fm1-8p's own tree (gate-reference.sh).
#include "CppUTest/TestHarness.h"
#include <cstring>
#include <string>

extern "C" {
#include "gate/fm18p_gate.h"
#include "gate/fm18p_gate_expected.h"
}
#include "fm18p_vector_records.h"

namespace {
fm_engine engine; // static storage, as fm1_8p.h asks

bool factoryTone(int index, store_patch* patch) {
	for (const auto& record : fm18p_vector_records) {
		if (!std::strcmp(record.id, fm18p_gate_expected[index].id)) {
			uint8_t bytes[PATCH_REC_BYTES];
			uint32_t n = fm18p_gate_unhex(record.hex, bytes, sizeof bytes);
			return n != 0 && store_decode(bytes, n, patch) == 0;
		}
	}
	return false;
}
} // namespace

TEST_GROUP(Fm18pGate){};

TEST(Fm18pGate, thereAreThirtyTwoFactoryTonesAndSoundtrackIsOne) {
	LONGS_EQUAL(32, sizeof fm18p_gate_expected / sizeof fm18p_gate_expected[0]);
	bool soundtrack = false;
	for (int i = 0; i < 32; i++) {
		store_patch patch;
		CHECK_TEXT(factoryTone(i, &patch), fm18p_gate_expected[i].id);
		soundtrack = soundtrack || !std::strcmp(patch.name, "SOUNDTRACK");
	}
	CHECK(soundtrack);
}

// Byte for byte, in the audio routine's usual block (32 frames), its largest (128) and an odd one: fm1-8p's own
// reference was rendered 64 at a time.
TEST(Fm18pGate, everyFactoryTonePlaysAsFm18pItselfPlaysItWhateverTheBlockSize) {
	for (uint32_t block : {32u, 128u, 7u}) {
		for (int i = 0; i < 32; i++) {
			store_patch patch;
			CHECK(factoryTone(i, &patch));
			int32_t peak = 0;
			uint64_t hash = fm18p_gate_play(&engine, &patch, block, &peak);
			std::string where = std::string(fm18p_gate_expected[i].id) + " at block " + std::to_string(block);
			CHECK_TEXT(hash == fm18p_gate_expected[i].hash, where.c_str());
			LONGS_EQUAL_TEXT(fm18p_gate_expected[i].peak, peak, where.c_str());
		}
	}
}

// The gate is not a silence check that passes on nothing: every tone makes sound in the script.
TEST(Fm18pGate, everyFactoryToneSounds) {
	for (const auto& expected : fm18p_gate_expected) {
		CHECK_TEXT(expected.peak > 1000, expected.id);
	}
}
