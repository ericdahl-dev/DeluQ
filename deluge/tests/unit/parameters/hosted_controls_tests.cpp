// The live controls of a hosted engine (deluge/hosted/hosted_engine.h): the curves between a position and a value,
// FM1-8P's eight behind the seam, and the Slot's rule that an unset control plays the record.
#include "CppUTest/TestHarness.h"
#include "bass303/open303_hosted.h"
#include "control_curves.h"
#include "fm18p_hosted.h"
#include "fm18p_vector_records.h"
#include "hosted_slot.h"
#include <array>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace {
using hosted::Fm18p;
namespace curve = hosted::curve;

Fm18p* fresh(int which = 0) {
	// An fm_engine is about 9 KiB: static storage, made anew for each test
	alignas(Fm18p) static unsigned char storage[2][sizeof(Fm18p)];
	return new (storage[which]) Fm18p();
}

// The position of a knob's step, 0 to 128, as the Deluge has it
int32_t knob(int32_t step) {
	const int64_t position = INT32_MIN + (static_cast<int64_t>(step) << 25);
	return position > INT32_MAX ? INT32_MAX : static_cast<int32_t>(position);
}

bool loadVector(Fm18p& engine, const char* hex) {
	uint8_t record[PATCH_REC_BYTES];
	const size_t n = hosted::hexToRecord(hex, record);
	return n != 0 && engine.load(std::span<const uint8_t>(record, n));
}

// Three notes, then `blocks` blocks of 128 frames with `each` called before each
template <typename Each>
std::vector<int32_t> played(hosted::Engine& engine, int blocks, Each each) {
	std::vector<int32_t> out;
	for (int note : {48, 60, 64}) {
		engine.noteOn(note, 100);
	}
	for (int block = 0; block < blocks; block++) {
		each(block);
		int32_t buffer[256] = {};
		engine.renderAdd(buffer, 128);
		out.insert(out.end(), buffer, buffer + 256);
	}
	return out;
}
std::vector<int32_t> played(hosted::Engine& engine, int blocks) {
	return played(engine, blocks, [](int) {});
}

// The largest step from one left sample to the next, in the engine's int16 units
long largestJump(const std::vector<int32_t>& out) {
	long most = 0;
	for (size_t i = 2; i < out.size(); i += 2) {
		most = std::max(most, std::labs(static_cast<long>(out[i]) - out[i - 2]) >> Fm18p::kOutputShift);
	}
	return most;
}

std::string text(const hosted::Engine& engine, int32_t control, int32_t position) {
	char shown[16];
	engine.controlText(control, position, shown);
	return shown;
}
} // namespace

TEST_GROUP(HostedControls){};

// Every whole value of each range has a position that gives exactly it back: a preset's values can be positions
TEST(HostedControls, everyWholeValueHasAPositionThatGivesItBack) {
	for (int32_t value = 0; value <= 14400; value++) {
		LONGS_EQUAL(value, curve::linear(curve::linearPosition(value, 0, 14400), 0, 14400));
	}
	for (int32_t value = -16400; value <= 16400; value++) {
		LONGS_EQUAL(value, curve::linear(curve::linearPosition(value, -16400, 16400), -16400, 16400));
	}
	for (int32_t value = 0; value <= 40000; value++) {
		LONGS_EQUAL(value, curve::table(curve::tablePosition(value, curve::kAttackMs), curve::kAttackMs));
	}
	for (int32_t value = 0; value <= 32000; value++) {
		LONGS_EQUAL(value, curve::table(curve::tablePosition(value, curve::kDecayMs), curve::kDecayMs));
	}
	for (int32_t choices = 1; choices <= 8; choices++) {
		for (int32_t value = 0; value < choices; value++) {
			LONGS_EQUAL(value, curve::choice(curve::choicePosition(value, choices), choices));
		}
	}
	for (int32_t first = 0; first <= 1000; first += 7) {
		for (int32_t second = 0; second <= 1000; second++) {
			const int32_t loud = std::max(first, second);
			const curve::Pair levels = curve::balance(curve::balancePosition({first, second}), loud);
			if (loud > 0) {
				LONGS_EQUAL(first, levels.first);
				LONGS_EQUAL(second, levels.second);
			}
		}
	}
	// out of range: the nearest end
	LONGS_EQUAL(INT32_MIN, curve::linearPosition(-5, 0, 1000));
	LONGS_EQUAL(INT32_MAX, curve::linearPosition(1001, 0, 1000));
	LONGS_EQUAL(INT32_MAX, curve::tablePosition(50000, curve::kAttackMs));
}

// A higher position never gives a lower value; the ends give the range's ends; a knob's step gives its table entry
TEST(HostedControls, theCurvesRiseAndReachBothEnds) {
	int32_t before[5] = {INT32_MIN, INT32_MIN, INT32_MIN, INT32_MIN, INT32_MIN};
	for (int64_t position = INT32_MIN; position <= INT32_MAX; position += 104729) {
		const int32_t p = static_cast<int32_t>(position);
		const int32_t now[5] = {curve::linear(p, 0, 14400), curve::linear(p, -16400, 16400),
		                        curve::table(p, curve::kAttackMs), curve::table(p, curve::kDecayMs), curve::choice(p, 4)};
		for (int i = 0; i < 5; i++) {
			CHECK(now[i] >= before[i]);
			before[i] = now[i];
		}
		const curve::Pair levels = curve::balance(p, 1000);
		CHECK(levels.first == 1000 || levels.second == 1000);
	}
	LONGS_EQUAL(0, curve::linear(INT32_MIN, 0, 14400));
	LONGS_EQUAL(14400, curve::linear(INT32_MAX, 0, 14400));
	LONGS_EQUAL(-16400, curve::linear(INT32_MIN, -16400, 16400));
	LONGS_EQUAL(0, curve::linear(0, -16400, 16400));
	LONGS_EQUAL(16400, curve::linear(INT32_MAX, -16400, 16400));
	LONGS_EQUAL(0, curve::choice(INT32_MIN, 4));
	LONGS_EQUAL(3, curve::choice(INT32_MAX, 4));
	for (int32_t step = 0; step <= 128; step++) {
		LONGS_EQUAL(curve::kAttackMs[step], curve::table(knob(step), curve::kAttackMs));
		LONGS_EQUAL(curve::kDecayMs[step], curve::table(knob(step), curve::kDecayMs));
		if (step > 0) {
			CHECK(curve::kAttackMs[step] > curve::kAttackMs[step - 1]);
			CHECK(curve::kDecayMs[step] > curve::kDecayMs[step - 1]);
		}
	}
	LONGS_EQUAL(40000, curve::kAttackMs[128]);
	LONGS_EQUAL(32000, curve::kDecayMs[128]);
	LONGS_EQUAL(704, curve::kAttackMs[64]); // halfway: about 0.7 s and 0.5 s
	LONGS_EQUAL(502, curve::kDecayMs[64]);
	LONGS_EQUAL(1000, curve::balance(INT32_MIN, 1000).first);
	LONGS_EQUAL(0, curve::balance(INT32_MIN, 1000).second);
	LONGS_EQUAL(1000, curve::balance(0, 1000).first);
	LONGS_EQUAL(1000, curve::balance(0, 1000).second);
	LONGS_EQUAL(0, curve::balance(INT32_MAX, 1000).first);
	LONGS_EQUAL(1000, curve::balance(INT32_MAX, 1000).second);
	LONGS_EQUAL(440000, curve::milliHzOfCents(6900));
}

// For each of fm1-8p's 40 frozen records: every control set to where the record has it leaves every engine param as
// the record has it and the same bytes coming out, and that position is never the Slot's "unset" marker
TEST(HostedControls, aControlAtTheRecordsPositionPlaysExactlyTheRecord) {
	for (const auto& vector : fm18p_vector_records) {
		Fm18p& bare = *fresh(0);
		Fm18p& set = *fresh(1);
		CHECK_TEXT(loadVector(bare, vector.hex), vector.id);
		CHECK_TEXT(loadVector(set, vector.hex), vector.id);
		for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
			const int32_t position = set.patchPosition(control);
			CHECK_TEXT(position != hosted::Slot::kUnset, vector.id);
			set.setControl(control, position);
		}
		for (int32_t id = 0; id < set.paramCount(); id++) {
			LONGS_EQUAL_TEXT(bare.param(id), set.playing(id), vector.id);
			LONGS_EQUAL_TEXT(bare.param(id), set.param(id), vector.id);
		}
		CHECK_TEXT(played(bare, 40) == played(set, 40), vector.id);
	}
}

// The controls lie on top of the record: with all eight moved, the sound is another and save() still gives the
// loaded record, byte for byte; a new record clears them
TEST(HostedControls, movingEveryControlChangesTheSoundAndNotTheRecord) {
	for (int32_t tone : {0, 9, 16, 31}) {
		Fm18p& bare = *fresh(0);
		Fm18p& moved = *fresh(1);
		CHECK(bare.loadFactoryTone(tone));
		CHECK(moved.loadFactoryTone(tone));
		for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
			moved.setControl(control, knob(20 + 11 * control));
		}
		uint8_t before[PATCH_REC_BYTES];
		uint8_t after[PATCH_REC_BYTES];
		const size_t n = bare.save(before);
		LONGS_EQUAL(n, moved.save(after));
		MEMCMP_EQUAL(before, after, n);
		LONGS_EQUAL(bare.param(FM_PARAM_FILTER_CUTOFF_CENTS), moved.param(FM_PARAM_FILTER_CUTOFF_CENTS));
		CHECK(moved.playing(FM_PARAM_FILTER_CUTOFF_CENTS) != bare.playing(FM_PARAM_FILTER_CUTOFF_CENTS));
		CHECK(played(bare, 40) != played(moved, 40));

		// the same record loaded again: bare
		CHECK(moved.load(std::span<const uint8_t>(before, n)));
		for (int32_t id = 0; id < moved.paramCount(); id++) {
			LONGS_EQUAL(moved.param(id), moved.playing(id));
		}
	}
}

// What each control is: its engine param and range, as Eric chose them (loudness envelope; a fade between the
// oscillators; all four chorus settings)
TEST(HostedControls, fm18psEightControls) {
	Fm18p& engine = *fresh();
	const char* names[] = {"CUTOFF", "RES", "ENV AMT", "ATTACK", "DECAY", "RELEASE", "OSC MIX", "CHORUS"};
	for (int32_t control = 0; control < 8; control++) {
		STRCMP_EQUAL(names[control], engine.controlInfo(control).name);
		CHECK(std::strlen(engine.controlInfo(control).name) <= 8);
	}
	CHECK(engine.controlInfo(Fm18p::kEnvAmount).bipolar);
	CHECK(engine.controlInfo(Fm18p::kOscMix).bipolar);
	CHECK_FALSE(engine.controlInfo(Fm18p::kCutoff).bipolar);
	LONGS_EQUAL(4, engine.controlInfo(Fm18p::kChorus).choices);
	LONGS_EQUAL(0, engine.controlInfo(Fm18p::kCutoff).choices);
	STRCMP_EQUAL("", engine.controlInfo(8).name);
	STRCMP_EQUAL("", engine.controlInfo(-1).name);

	const struct {
		int32_t control;
		uint16_t param;
		int32_t bottom, top;
	} ranges[] = {
	    {Fm18p::kCutoff, FM_PARAM_FILTER_CUTOFF_CENTS, 0, 14400},
	    {Fm18p::kResonance, FM_PARAM_FILTER_RESONANCE, 0, 1000},
	    {Fm18p::kEnvAmount, FM_PARAM_FILTER_ENV_AMOUNT_CENTS, -16400, 16400},
	    {Fm18p::kAttack, FM_PARAM_AMP_ATTACK_MS, 0, 40000},
	    {Fm18p::kDecay, FM_PARAM_AMP_DECAY_MS, 0, 32000},
	    {Fm18p::kRelease, FM_PARAM_AMP_RELEASE_MS, 0, 32000},
	    {Fm18p::kChorus, FM_PARAM_CHORUS_MODE, 0, 3},
	};
	for (const auto& range : ranges) {
		engine.setControl(range.control, INT32_MIN);
		LONGS_EQUAL(range.bottom, engine.playing(range.param));
		engine.setControl(range.control, INT32_MAX);
		LONGS_EQUAL(range.top, engine.playing(range.param));
	}
	// the filter's own envelope times are not the knobs': the loudness envelope's are
	LONGS_EQUAL(engine.param(FM_PARAM_FILTER_ENV_ATTACK_MS), engine.playing(FM_PARAM_FILTER_ENV_ATTACK_MS));
	LONGS_EQUAL(engine.param(FM_PARAM_FILTER_ENV_DECAY_MS), engine.playing(FM_PARAM_FILTER_ENV_DECAY_MS));
	LONGS_EQUAL(engine.param(FM_PARAM_FILTER_ENV_RELEASE_MS), engine.playing(FM_PARAM_FILTER_ENV_RELEASE_MS));

	// the fade: the louder of the record's two levels is the level of whichever oscillator is up
	engine.setParam(FM_PARAM_OSC1_LEVEL, 600);
	engine.setParam(FM_PARAM_OSC2_LEVEL, 900);
	engine.setControl(Fm18p::kOscMix, INT32_MIN);
	LONGS_EQUAL(900, engine.playing(FM_PARAM_OSC1_LEVEL));
	LONGS_EQUAL(0, engine.playing(FM_PARAM_OSC2_LEVEL));
	engine.setControl(Fm18p::kOscMix, 0);
	LONGS_EQUAL(900, engine.playing(FM_PARAM_OSC1_LEVEL));
	LONGS_EQUAL(900, engine.playing(FM_PARAM_OSC2_LEVEL));
	engine.setControl(Fm18p::kOscMix, INT32_MAX);
	LONGS_EQUAL(0, engine.playing(FM_PARAM_OSC1_LEVEL));
	LONGS_EQUAL(900, engine.playing(FM_PARAM_OSC2_LEVEL));
	engine.setControl(Fm18p::kOscMix, engine.patchPosition(Fm18p::kOscMix));
	LONGS_EQUAL(600, engine.playing(FM_PARAM_OSC1_LEVEL));
	LONGS_EQUAL(900, engine.playing(FM_PARAM_OSC2_LEVEL));

	// a record's param changed under a live control: the control goes on playing its position
	engine.setControl(Fm18p::kResonance, INT32_MAX);
	engine.setParam(FM_PARAM_FILTER_RESONANCE, 123);
	LONGS_EQUAL(123, engine.param(FM_PARAM_FILTER_RESONANCE));
	LONGS_EQUAL(1000, engine.playing(FM_PARAM_FILTER_RESONANCE));
}

// What the screen shows
TEST(HostedControls, fm18psControlTexts) {
	Fm18p& engine = *fresh(); // SOUNDTRACK
	STRCMP_EQUAL("8 Hz", text(engine, Fm18p::kCutoff, INT32_MIN).c_str());
	STRCMP_EQUAL("523 Hz", text(engine, Fm18p::kCutoff, 0).c_str());
	STRCMP_EQUAL("4.18 kHz", text(engine, Fm18p::kCutoff, 1 << 30).c_str());
	STRCMP_EQUAL("OPEN", text(engine, Fm18p::kCutoff, INT32_MAX).c_str());
	STRCMP_EQUAL("0 %", text(engine, Fm18p::kResonance, INT32_MIN).c_str());
	STRCMP_EQUAL("50 %", text(engine, Fm18p::kResonance, 0).c_str());
	STRCMP_EQUAL("100 %", text(engine, Fm18p::kResonance, INT32_MAX).c_str());
	STRCMP_EQUAL("-100 %", text(engine, Fm18p::kEnvAmount, INT32_MIN).c_str());
	STRCMP_EQUAL("0 %", text(engine, Fm18p::kEnvAmount, 0).c_str());
	STRCMP_EQUAL("+50 %", text(engine, Fm18p::kEnvAmount, 1 << 30).c_str());
	STRCMP_EQUAL("+100 %", text(engine, Fm18p::kEnvAmount, INT32_MAX).c_str());
	STRCMP_EQUAL("0 ms", text(engine, Fm18p::kAttack, INT32_MIN).c_str());
	STRCMP_EQUAL("704 ms", text(engine, Fm18p::kAttack, 0).c_str());
	STRCMP_EQUAL("5.02 s", text(engine, Fm18p::kAttack, 1 << 30).c_str());
	STRCMP_EQUAL("40.0 s", text(engine, Fm18p::kAttack, INT32_MAX).c_str());
	STRCMP_EQUAL("502 ms", text(engine, Fm18p::kDecay, 0).c_str());
	STRCMP_EQUAL("32.0 s", text(engine, Fm18p::kRelease, INT32_MAX).c_str());
	STRCMP_EQUAL("OFF", text(engine, Fm18p::kChorus, INT32_MIN).c_str());
	STRCMP_EQUAL("I", text(engine, Fm18p::kChorus, -(1 << 30)).c_str());
	STRCMP_EQUAL("II", text(engine, Fm18p::kChorus, 0).c_str());
	STRCMP_EQUAL("FAST", text(engine, Fm18p::kChorus, INT32_MAX).c_str());
	STRCMP_EQUAL("", text(engine, 8, 0).c_str());
	for (int32_t control = 0; control < 8; control++) {
		for (int32_t step = 0; step <= 128; step++) {
			const std::string shown = text(engine, control, knob(step));
			CHECK(!shown.empty() && shown.size() <= 12);
		}
		char tiny[3];
		engine.controlText(control, 0, tiny); // too little room: cut, closed, never past the end
		CHECK(std::strlen(tiny) <= 2);
		engine.controlText(control, 0, std::span<char>{});
	}

	// the oscillators: each one's level, and "--" with both at nothing
	engine.setParam(FM_PARAM_OSC1_LEVEL, 1000);
	engine.setParam(FM_PARAM_OSC2_LEVEL, 500);
	STRCMP_EQUAL("1:100 2:0", text(engine, Fm18p::kOscMix, INT32_MIN).c_str());
	STRCMP_EQUAL("1:100 2:50", text(engine, Fm18p::kOscMix, engine.patchPosition(Fm18p::kOscMix)).c_str());
	STRCMP_EQUAL("1:0 2:100", text(engine, Fm18p::kOscMix, INT32_MAX).c_str());
	engine.setParam(FM_PARAM_OSC1_LEVEL, 0);
	engine.setParam(FM_PARAM_OSC2_LEVEL, 0);
	STRCMP_EQUAL("--", text(engine, Fm18p::kOscMix, 0).c_str());

	// with the amp as a gate the loudness envelope's times shape nothing, and the screen says so
	engine.setParam(FM_PARAM_AMP_GATE, 1);
	STRCMP_EQUAL("GATE", text(engine, Fm18p::kAttack, 0).c_str());
	STRCMP_EQUAL("GATE", text(engine, Fm18p::kDecay, 0).c_str());
	STRCMP_EQUAL("GATE", text(engine, Fm18p::kRelease, 0).c_str());
}

// Turning a control while a note sounds. The engine glides cutoff to a new value (all 32 factory tones have its glide
// on), so a knob moved in coarse steps makes no larger a jump from sample to sample than a sweep moved every block.
// The chorus is a switch and changes at once; its jump is bounded here at what was measured (about 1130 in int16
// units on SOUNDTRACK, where a held chord's own largest is about 300), well under a full-scale click.
TEST(HostedControls, aCoarseCutoffTurnIsAsSmoothAsAFineSweepAndAChorusSwitchIsNoLoudClick) {
	for (int32_t tone : {16, 0, 25}) {
		const int blocks = 690; // 2 s
		Fm18p& fine = *fresh(0);
		CHECK(fine.loadFactoryTone(tone));
		const long sweep = largestJump(played(fine, blocks, [&](int block) {
			fine.setControl(Fm18p::kCutoff, static_cast<int32_t>(INT32_MIN + block * (0xFFFFFFFFll / blocks)));
		}));
		Fm18p& coarse = *fresh(0);
		CHECK(coarse.loadFactoryTone(tone));
		const long steps = largestJump(played(coarse, blocks, [&](int block) {
			if (block % 43 == 0) {
				coarse.setControl(Fm18p::kCutoff, knob(block / 43 * 8));
			}
		}));
		CHECK(sweep > 0);
		CHECK_TEXT(steps <= sweep * 3 / 2, ("tone " + std::to_string(tone)).c_str());

		Fm18p& chorus = *fresh(0);
		CHECK(chorus.loadFactoryTone(tone));
		const long switched = largestJump(played(chorus, blocks, [&](int block) {
			if (block % 100 == 50) {
				chorus.setControl(Fm18p::kChorus, curve::choicePosition((block / 100) % 4, 4));
			}
		}));
		CHECK_TEXT(switched < 6000, ("tone " + std::to_string(tone)).c_str());
	}
}

namespace {
// Another engine behind the seam, with two controls of its own: what the Slot tells an engine, counted
class CountingEngine final : public hosted::Engine {
public:
	void noteOn(int32_t, int32_t) override {}
	void noteOff(int32_t) override {}
	void allNotesOff() override {}
	void allSoundOff() override {}
	void sustainPedal(bool) override {}
	void pitchBend(int32_t) override {}
	[[nodiscard]] int32_t paramCount() const override { return 0; }
	void setParam(int32_t, int32_t) override {}
	[[nodiscard]] int32_t param(int32_t) const override { return 0; }
	void renderAdd(int32_t*, size_t) override {}
	[[nodiscard]] bool sounding() const override { return false; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return 0; }
	size_t save(std::span<uint8_t>) const override { return 0; }
	bool load(std::span<const uint8_t>) override { return false; }
	[[nodiscard]] int32_t soundRevision() const override { return 1; }
	[[nodiscard]] const char* name() const override { return "COUNTING"; }
};
} // namespace

// An engine that says nothing about controls has eight nameless ones that do nothing
TEST(HostedControls, anEngineWithoutControlsHasEightNamelessOnes) {
	CountingEngine engine;
	hosted::Engine& seam = engine;
	for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
		STRCMP_EQUAL("", seam.controlInfo(control).name);
		LONGS_EQUAL(0, seam.patchPosition(control));
		seam.setControl(control, 5);
		STRCMP_EQUAL("", text(seam, control, 0).c_str());
	}
}

// The Slot: an unset control plays the record; a set one plays its position; unset again, the record again; a new
// record is played bare and the controls are then put on top of it again
TEST(HostedControls, theSlotPlaysTheRecordForAnUnsetControl) {
	hosted::Slot slot;
	std::array<int32_t, 8> positions;
	positions.fill(hosted::Slot::kUnset);
	slot.applyControls(positions); // an empty slot: nothing
	slot.set(hosted::Kind::FM1_8P);
	auto& engine = *static_cast<Fm18p*>(slot.get());
	const int32_t records = engine.param(FM_PARAM_FILTER_CUTOFF_CENTS);
	CHECK(records != 14400);

	slot.applyControls(positions);
	for (int32_t id = 0; id < engine.paramCount(); id++) {
		LONGS_EQUAL(engine.param(id), engine.playing(id));
	}
	LONGS_EQUAL(engine.patchPosition(Fm18p::kCutoff), slot.controlPosition(Fm18p::kCutoff, hosted::Slot::kUnset));
	LONGS_EQUAL(77, slot.controlPosition(Fm18p::kCutoff, 77));

	positions[Fm18p::kCutoff] = INT32_MAX;
	slot.applyControls(positions);
	LONGS_EQUAL(14400, engine.playing(FM_PARAM_FILTER_CUTOFF_CENTS));
	LONGS_EQUAL(records, engine.param(FM_PARAM_FILTER_CUTOFF_CENTS));

	// a new record: bare until applied, then the control is on top of it again
	CHECK(slot.loadRecordText(Fm18p::factoryToneHex(0)));
	LONGS_EQUAL(engine.param(FM_PARAM_FILTER_CUTOFF_CENTS), engine.playing(FM_PARAM_FILTER_CUTOFF_CENTS));
	slot.applyControls(positions);
	LONGS_EQUAL(14400, engine.playing(FM_PARAM_FILTER_CUTOFF_CENTS));

	positions[Fm18p::kCutoff] = hosted::Slot::kUnset;
	slot.applyControls(positions);
	LONGS_EQUAL(engine.param(FM_PARAM_FILTER_CUTOFF_CENTS), engine.playing(FM_PARAM_FILTER_CUTOFF_CENTS));

	// the engine chosen anew starts bare too
	positions[Fm18p::kResonance] = INT32_MAX;
	slot.applyControls(positions);
	slot.set(hosted::Kind::NONE);
	slot.set(hosted::Kind::FM1_8P);
	auto& again = *static_cast<Fm18p*>(slot.get());
	LONGS_EQUAL(again.param(FM_PARAM_FILTER_RESONANCE), again.playing(FM_PARAM_FILTER_RESONANCE));
	slot.applyControls(positions);
	LONGS_EQUAL(1000, again.playing(FM_PARAM_FILTER_RESONANCE));
}

// A record the engine couldn't read is kept and saved again (so a sound that didn't load is not lost to the
// default) until a player turns a control: from then the sound is the engine's own with the controls on top, and
// that is what is saved. Automation playing is not a player's turn
TEST(HostedControls, aKeptRecordIsNotSavedOverASoundThePlayerHasTurned) {
	char scratch[hosted::Slot::kMaxRecordText];
	hosted::Slot slot;
	CHECK(slot.readTag("hostedEngine", "fm1-8p"));
	slot.readTag("hostedRecord", "c001");
	STRCMP_EQUAL("c001", slot.savedRecord(scratch));

	std::array<int32_t, 8> positions;
	positions.fill(hosted::Slot::kUnset);
	positions[Fm18p::kCutoff] = INT32_MAX; // as automation, or the file's own params, would have it
	slot.applyControls(positions);
	STRCMP_EQUAL("c001", slot.savedRecord(scratch));

	slot.controlsEdited();
	STRCMP_EQUAL(Fm18p::factoryToneHex(16), slot.savedRecord(scratch)); // SOUNDTRACK, the record's own values
	STRCMP_EQUAL("fm1-8p", slot.savedName());

	// with nothing kept it changes nothing
	hosted::Slot plain;
	plain.set(hosted::Kind::FM1_8P);
	plain.controlsEdited();
	STRCMP_EQUAL(Fm18p::factoryToneHex(16), plain.savedRecord(scratch));
	hosted::Slot empty;
	empty.controlsEdited();
	CHECK_FALSE(empty.saved());
}

// The controls' names in a file, and the marker's rule: unset is the marker with no automation
TEST(HostedControls, theControlsFileNamesAndTheUnsetRule) {
	static_assert(hosted::control::indexOfFileName("hostedControl1") == 0);
	static_assert(hosted::control::indexOfFileName("hostedControl8") == 7);
	static_assert(hosted::control::indexOfFileName("hostedControl9") == -1);
	static_assert(hosted::control::indexOfFileName("hostedControl") == -1);
	static_assert(hosted::control::indexOfFileName("hostedControl10") == -1);
	static_assert(hosted::control::indexOfFileName("hostedRecord") == -1);
	static_assert(hosted::control::indexOfFileName("") == -1);
	static_assert(hosted::Slot::isUnset(hosted::Slot::kUnset, false));
	static_assert(!hosted::Slot::isUnset(hosted::Slot::kUnset, true));
	static_assert(!hosted::Slot::isUnset(0, false));
	hosted::Slot slot;
	CHECK(slot.controlName(0) == nullptr);
	slot.set(hosted::Kind::FM1_8P);
	STRCMP_EQUAL("CUTOFF", slot.controlName(0));
	STRCMP_EQUAL("CHORUS", slot.controlName(7));
	CHECK(slot.controlName(8) == nullptr);
}

// The 303's eight (Open303::kLiveControls): the same seam, its own pots. For each preset, every control at the
// record's position plays the record; moved, the sound is another and save() still gives the record
TEST(HostedControls, the303sEightControlsLieOnTopOfItsRecord) {
	using hosted::Open303;
	const char* names[] = {"CUTOFF", "RES", "ENV MOD", "DECAY", "ACCENT", "DRIVE", "SLIDE", "WAVE"};
	for (int32_t preset = 0; preset < Open303::kPresets; preset++) {
		Open303 engine;
		CHECK(engine.loadPreset(preset));
		uint8_t before[Open303::kRecordBytes];
		LONGS_EQUAL(Open303::kRecordBytes, engine.save(before));
		for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
			STRCMP_EQUAL(names[control], engine.controlInfo(control).name);
			const int32_t position = engine.patchPosition(control);
			CHECK(position != hosted::Slot::kUnset);
			engine.setControl(control, position);
		}
		for (int32_t id = 0; id < Open303::kParamCount; id++) {
			LONGS_EQUAL(Open303::kPreset[preset].pots[id], engine.playing(id));
			LONGS_EQUAL(Open303::kPreset[preset].pots[id], engine.param(id));
		}
		for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
			const int32_t id = Open303::kLiveControls[control];
			engine.setControl(control, INT32_MIN);
			LONGS_EQUAL(0, engine.playing(id));
			engine.setControl(control, INT32_MAX);
			LONGS_EQUAL(Open303::paramMax(id), engine.playing(id));
			LONGS_EQUAL(Open303::kPreset[preset].pots[id], engine.param(id));
		}
		uint8_t after[Open303::kRecordBytes];
		LONGS_EQUAL(Open303::kRecordBytes, engine.save(after));
		MEMCMP_EQUAL(before, after, sizeof before);
		// a pot of the record changed under a live control: the control goes on playing its position
		engine.setParam(Open303::kCutoff, 10);
		LONGS_EQUAL(10, engine.param(Open303::kCutoff));
		LONGS_EQUAL(127, engine.playing(Open303::kCutoff));
		// loaded again, it is bare
		CHECK(engine.load(std::span<const uint8_t>(before, sizeof before)));
		for (int32_t id = 0; id < Open303::kParamCount; id++) {
			LONGS_EQUAL(engine.param(id), engine.playing(id));
		}
	}
	LONGS_EQUAL(2, Open303().controlInfo(7).choices);
	STRCMP_EQUAL("", Open303().controlInfo(8).name);
}

TEST(HostedControls, the303sControlTexts) {
	hosted::Open303 engine;
	STRCMP_EQUAL("314 Hz", text(engine, 0, INT32_MIN).c_str());
	STRCMP_EQUAL("2.39 kHz", text(engine, 0, INT32_MAX).c_str());
	STRCMP_EQUAL("0 %", text(engine, 1, INT32_MIN).c_str());
	STRCMP_EQUAL("100 %", text(engine, 2, INT32_MAX).c_str());
	STRCMP_EQUAL("200 ms", text(engine, 3, INT32_MIN).c_str());
	STRCMP_EQUAL("2.00 s", text(engine, 3, INT32_MAX).c_str());
	STRCMP_EQUAL("100 %", text(engine, 4, INT32_MAX).c_str());
	STRCMP_EQUAL("OFF", text(engine, 5, INT32_MIN).c_str());
	STRCMP_EQUAL("100 %", text(engine, 5, INT32_MAX).c_str());
	STRCMP_EQUAL("2 ms", text(engine, 6, INT32_MIN).c_str());
	STRCMP_EQUAL("360 ms", text(engine, 6, INT32_MAX).c_str());
	STRCMP_EQUAL("SAW", text(engine, 7, INT32_MIN).c_str());
	STRCMP_EQUAL("SQUARE", text(engine, 7, INT32_MAX).c_str());
	STRCMP_EQUAL("", text(engine, 8, 0).c_str());
}

// Through the Slot, as a Sound plays it: unset plays the record, a set control its position
TEST(HostedControls, theSlotAppliesThe303sControls) {
	hosted::Slot slot;
	slot.set(hosted::Kind::BASS_303);
	auto& engine = *static_cast<hosted::Open303*>(slot.get());
	std::array<int32_t, 8> positions;
	positions.fill(hosted::Slot::kUnset);
	slot.applyControls(positions);
	LONGS_EQUAL(engine.param(hosted::Open303::kResonance), engine.playing(hosted::Open303::kResonance));
	positions[1] = INT32_MAX;
	slot.applyControls(positions);
	LONGS_EQUAL(127, engine.playing(hosted::Open303::kResonance));
	STRCMP_EQUAL("RES", slot.controlName(1));
	positions[1] = hosted::Slot::kUnset;
	slot.applyControls(positions);
	LONGS_EQUAL(engine.param(hosted::Open303::kResonance), engine.playing(hosted::Open303::kResonance));
}
