/* SPDX-License-Identifier: GPL-3.0-only */
// Copyright (C) 2012-2026 Erica Synths: the voices of the LXR-02 firmware (LICENSE and NOTICE.md in this folder).
// Modified for DeluQ, 2026-12-25: rewritten in C++ as one hosted engine, PIN.md says from what and what was changed.
//
// RXL: a second drum synth beside DRUM (../drum), for what DRUM has not: metal from oscillators, FM, click attacks.
// One hit at a time, at 44100 Hz, in one of four types:
//
//   TONE          an oscillator whose pitch sweeps down onto PITCH, bent by a second one (FM, which fades with the
//                 sweep) or mixed with it
//   SNARE         filtered noise beside a sweeping oscillator
//   CYMBAL, HAT   an oscillator bent by two others at once, which no harmonic series fits
//
//   each with a click at the hit, a filter, a decay whose curve can be bent, repeats (a flam), and a drive.
//
// Notes: a note-on is a hit, and its key moves the oscillators together (60 plays them as set). Velocity sets the
// level, before the drive. Note-off does nothing, a drum rings out; choke() ends it within 12 ms, allSoundOff() cuts
// it. No pitch bend, no pedal. In a kit each row is its own instance.
//
// Float: single precision only, no double and no libm in what makes the samples, nothing left to denormals but the
// last millisecond of a filter. Built with -ffp-contract=off (and SSE math on a PC), so armhf and x86 make the same
// samples; the unit test pins a hash that both must give. The envelopes move every kBlock frames from the hit with a
// ramp between, so the samples do not depend on how the caller cuts time. The waves are computed once, when the first
// RXL is made, and only read after that. A param or a control changes the sound from the next hit on.
#pragma once

#include "../hosted_engine.h"

namespace hosted {

class Rxl final : public Engine {
public:
	enum Type : uint8_t { kTone, kSnare, kCymbal, kHat, kTypes };
	enum Wave : uint8_t { kSine, kTriangle, kSaw, kSquare, kNoise, kWaves };
	enum Filter : uint8_t { kLow, kHigh, kBand, kNotch, kPeak, kLowClean, kFilterOff, kFilters };
	/// SNAP is a very fast fall of the pitch, STEP a start in the middle of the wave, the others short sounds.
	enum Click : uint8_t { kSnap, kStep, kTick, kKnock, kStick, kClicks };
	enum Param : int32_t {
		// the live controls; places 2, 3, 6 and 7 mean something else in another type
		kPitch,      // 0..127: the main oscillator, as a MIDI note
		kSweep,      // TONE, SNARE: how far above PITCH a hit starts, 0 to 60.5 semitones. CYMBAL, HAT: oscillator 2's note
		kSweepTime,  // TONE, SNARE: 5 ms to 1.3 s. CYMBAL, HAT: oscillator 3's note
		kDecay,      // 10 ms to 5.1 s
		kCutoff,     // 41 Hz to 16.7 kHz
		kColor,      // TONE: oscillator 2's note. SNARE: the noise's rate. CYMBAL, HAT: oscillator 3's amount
		kAmount,     // TONE: FM's amount, or the mix. SNARE: tone to noise. CYMBAL, HAT: oscillator 2's amount
		kClick,      // the click's level
		// the settings
		kDrive,      // 0..127, into a soft limit
		kType,       // Type
		kWave,       // Wave: the main oscillator's
		kWave2,      // Wave
		kWave3,      // Wave; CYMBAL and HAT only
		kMixed,      // TONE: 0 FM, 1 the two mixed
		kAttack,     // 0 none, 1..127: 1 ms to 256 ms
		kSlope,      // 64 a straight decay, below it a fast start and a long tail, above it a held one
		kSweepSlope, // the same for the sweep
		kFilterType, // Filter
		kResonance,  // 0..127
		kFilterDrive, // 0..127, into the filter
		kClickType,  // Click
		kClickPitch, // 64 as made, two octaves each way
		kRepeat,     // 0..7: so many short decays before the real one
		kRepeatTime, // 3 ms to 192 ms each
		kFine,       // the oscillators by -50 to +50 cents, 64 none
		kLevel,      // 0..127, 96 plain
		kParamCount
	};
	static constexpr int32_t kSoundRevision = 1;
	static constexpr size_t kRecordBytes = 4 + kParamCount; // "RXL", a version, the params
	static constexpr int32_t kBlock = 64;
	static int32_t paramMax(int32_t id);

	/// The names go with the type; the places of pitch, decay and filter are DRUM's.
	[[nodiscard]] ControlInfo controlInfo(int32_t control) const override;
	[[nodiscard]] int32_t patchPosition(int32_t control) const override;
	[[nodiscard]] bool controlIdle(int32_t control) const override;
	[[nodiscard]] const char* controlIdleWhy(int32_t control) const override;
	void setControl(int32_t control, int32_t position) override;
	void controlText(int32_t control, int32_t position, std::span<char> text) const override;

	/// VOICE has what makes the sound and its envelope, COLOR the filter, the click and the repeats, TRIM the fine
	/// tuning and the level.
	[[nodiscard]] int32_t settingPages() const override { return 3; }
	[[nodiscard]] const char* settingPageName(int32_t page) const override;
	[[nodiscard]] SettingInfo settingInfo(int32_t page, int32_t slot) const override;
	[[nodiscard]] int32_t setting(int32_t page, int32_t slot) const override;
	void setSetting(int32_t page, int32_t slot, int32_t value) override;
	void settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const override;
	[[nodiscard]] const char* settingIdle(int32_t page, int32_t slot) const override;

	/// What plays at the next hit for a param: the record's value, or a live control's.
	[[nodiscard]] int32_t playing(int32_t id) const { return (id >= 0 && id < kParamCount) ? play_[id] : 0; }

	struct Preset {
		const char* name;
		uint8_t pots[kParamCount];
	};
	static constexpr int32_t kPresets = 15;
	static const Preset kPreset[kPresets];
	/// Sets preset 0..kPresets-1; false for any other index.
	bool loadPreset(int32_t index);

	/// Starts with preset 0.
	Rxl();

	void noteOn(int32_t note, int32_t velocity) override;
	void noteOff(int32_t) override {}
	void allNotesOff() override {}
	void choke() override;
	void allSoundOff() override;
	void sustainPedal(bool) override {}
	void pitchBend(int32_t) override {}
	[[nodiscard]] int32_t paramCount() const override { return kParamCount; }
	void setParam(int32_t id, int32_t value) override;
	[[nodiscard]] int32_t param(int32_t id) const override { return (id >= 0 && id < kParamCount) ? record_[id] : 0; }
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override { return on_; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return kRecordBytes; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return kSoundRevision; }
	[[nodiscard]] const char* name() const override { return "RXL"; }

	/// The waves and the clicks (rxl_hosted.cpp), the same for every instance and never written after they are made.
	struct Waves;

private:
	struct Oscillator {
		uint8_t wave = kSine;
		uint8_t row = 0; // which of the wave's tables, by its pitch
		uint32_t phase = 0, inc = 0;
		uint32_t seed = 0x1234567u;
		float held = 0.0f; // the noise's value until the phase wraps
		void tune(float hz);
		void start(uint8_t newWave, float part);
	};
	enum class Stage : uint8_t { REPEAT, ATTACK, DECAY, OVER };

	static const Waves kTables;
	const Waves* waves_;
	uint8_t record_[kParamCount]; // the sound as loaded or set: what save() writes
	uint8_t play_[kParamCount];   // what the next hit plays: the record, or a live control on top
	bool controlSet_[kControls] = {};

	bool on_ = false;
	uint8_t type_ = kTone;
	bool mixed_ = false;
	Oscillator main_, second_, third_;
	int32_t at_ = 0; // within the block
	float hz_ = 0.0f, sweep_ = 0.0f, sweepEnv_ = 0.0f, sweepStep_ = 0.0f, sweepBend_ = 0.0f;
	float amount_ = 0.0f, amount3_ = 0.0f, bend_ = 0.0f; // FM's or the mix's, and this block's fade of it
	Stage stage_ = Stage::OVER;
	int32_t repeats_ = 0;
	float env_ = 0.0f, attackStep_ = 0.0f, decayStep_ = 0.0f, repeatStep_ = 0.0f, slope_ = 0.0f, riseSlope_ = 0.0f;
	float gain_ = 0.0f, gainStep_ = 0.0f, gainEnd_ = 0.0f; // the block's ramp
	// the filter
	uint8_t filter_ = kFilterOff;
	float filterIn_ = 0.0f, g_ = 0.0f, r2_ = 0.0f, g0_ = 0.0f, f1_ = 0.0f, over_ = 0.0f, cleanF_ = 0.0f, cleanQ_ = 0.0f;
	float s1_ = 0.0f, s2_ = 0.0f, a_ = 0.0f, b_ = 0.0f;
	// the click
	uint8_t click_ = kSnap;
	float clickLevel_ = 0.0f, clickAt_ = 0.0f, clickStep_ = 1.0f, snap_ = 0.0f, snapStep_ = 0.0f;
	// out
	float velocity_ = 0.0f, driveK_ = 0.0f, level_ = 0.0f;

	[[nodiscard]] const char* idleWhy(int32_t id) const;
	void setRecord(int32_t id, int32_t value);
	float envelope();
	void block();
	void oscillate(Oscillator& o, float* out, int32_t frames) const;
	void oscillateBent(Oscillator& o, const float* by, float* out, int32_t frames) const;
	void filter(float* x, int32_t frames);
	template <int32_t Kind>
	void stateVariable(float* x, int32_t frames);
	void addClick(float* x, int32_t frames);
};

} // namespace hosted
