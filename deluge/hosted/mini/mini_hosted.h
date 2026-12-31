/* SPDX-License-Identifier: GPL-3.0-or-later */
// MINI: a bass and lead synth in the manner of the classic three-oscillator monosynth, as a hosted engine
// (../hosted_engine.h). DeluQ's own voice, written from what is published about that circuit; no code is copied or
// ported (PIN.md). One voice at 44100 Hz:
//
//   three oscillators (six waves, six ranges, the second and third detunable) and a noise source
//   -> the mixer, which overloads softly when its levels and DRIVE are high
//   -> a 24 dB an octave transistor-ladder lowpass that sings at full EMPHASIS, with its own contour
//      (attack, decay, sustain) and keyboard tracking
//   -> the loudness contour (attack, decay, sustain).
//
// Both contours follow the original's rule: there is no release knob. With the DECAY switch on, a released note dies
// away over the decay time; with it off, it stops at once (about 10 ms).
//
// Notes: the last note played sounds, and letting it go returns to the note still held (the original gives the
// lowest key priority; a sequencer's overlapping notes and the Push's pads expect the newest, as the 303 here does).
// A note that starts while another is held is legato: the pitch moves and both contours carry on, as the original's
// single trigger does. GLIDE slews every change of pitch, legato or not, as the original's does. Velocity changes
// nothing: the original has none.
//
// Float: single precision only, no double, no libm in the render (powers of two, tanh and the like are this file's
// own, from plain multiplies and adds), nothing left to denormals. Built with -ffp-contract=off; armhf and x86 make
// the same samples (PIN.md). The oscillators and contours run at the sample rate, the ladder at twice that; pitches
// and the cutoff are worked out every kChunk frames of the engine's own count and ramped in between, so the samples
// do not depend on how the caller cuts time. A note or a param takes effect within kChunk frames (0.36 ms).
#pragma once

#include "../held_keys.h"
#include "../hosted_engine.h"

namespace hosted {

class Mini final : public Engine {
public:
	enum Param : int32_t {
		kCutoff,      // 0..127: 16 Hz to 16.7 kHz, ten octaves
		kEmphasis,    // 0..127: the ladder's feedback; it sings from about 111
		kContour,     // 0..127: how far the filter contour opens the cutoff, up to six octaves
		kFilterAttack, // 0..127: 1 ms to 10 s
		kFilterDecay, // 0..127: 5 ms to 10 s
		kFilterSustain, // 0..127
		kGlide,       // 0 off, 1..127: 2 ms to 4 s
		kDrive,       // 0..127: the mixer's level into its overload, 64 plain
		kLoudAttack,  // as the filter's
		kLoudDecay,
		kLoudSustain,
		kDecaySwitch, // 0..1: on, a released note dies away over the decay times
		kRange1, kRange2, kRange3, // 0..5: LO, 32', 16', 8', 4', 2'
		kWave1, kWave2, kWave3,    // 0..5: triangle, shark (triangle and saw), saw, square, wide pulse, narrow pulse
		kLevel1, kLevel2, kLevel3, // 0..127, 0 off
		kNoise,       // 0..127
		kNoisePink,   // 0..1: white or pink
		kSemi2, kSemi3, // 0..14: -7 to +7 semitones, 7 none
		kFine2, kFine3, // 0..127: -50 to +50 cents, 64 none
		kKeyTrack,    // 0..3: the cutoff follows the keys by none, a third, two thirds, all
		kVolume,      // 0..127, 96 plain
		kParamCount
	};
	// 2: oscillators from 459 Hz up have four-point edges and rounded triangle corners; lower ones sound as in 1.
	static constexpr int32_t kSoundRevision = 2;
	static constexpr size_t kRecordBytes = 5 + kParamCount; // "MINI", a version, the params
	static constexpr int32_t kChunk = 16;
	static int32_t paramMax(int32_t id);
	/// The eight live controls, in the order of the Push's encoders. ATTACK, DECAY and SUSTAIN are the filter
	/// contour's: with the cutoff, the emphasis and the contour's amount they are what shapes a bass or a lead
	/// while it plays. The eighth is DRIVE, not an oscillator mix: the mix is three levels, which no one knob holds,
	/// while the mixer's overload is one move and is this synth's own color.
	static constexpr int32_t kLiveControls[8] = {kCutoff,       kEmphasis,    kContour, kFilterAttack,
	                                             kFilterDecay, kFilterSustain, kGlide,   kDrive};
	[[nodiscard]] ControlInfo controlInfo(int32_t control) const override;
	[[nodiscard]] int32_t patchPosition(int32_t control) const override;
	void setControl(int32_t control, int32_t position) override;
	void controlText(int32_t control, int32_t position, std::span<char> text) const override;
	/// ATTACK, DECAY and SUSTAIN shape nothing while the playing CONTOUR is 0: the contour then moves no cutoff.
	[[nodiscard]] bool controlIdle(int32_t control) const override;
	/// "CONTOUR 0" for those three then, "" for every other control and every other time.
	[[nodiscard]] const char* controlIdleWhy(int32_t control) const override;
	/// What plays now for a param: the record's value, or a live control's.
	[[nodiscard]] int32_t playing(int32_t id) const { return (id >= 0 && id < kParamCount) ? play_[id] : 0; }

	struct Preset {
		const char* name;
		uint8_t pots[kParamCount];
	};
	static constexpr int32_t kPresets = 8;
	static const Preset kPreset[kPresets];
	/// Sets preset 0..kPresets-1; false for any other index.
	bool loadPreset(int32_t index);

	/// Starts with preset 0.
	Mini();

	void noteOn(int32_t note, int32_t velocity) override;
	void noteOff(int32_t note) override;
	void allNotesOff() override;
	void allSoundOff() override;
	void sustainPedal(bool) override {}
	/// Over +-2 semitones, not slowed by the glide.
	void pitchBend(int32_t bend) override;
	[[nodiscard]] int32_t paramCount() const override { return kParamCount; }
	void setParam(int32_t id, int32_t value) override;
	[[nodiscard]] int32_t param(int32_t id) const override { return (id >= 0 && id < kParamCount) ? record_[id] : 0; }
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override { return gate_ || loud_ > 0.0f; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return kRecordBytes; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return kSoundRevision; }
	[[nodiscard]] const char* name() const override { return "MINI"; }

private:
	enum Stage : uint8_t { kAttack, kDecay, kRelease };
	struct Contour {
		float level = 0.0f;
		Stage stage = kRelease;
	};
	struct Osc {
		float phase = 0.0f;
		float inc = 0.0f, incStep = 0.0f; // a cycle's part a frame, and its ramp within a chunk
		float level = 0.0f;
		float width = 0.5f;
		float four = 0.0f; // how much of the four-point edge correction this pitch gets (mini_hosted.cpp)
		uint8_t wave = 2;
	};

	uint8_t record_[kParamCount]; // the sound as loaded or set: what save() writes
	uint8_t play_[kParamCount];   // what plays: the record, or a live control on top
	bool controlSet_[kControls] = {};
	bool dirty_ = true; // play_ changed: the next chunk works the coefficients out again

	HeldKeys<8> held_;
	bool gate_ = false;
	float note_ = 60.0f;   // the key that sounds
	float pitch_ = 60.0f;  // where the glide is
	float bend_ = 0.0f;    // semitones
	int32_t untilChunk_ = 0;

	Osc osc_[3];
	bool high_ = false; // an oscillator is at 459 Hz or over: the frame loop with the four-point edges runs
	uint32_t noiseState_ = 0x2545F491u;
	float pink_[3] = {};
	float noiseLevel_ = 0.0f;
	bool pinkNoise_ = false;

	Contour filter_, loudness_;
	float loud_ = 0.0f; // the loudness contour's level, also what sounding() reads
	float fAttack_ = 0, fDecay_ = 0, fSustain_ = 0, fRelease_ = 0; // a frame's coefficients
	float aAttack_ = 0, aDecay_ = 0, aSustain_ = 0, aRelease_ = 0;
	float glide_ = 1.0f;   // a chunk's coefficient; 1 jumps
	float driveIn_ = 1.0f, driveOut_ = 1.0f;
	float feedback_ = 0.0f;
	float cutoffBase_ = 60.0f, contourRange_ = 0.0f, keyTrack_ = 0.0f;
	float gain_ = 1.0f; // after the filter: the volume and what the drive and the emphasis are given back

	float g_ = 0.0f, gStep_ = 0.0f; // the ladder's pole coefficient at twice the rate, and its ramp
	float stage_[4] = {};
	float lastIn_ = 0.0f;

	void setRecord(int32_t id, int32_t value);
	void coefficients();
	void chunk();
	template <bool High>
	size_t run(int32_t* stereo, size_t frames);
	void trigger(int32_t note, bool legato);
	void release();
};

} // namespace hosted
