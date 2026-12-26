// FM1-8P as a hosted engine, through the seam a Sound will play it through (deluge/hosted/hosted_engine.h).
#include "CppUTest/TestHarness.h"
#include "hosted_engine.h"
#include <span>
#include <cstddef>
#include <cstdint>
#define private public // the tests below read Fm18p::engine_ to drive a twin engine through fm1-8p's own calls
#include "fm18p_hosted.h"
#undef private
#include "hosted_slot.h"
#include "fm18p_vector_expected.h"
#include "fm18p_vector_records.h"
#include "processing/sound/synth_mode_traits.h"
#include "util/functions.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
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
	LONGS_EQUAL(6, engine.soundRevision());
}


// renderAdd is fm1-8p's own fm_engine_render_add (Q8.24, before the soft clip) at this seam's level: a twin engine
// made and played the same way, its mix taken straight from fm_engine_render_add, shifted to the level of
// kOutputShift (the header of fm1_8p.h: int16 full scale is 2^23 there, 2^(15 + kOutputShift) here), is the same to
// the bit, whatever the blocks.
TEST(Fm18pHosted, renderAddIsTheEnginesRenderAddAtTheSeamsLevel) {
	static_assert(hosted::Fm18p::kOutputShift >= 8, "the engine's Q8.24 mix is shifted left by kOutputShift - 8");
	constexpr int shift = hosted::Fm18p::kOutputShift - 8;
	for (int32_t tone : {0, 16, 23, 30}) {
		hosted::Fm18p* ours = new hosted::Fm18p();
		hosted::Fm18p* twin = new hosted::Fm18p();
		CHECK(ours->loadFactoryTone(tone));
		CHECK(twin->loadFactoryTone(tone));
		for (int32_t note : {40, 47, 52, 59, 64, 71}) {
			ours->noteOn(note, 120);
			fm_engine_note_on(&twin->engine_, static_cast<uint8_t>(note), 120);
		}
		std::vector<int32_t> got(2 * 9000, 0);
		for (size_t at = 0; at < 9000; at += 100) { // blocks that are not the engine's own
			ours->renderAdd(&got[2 * at], std::min<size_t>(100, 9000 - at));
		}
		std::vector<int32_t> want(2 * 9000, 0);
		for (size_t at = 0; at < 9000; at += 64) {
			size_t n = std::min<size_t>(64, 9000 - at);
			fm_engine_render_add(&twin->engine_, &want[2 * at], static_cast<uint32_t>(n));
		}
		for (size_t i = 0; i < want.size(); i++) {
			if (got[i] != want[i] * (1 << shift)) {
				char text[64];
				std::snprintf(text, sizeof text, "tone %d, first difference at sample %zu", static_cast<int>(tone), i);
				FAIL(text);
			}
		}
		delete ours;
		delete twin;
	}
}

// What changed for the ear against the int16 path before it (fm_engine_render, then times 2^kOutputShift): the same
// samples, but not rounded to int16 steps, and not soft clipped. Under the soft clip's knee the two are within one
// int16 step; above it only the old one is bent.
TEST(Fm18pHosted, belowTheSoftClipsKneeTheLevelIsThatOfTheInt16PathToWithinOneStep) {
	for (int32_t tone : {0, 16, 23, 30}) {
		hosted::Fm18p* ours = new hosted::Fm18p();
		hosted::Fm18p* old = new hosted::Fm18p();
		CHECK(ours->loadFactoryTone(tone));
		CHECK(old->loadFactoryTone(tone));
		for (int32_t note : {48, 55, 60, 64}) {
			ours->noteOn(note, 100);
			fm_engine_note_on(&old->engine_, static_cast<uint8_t>(note), 100);
		}
		std::vector<int32_t> got(2 * 9000, 0);
		ours->renderAdd(got.data(), 9000);
		int32_t worst = 0;
		for (size_t at = 0; at < 9000; at += 64) {
			size_t n = std::min<size_t>(64, 9000 - at);
			int16_t block[2 * 64];
			fm_engine_render(&old->engine_, block, static_cast<uint32_t>(n));
			for (size_t i = 0; i < 2 * n; i++) {
				if (std::abs(block[i]) < 20000) { // well under the knee (-2.85 dBFS, about 23600)
					worst = std::max(worst, std::abs(got[2 * at + i] - block[i] * (1 << hosted::Fm18p::kOutputShift)));
				}
			}
		}
		CHECK_TEXT(worst <= (1 << hosted::Fm18p::kOutputShift), "within one int16 step");
		delete ours;
		delete old;
	}
}

// sounding() ends FM_RENDER_ADD_TAIL frames after the voices (fm1_8p.h: from then on every sample the engine adds is
// exactly 0), at the first block edge, and what follows is exactly silence.
TEST(Fm18pHosted, soundingEndsTheEnginesTailFramesAfterItsVoicesDo) {
	for (int32_t tone : {0, 16, 23, 30}) {
		hosted::Fm18p* ours = new hosted::Fm18p();
		hosted::Fm18p* twin = new hosted::Fm18p();
		CHECK(ours->loadFactoryTone(tone));
		CHECK(twin->loadFactoryTone(tone));
		ours->noteOn(60, 100);
		fm_engine_note_on(&twin->engine_, 60, 100);
		std::vector<int32_t> out(2 * 64);
		auto step = [&] {
			std::fill(out.begin(), out.end(), 0);
			ours->renderAdd(out.data(), 64);
			std::vector<int32_t> mix(2 * 64, 0);
			fm_engine_render_add(&twin->engine_, mix.data(), 64);
		};
		for (int i = 0; i < 400; i++) {
			step();
		}
		ours->noteOff(60);
		fm_engine_note_off(&twin->engine_, 60);
		size_t frames = 0, voicesEnd = 0, soundingEnd = 0;
		for (; frames < 60 * 44100 && soundingEnd == 0; frames += 64) {
			step();
			if (voicesEnd == 0 && fm_engine_active_voices(&twin->engine_) == 0) {
				voicesEnd = frames + 64;
			}
			if (!ours->sounding()) {
				soundingEnd = frames + 64;
			}
		}
		CHECK(voicesEnd != 0 && soundingEnd != 0);
		CHECK_TEXT(soundingEnd >= voicesEnd + FM_RENDER_ADD_TAIL, "not before the tail has run");
		CHECK_TEXT(soundingEnd <= voicesEnd + FM_RENDER_ADD_TAIL + 64, "and at the first block edge after it");
		for (int i = 0; i < 700; i++) {
			step();
			for (int32_t v : out) {
				LONGS_EQUAL(0, v);
			}
		}
		delete ours;
		delete twin;
	}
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

// There is no synth mode for a hosted engine: the engines are a table on this side, named in files and in the synth
// mode menu, and a hosted sound is in the Deluge's FM mode. What hosting relies on the FM mode for is pinned here, so
// an upstream change to what FM means fails this test: no noise, osc types or samples on such a sound. (The Deluge's
// filters are per Voice, and a hosted sound has none.)
TEST(Fm18pHosted, theEnginesAreATableAndAHostedSoundIsInTheFmMode) {
	LONGS_EQUAL(6, hosted::kNumEngines);
	CHECK(hosted::kindOfSavedName("fm1-8p") == hosted::Kind::FM1_8P);
	CHECK(hosted::kindOfSavedName("303") == hosted::Kind::BASS_303);
	STRCMP_EQUAL("303", hosted::infoOf(hosted::Kind::BASS_303)->menuName);
	CHECK(hosted::kindOfSavedName("mini") == hosted::Kind::MINI);
	STRCMP_EQUAL("MINI", hosted::infoOf(hosted::Kind::MINI)->menuName);
	CHECK(hosted::kindOfSavedName("drum") == hosted::Kind::DRUM);
	STRCMP_EQUAL("DRUM", hosted::infoOf(hosted::Kind::DRUM)->menuName);
	CHECK(hosted::kindOfSavedName("rxl") == hosted::Kind::RXL);
	STRCMP_EQUAL("RXL", hosted::infoOf(hosted::Kind::RXL)->menuName);
	CHECK(hosted::kindOfSavedName("m24") == hosted::Kind::M24);
	STRCMP_EQUAL("M24", hosted::infoOf(hosted::Kind::M24)->menuName);
	for (const char* unknown : {"", "fm18p", "FM1-8P", "open303", "fm1-8p "}) {
		CHECK(hosted::kindOfSavedName(unknown) == hosted::Kind::NONE);
	}
	CHECK(hosted::kindOfSavedName(nullptr) == hosted::Kind::NONE);
	STRCMP_EQUAL("FM1-8P", hosted::infoOf(hosted::Kind::FM1_8P)->menuName);
	POINTERS_EQUAL(nullptr, hosted::infoOf(hosted::Kind::NONE));

	LONGS_EQUAL(5, kNumSynthModes); // no mode was added
	CHECK_FALSE(synth_mode::hasNoise(SynthMode::FM));
	CHECK_FALSE(synth_mode::oscTypeApplies(SynthMode::FM));
	CHECK_FALSE(synth_mode::allowsSampleOscillators(SynthMode::FM));
}

// The synth mode menu's options: the Deluge's modes at their own numbers up to `at`, then one option an engine, then
// the Deluge's later modes; and back
TEST(Fm18pHosted, theMenuMapsItsOptionsToAModeAndAnEngine) {
	const int32_t at = util::to_underlying(SynthMode::PHYSICAL);
	const int32_t fm = util::to_underlying(SynthMode::FM);
	const int32_t n = hosted::kNumEngines;
	for (int32_t mode = 0; mode < kNumSynthModes; mode++) {
		const int32_t option = hosted::menu::optionOf(mode, hosted::Kind::NONE, at);
		LONGS_EQUAL(mode < at ? mode : mode + n, option);
		LONGS_EQUAL(mode, hosted::menu::modeOf(option, at, fm));
		CHECK(hosted::menu::kindOf(option, at) == hosted::Kind::NONE);
	}
	const int32_t option = hosted::menu::optionOf(fm, hosted::Kind::FM1_8P, at);
	LONGS_EQUAL(at, option);
	LONGS_EQUAL(fm, hosted::menu::modeOf(option, at, fm));
	CHECK(hosted::menu::kindOf(option, at) == hosted::Kind::FM1_8P);

	std::vector<std::string_view> options{"SUB", "FM", "RING", "VA", "PHYS"};
	hosted::menu::addNames(options, at);
	LONGS_EQUAL(5 + n, options.size());
	CHECK(options[at] == "FM1-8P");
	CHECK(options.back() == "PHYS");
}

// A "hosted..." tag of a file: the engine by name, its record, and anything else skipped
TEST(Fm18pHosted, theSlotReadsAFilesHostedTags) {
	char scratch[hosted::Slot::kMaxRecordText];
	hosted::Slot slot;
	CHECK(slot.kind() == hosted::Kind::NONE);
	STRCMP_EQUAL("", slot.savedName());
	CHECK(slot.readTag("hostedEngine", "fm1-8p"));
	STRCMP_EQUAL("fm1-8p", slot.savedName());
	STRCMP_EQUAL("SOUNDTRACK", slot->name());
	CHECK(slot.readTag("hostedRecord", hosted::Fm18p::factoryToneHex(0)));
	STRCMP_EQUAL("PIANO 1", slot->name());
	CHECK(slot.readTag("hostedVoices", "99"));
	CHECK(slot.readTag("hostedControl3", "0x12345678"));
	CHECK(slot.readTag("hostedSoundRevision", "42"));
	STRCMP_EQUAL("PIANO 1", slot->name());
	LONGS_EQUAL(6, slot.savedVoices());
	LONGS_EQUAL(6, slot.savedSoundRevision());
	STRCMP_EQUAL(hosted::Fm18p::factoryToneHex(0), slot.savedRecord(scratch));
	CHECK_FALSE(slot.readTag("hostedEngine", "something else")); // a named engine this build lacks: none
	CHECK_FALSE(slot.readTag(nullptr, "x"));
	CHECK_FALSE(slot.readTag("hostedRecord", nullptr));
}

// A record the engine can't read never turns into the default silently: the engine plays its first sound, the text
// is kept and saved again as it was, and it is counted
TEST(Fm18pHosted, aRecordTheEngineCantReadIsKeptAndSavedAgain) {
	char scratch[hosted::Slot::kMaxRecordText];
	for (const char* damaged : {"", "zz", "c001", "c0015049414e4f2031000000", "not a record at all"}) {
		for (bool recordFirst : {false, true}) {
			hosted::Slot slot;
			const uint32_t before = hosted::Slot::unreadRecords();
			if (recordFirst) {
				slot.readTag("hostedRecord", damaged);
			}
			CHECK(slot.readTag("hostedEngine", "fm1-8p"));
			if (!recordFirst) {
				slot.readTag("hostedRecord", damaged);
			}
			LONGS_EQUAL_TEXT(before + 1, hosted::Slot::unreadRecords(), damaged);
			STRCMP_EQUAL("SOUNDTRACK", slot->name());
			STRCMP_EQUAL_TEXT(damaged, slot.savedRecord(scratch), damaged);
			STRCMP_EQUAL("fm1-8p", slot.savedName());

			// a good record after it, or the engine chosen anew, and the kept text is gone
			if (recordFirst) {
				CHECK(slot.readTag("hostedRecord", hosted::Fm18p::factoryToneHex(3)));
				STRCMP_EQUAL(hosted::Fm18p::factoryToneHex(3), slot.savedRecord(scratch));
			}
			else {
				slot.set(hosted::Kind::FM1_8P);
				STRCMP_EQUAL(hosted::Fm18p::factoryToneHex(16), slot.savedRecord(scratch));
			}
		}
	}
}

// An engine this build doesn't have (a later DeluQ's): no engine, and its name, record, revision and voice count
// are kept as the file said them, to be written back. A sound chosen here drops them.
TEST(Fm18pHosted, anUnknownEnginesTagsAreKeptForTheNextSave) {
	char scratch[hosted::Slot::kMaxRecordText];
	hosted::Slot slot;
	CHECK_FALSE(slot.saved());
	POINTERS_EQUAL(nullptr, slot.savedRecord(scratch));
	LONGS_EQUAL(-1, slot.savedSoundRevision());
	const std::string longRecord(3000, 'e'); // longer than any record of ours
	CHECK_FALSE(slot.readTag("hostedEngine", "open303"));
	CHECK_FALSE(slot.readTag("hostedRecord", longRecord.c_str()));
	CHECK_FALSE(slot.readTag("hostedSoundRevision", "7"));
	CHECK_FALSE(slot.readTag("hostedVoices", "1"));
	CHECK_FALSE(slot);
	CHECK(slot.kind() == hosted::Kind::NONE);
	CHECK(slot.saved());
	STRCMP_EQUAL("open303", slot.savedName());
	STRCMP_EQUAL(longRecord.c_str(), slot.savedRecord(scratch));
	LONGS_EQUAL(7, slot.savedSoundRevision());
	LONGS_EQUAL(1, slot.savedVoices());

	// inside the audio routine nothing of it is read or dropped
	const uint32_t before = hosted::Slot::refusedSets();
	{
		hosted::InAudioRoutine inRoutine;
		slot.readTag("hostedRecord", "ff");
		slot.set(hosted::Kind::NONE);
		LONGS_EQUAL(before + 2, hosted::Slot::refusedSets());
	}
	STRCMP_EQUAL(longRecord.c_str(), slot.savedRecord(scratch));

	slot.set(hosted::Kind::NONE); // the sound left the FM mode, or a mode was chosen in the menu
	CHECK_FALSE(slot.saved());
	STRCMP_EQUAL("", slot.savedName());

	// with an engine, the saved form is the engine's own
	slot.readTag("hostedEngine", "open303");
	slot.set(hosted::Kind::FM1_8P);
	STRCMP_EQUAL("fm1-8p", slot.savedName());
	LONGS_EQUAL(6, slot.savedSoundRevision());
	LONGS_EQUAL(6, slot.savedVoices());
	STRCMP_EQUAL(hosted::Fm18p::factoryToneHex(16), slot.savedRecord(scratch));
}

// A record written before its engine's name still loads
TEST(Fm18pHosted, aRecordBeforeItsEnginesNameStillLoads) {
	hosted::Slot slot;
	CHECK_FALSE(slot.readTag("hostedRecord", hosted::Fm18p::factoryToneHex(0)));
	CHECK(slot.readTag("hostedEngine", "fm1-8p"));
	STRCMP_EQUAL("PIANO 1", slot->name());
	CHECK(slot.saved());
}
