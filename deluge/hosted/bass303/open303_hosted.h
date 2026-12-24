/* SPDX-License-Identifier: GPL-3.0-only */
// Open303 as a hosted engine (../hosted_engine.h): fm1-x0x's C port (open303/, GPL-3.0-only, unchanged; PIN.md)
// behind the seam, one voice at 44100 Hz. Accent from velocity 100 and up, slide from overlapping notes.
//
// The port renders in blocks (its control rate, glides and idle count go by the block), so this class always asks
// it for kChunk frames and hands them out: the samples do not depend on how the caller cuts time. The price is
// that a note or a param takes effect at the next chunk edge of the engine's own count, up to kChunk - 1 frames
// (0.34 ms) late.
#pragma once

#include "../hosted_engine.h"

extern "C" {
#include "open303/bass303.h"
}

namespace hosted {

class Open303 final : public Engine {
public:
	/// The port's pots, in its order (open303/bass303.c says each range).
	enum Param : int32_t {
		kCutoff, kResonance, kEnvMod, kDecay, kAccent, kWave, kTune, kVolume,
		kDrive, kDriveType, kSlideTime, kAccentDecay, kParamCount
	};
	static constexpr int32_t kAccentVelocity = 100;
	static constexpr int32_t kSoundRevision = 1;
	static constexpr size_t kRecordBytes = 5 + kParamCount; // "O303", a version, the pots
	static constexpr int32_t kChunk = 16;
	static int32_t paramMax(int32_t id);
	/// The eight live controls, in the order of the Push's encoders.
	static constexpr int32_t kLiveControls[8] = {kCutoff, kResonance, kEnvMod, kDecay,
	                                             kAccent, kDrive,     kSlideTime, kWave};

	Open303();

	void noteOn(int32_t note, int32_t velocity) override;
	void noteOff(int32_t note) override;
	void allNotesOff() override;
	void allSoundOff() override;
	void sustainPedal(bool) override {}
	/// Over +-2 semitones. The port has no bend: this class scales the two pitch fields of its struct (the target
	/// and the slide's state), so the port's files stay unchanged and a bend is not slowed by the slide time.
	void pitchBend(int32_t bend) override;
	[[nodiscard]] int32_t paramCount() const override { return kParamCount; }
	void setParam(int32_t id, int32_t value) override { bass303_set(&voice_, id, value); }
	[[nodiscard]] int32_t param(int32_t id) const override { return bass303_get(&voice_, id); }
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override { return voice_.gate != 0 || live_; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return kRecordBytes; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return kSoundRevision; }
	[[nodiscard]] const char* name() const override { return "OPEN303"; }

private:
	static constexpr int32_t kHeldMax = 8;
	bass303_t voice_;
	float chunk_[kChunk];
	int32_t at_ = kChunk; // frames of chunk_ handed out
	bool live_ = false;   // the last chunk still had a note or its tail in it
	bool accent_ = false;
	float bendRatio_ = 1.0f; // what the port's pitch fields are multiplied by now
	int8_t held_[kHeldMax];
	int32_t heldCount_ = 0;
};

} // namespace hosted
