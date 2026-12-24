/* SPDX-License-Identifier: GPL-3.0-or-later */
// A TB-303-style bass voice as a hosted engine (../hosted_engine.h): one voice, monophonic, at 44100 Hz. Written
// for DeluQ from published descriptions of the circuit, not ported (PIN.md says what was looked at and why).
//
// What makes it a 303: a note with velocity 100 or more is accented (louder, brighter, a short filter decay), and a
// note that starts while another is held slides to its pitch without a new envelope.
//
// The maths is single-precision float, which the seam's contract does not allow yet (PIN.md). It is deterministic:
// no library call whose result depends on the platform's rounding mode is in the sample loop, and the control rate
// counts the engine's own samples, so the result does not depend on how time is cut into blocks.
#pragma once

#include "../hosted_engine.h"

namespace hosted {

class Bass303 final : public Engine {
public:
	/// Params, each 0..127 but kWave (0 saw, 1 square). kTune 64 is A = 440 Hz, 0..127 is -100..+98 cents.
	enum Param : int32_t { kCutoff, kResonance, kEnvMod, kDecay, kAccent, kWave, kTune, kParamCount };
	static constexpr int32_t kAccentVelocity = 100;
	static constexpr int32_t kSoundRevision = 1;
	static constexpr size_t kRecordBytes = 5 + kParamCount; // "B303", a version, the params

	Bass303();

	void noteOn(int32_t note, int32_t velocity) override;
	void noteOff(int32_t note) override;
	void allNotesOff() override;
	void allSoundOff() override;
	/// A mono bass line has no use for the pedal: ignored.
	void sustainPedal(bool) override {}
	/// Over +-2 semitones.
	void pitchBend(int32_t bend) override;
	[[nodiscard]] int32_t paramCount() const override { return kParamCount; }
	void setParam(int32_t id, int32_t value) override;
	[[nodiscard]] int32_t param(int32_t id) const override;
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override { return active_; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return kRecordBytes; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return kSoundRevision; }
	[[nodiscard]] const char* name() const override { return "BASS 303"; }

private:
	static constexpr int32_t kHeldMax = 8;
	void derive();
	void control();
	void trigger(int32_t note, bool accent);

	uint8_t pot_[kParamCount];
	// from the pots
	float baseHz_, feedback_, envOctaves_, decayCoef_, accent_, tuneSemis_;
	// notes held, oldest first; the newest plays
	int8_t held_[kHeldMax];
	int32_t heldCount_ = 0;
	// voice
	bool active_ = false, gate_ = false, accented_ = false;
	float bendSemis_ = 0, targetNote_ = 60, pitch_ = 60;
	float phase_ = 0, inc_ = 0;
	float env_ = 0, envCoef_ = 1;   // filter envelope, 1 at the trigger
	float ampEnv_ = 0, ampGate_ = 0; // the slow decay of a held note; the gate, smoothed against clicks
	float g_ = 0, y1_ = 0, y2_ = 0, y3_ = 0, y4_ = 0, hpX_ = 0, hpY_ = 0;
	uint32_t tick_ = 0; // samples since the last control step
};

} // namespace hosted
