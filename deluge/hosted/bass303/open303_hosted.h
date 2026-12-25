/* SPDX-License-Identifier: GPL-3.0-only */
// Open303 as a hosted engine (../hosted_engine.h): fm1-x0x's C port (open303/, GPL-3.0-only, unchanged; PIN.md)
// behind the seam, one voice at 44100 Hz. Accent from velocity 100 and up, slide from overlapping notes.
//
// The port renders in blocks (its control rate, glides and idle count go by the block), so this class always asks
// it for kChunk frames and hands them out: the samples do not depend on how the caller cuts time. The price is
// that a note or a param takes effect at the next chunk edge of the engine's own count, up to kChunk - 1 frames
// (0.34 ms) late.
//
// Float: the port computes in single-precision float (no double, its own maths in place of libm, denormals flushed
// each block), and this class adds one std::exp2 a pitch bend. Built with -ffp-contract=off; armhf and x86 make the
// same samples (PIN.md).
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
	// The seam's live controls are those eight pots, each over its whole range. They lie on top of the record: a
	// control that is set plays its own value, and param() and save() still give the record's.
	[[nodiscard]] ControlInfo controlInfo(int32_t control) const override;
	[[nodiscard]] int32_t patchPosition(int32_t control) const override;
	void setControl(int32_t control, int32_t position) override;
	void controlText(int32_t control, int32_t position, std::span<char> text) const override;
	/// What the port plays now for a pot: the record's value, or a live control's.
	[[nodiscard]] int32_t playing(int32_t id) const { return bass303_get(&voice_, id); }

	/// The sounds a 303 track can start from: the first is what a new 303 sound is. Each is a record, as hex.
	struct Preset {
		const char* name;
		uint8_t pots[kParamCount];
	};
	static constexpr int32_t kPresets = 5;
	static const Preset kPreset[kPresets];
	/// Sets preset 0..kPresets-1; false for any other index.
	bool loadPreset(int32_t index);

	/// Starts with preset 0, a classic saw line.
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
	void setParam(int32_t id, int32_t value) override;
	[[nodiscard]] int32_t param(int32_t id) const override { return (id >= 0 && id < kParamCount) ? record_[id] : 0; }
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override { return voice_.gate != 0 || live_; }
	[[nodiscard]] int32_t voiceLimit() const override { return 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return kRecordBytes; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return kSoundRevision; }
	[[nodiscard]] const char* name() const override { return "303"; }

private:
	static constexpr int32_t kHeldMax = 8;
	bass303_t voice_;
	float chunk_[kChunk];
	int32_t at_ = kChunk; // frames of chunk_ handed out
	bool live_ = false;   // the last chunk still had a note or its tail in it
	bool accent_ = false;
	float bendRatio_ = 1.0f; // what the port's pitch fields are multiplied by now
	int8_t held_[kHeldMax];
	uint8_t record_[kParamCount]; // the pots of the sound as loaded or set: what save() writes
	bool controlSet_[kControls] = {}; // a live control lies on top of its pot
	void setRecord(int32_t id, int32_t value);
	int32_t heldCount_ = 0;
};

} // namespace hosted
