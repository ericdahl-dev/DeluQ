/* SPDX-License-Identifier: GPL-3.0-or-later */
// DRUM: a drum synth voice as a hosted engine (../hosted_engine.h). DeluQ's own code, written for it; nothing is
// copied or ported (PIN.md). One hit at a time, at 44100 Hz:
//
//   a tone part: a sine, triangle, saw or square (band-limited) that starts DROP semitones above PITCH and falls to
//   it with a time of its own, its phase starting anew at every hit, with an attack-decay envelope and, if wanted,
//   a vibrato fast enough to make it clang
//   a noise part: white noise through a filter that goes from lowpass through bandpass to highpass, with an
//   attack-decay envelope of its own, or a clap's: some quick bursts 11 ms apart and then the tail
//   -> MIX between the two -> DRIVE into a soft limit, the level made up
//   a click, if wanted: a sine that falls to 1.2 kHz within 5 ms, added after the drive, so that it is the same in a
//   clean kick and a driven one
//   -> an EQ peak over all of it, if wanted.
//
// The noise's decay is an exponential, or bends towards a straight line that ends at nothing. The voice is mono but for
// a noise with a width: then a second noise through a second filter makes the difference between left and right.
//
// Notes: a note-on is a hit, and its key moves the tone's pitch (60 plays PITCH as set, each key a semitone).
// Velocity sets the level and, a little, the drop and the drive. A hit while the last still sounds starts over:
// there is one voice. Note-off and allNotesOff() do nothing, a drum rings out; choke() damps it within a few
// milliseconds, allSoundOff() cuts it. No pitch bend, no pedal. In a kit each row is its own instance.
//
// Float: single precision only, no double, no libm but the square root, which every machine rounds the same
// (powers of two, the sine and the tangent are this file's own, from plain multiplies and adds), nothing left to
// denormals: a voice whose envelopes are 80 dB down is off, and off adds nothing. Built with -ffp-contract=off;
// armhf and x86 make the same samples (the unit test pins a hash that both must give). The pitch is worked out
// every kChunk frames from the hit and ramped between (every frame while a vibrato runs), so the samples do not
// depend on how the caller cuts time. A param or a control changes the sound from the next hit on.
#pragma once

#include "../hosted_engine.h"

namespace hosted {

class Drum final : public Engine {
public:
	enum Param : int32_t {
		kPitch,        // 0..127: where the tone lands, as a MIDI note (8.2 Hz to 12.5 kHz)
		kDrop,         // 0..127: how far above that the hit starts, half a semitone each, to 63.5
		kDropTime,     // 0..127: the fall's time constant, 1 ms to 1 s
		kToneDecay,    // 0..127: the tone's decay, time constant 2 ms to 2.9 s
		kNoiseFilter,  // 0..127: the noise filter's frequency, 41 Hz to 16.7 kHz
		kNoiseDecay,   // 0..127: as the tone's
		kMix,          // 0..127: tone only to noise only
		kDrive,        // 0..127: up to 27 dB into the soft limit
		kWave,         // 0..3: sine, triangle, saw, square
		kFine,         // 0..127: the pitch by -50 to +50 cents, 64 none
		kToneAttack,   // 0 none, 1..127: 0.5 ms to 128 ms
		kFilterType,   // 0..127: lowpass, through bandpass at 64, to highpass
		kFilterQ,      // 0..127: resonance, Q 0.5 to 11
		kNoiseAttack,  // as the tone's
		kClap,         // 0..4: that many quick bursts before the noise's tail
		kVibratoRate,  // 0..127: 1 Hz to 2 kHz
		kVibratoDepth, // 0..127: none to 12.7 semitones each way
		kVolume,       // 0..127, 96 plain
		kClick,        // 0 none, 1..127: a short burst at the hit, louder and brighter with it
		kNoiseSlope,   // 0..127: the noise's decay, from the exponential to a straight line that ends at nothing
		kEqFreq,       // 0..127: the middle of the peak after the drive, as the noise filter's frequency
		kEqGain,       // 0..127: the peak by -15 to +15 dB, 64 none
		kNoiseWidth,   // 0..127: the noise from mono to a left and a right of their own
		kParamCount
	};
	static constexpr int32_t kSoundRevision = 1;
	/// "DRUM", a version, the params. A sound is saved as the oldest version that holds it, so that builds from then on
	/// read it still: version 1 ends before CLICK, version 2 after it, version 3 has them all.
	static constexpr size_t kRecordBytes = 5 + kParamCount;
	/// What a param is in a record that ends before it, and in every sound that doesn't use it
	static constexpr int32_t plainValue(int32_t id) { return (id == kEqFreq || id == kEqGain) ? 64 : 0; }
	static constexpr int32_t kChunk = 8;
	static int32_t paramMax(int32_t id);
	/// The eight live controls, in the order of the Push's encoders: the tone's four, the noise's two, then what
	/// joins them. The same eight shape a kick, a snare, a hat or a zap.
	static constexpr int32_t kLiveControls[8] = {kPitch,       kDrop,       kDropTime, kToneDecay,
	                                             kNoiseFilter, kNoiseDecay, kMix,      kDrive};
	[[nodiscard]] ControlInfo controlInfo(int32_t control) const override;
	[[nodiscard]] int32_t patchPosition(int32_t control) const override;
	/// The tone's controls with MIX all noise, the noise's with MIX all tone, the drop's time with no drop.
	[[nodiscard]] bool controlIdle(int32_t control) const override;
	void setControl(int32_t control, int32_t position) override;
	void controlText(int32_t control, int32_t position, std::span<char> text) const override;
	[[nodiscard]] const char* controlIdleWhy(int32_t control) const override;
	/// Two pages of settings: SHAPE, what makes a kick into a cowbell, the tone's four on the left and the noise's
	/// four on the right; and TRIM, what fits a drum to the song and to the other drums.
	[[nodiscard]] int32_t settingPages() const override { return 2; }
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
	static constexpr int32_t kPresets = 18;
	static constexpr int32_t kKitPresets = 16; ///< The first ones, a row each of the card's DRUM KIT
	static const Preset kPreset[kPresets];
	/// Sets preset 0..kPresets-1; false for any other index.
	bool loadPreset(int32_t index);

	/// Starts with preset 0.
	Drum();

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
	[[nodiscard]] const char* name() const override { return "DRUM"; }

private:
	uint8_t record_[kParamCount]; // the sound as loaded or set: what save() writes
	uint8_t play_[kParamCount];   // what the next hit plays: the record, or a live control on top
	bool controlSet_[kControls] = {};

	bool on_ = false;
	int32_t untilChunk_ = 0;
	// the tone
	uint8_t wave_ = 0;
	bool toneRising_ = false, vibrato_ = false;
	float phase_ = 0.0f, inc_ = 0.0f, incStep_ = 0.0f; // a cycle's part a frame, and its ramp within a chunk
	float landing_ = 0.0f;                             // the increment the pitch falls to
	float drop_ = 0.0f, dropFrame_ = 0.0f, dropChunk_ = 0.0f; // octaves still to fall, a frame's and a chunk's factor
	float toneEnv_ = 0.0f, toneUp_ = 0.0f, toneDown_ = 0.0f, toneLevel_ = 0.0f;
	float vibPhase_ = 0.0f, vibInc_ = 0.0f, vibDepth_ = 0.0f; // the depth in octaves
	// the noise
	bool noiseRising_ = false;
	uint32_t seed_ = 22222u;
	float ic1_ = 0.0f, ic2_ = 0.0f, a1_ = 0.0f, a2_ = 0.0f, a3_ = 0.0f, k_ = 1.0f;
	float low_ = 0.0f, band_ = 1.0f, high_ = 0.0f;
	float noiseEnv_ = 0.0f, noiseUp_ = 0.0f, noiseDown_ = 0.0f, burstDown_ = 0.0f, noiseLevel_ = 0.0f;
	int32_t bursts_ = 0, untilBurst_ = 0;
	// the click
	int32_t clickLeft_ = 0; // frames of it still to come
	float clickPhase_ = 0.0f, clickHigh_ = 0.0f, clickLevel_ = 0.0f;
	// both
	float driveIn_ = 1.0f, gain_ = 0.0f;
	// what only a sound with a slope, a width or an EQ peak runs
	bool more_ = false, wide_ = false, eq_ = false;
	float noiseFall_ = 0.0f;                        // taken off the noise's envelope each frame, on top of its factor
	uint32_t sideSeed_ = 9871u;                     // the second noise
	float side1_ = 0.0f, side2_ = 0.0f;             // and its filter's state
	float middle_ = 1.0f, side_ = 0.0f;             // the first noise's part and the second's, of a power of 1 together
	float eq1_ = 0.0f, eq2_ = 0.0f, eq3_ = 0.0f, eqBand_ = 0.0f;
	float eqState_[2][2] = {};                      // left and right

	void setRecord(int32_t id, int32_t value);
	[[nodiscard]] const char* idleWhy(int32_t id) const;
	template <bool Tone, bool Noise, bool Vibrato, bool Click, bool More>
	size_t run(int32_t* stereo, size_t frames);
	template <bool Click, bool More>
	size_t runParts(int32_t* stereo, size_t frames);
	void chunk();
	void setSlope(float seconds, int32_t pot);
	float eq(float x, float* state);
	[[nodiscard]] bool eqRings() const;
};

} // namespace hosted
