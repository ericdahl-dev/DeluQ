/* SPDX-License-Identifier: GPL-3.0-or-later */
// fm1-8p as a hosted engine (hosted_engine.h): one whole fm_engine, 6 voices, at 44100 Hz. In menus: FM1-8P.
#pragma once

#include "hosted_engine.h"

extern "C" {
#include "fm1-8p/firmware/patch_codec.h"
}

namespace hosted {

class Fm18p final : public Engine {
public:
	/// Voices a track has (Eric, 2026-12-24). Saved beside the record: FM_SOUND_REVISION does not cover it, and it
	/// sets the mix gain, the unison and the stealing (fm1-8p/docs/voices.md).
	static constexpr int32_t kVoices = 6;
	static constexpr int32_t kFactoryTones = 32;
	/// The tone a new FM1-8P sound starts with.
	static constexpr const char* kFirstTone = "SOUNDTRACK";
	/// The engine's level to the Sound's Q31: the one place where the engine's block becomes the Sound's block
	/// (renderAdd). It takes the engine's mix before the soft clip (fm_engine_render_add, fm1-8p #500; Eric chose the
	/// cleaner output), Q8.24 with int16 full scale at 2^23, to the Sound's 2^(15 + kOutputShift): a shift left by
	/// kMixShift. The engine plays at its own level (output shift 0), where six loud voices of SOUNDTRACK stay
	/// under its soft clip's knee (fm18p_hosted_tests.cpp), and the level is made up here. At 14
	/// the slow-chords song bounced at 0 dBFS peak, -3.7 dBFS RMS: clipped. 10 is 24 dB under that, which leaves
	/// room for unison (15.6 dB over one poly note at 6 voices, fm1-8p/docs/voices.md). To be matched by ear against
	/// a plain Deluge synth track and Eric's FM-1.
	static constexpr int32_t kOutputShift = 10;
	/// Q8.24 (full scale 2^23) to int16 steps (2^-8 of a unit) times 2^kOutputShift.
	static constexpr int32_t kMixShift = kOutputShift - 8;

	/// Starts with kFirstTone.
	Fm18p();
	Fm18p(const Fm18p&) = delete; // an fm_engine's voices point into it (fm1_8p.h)
	Fm18p& operator=(const Fm18p&) = delete;

	/// Loads factory tone 0..31 (the JX-8P's order); false for any other index.
	bool loadFactoryTone(int32_t index);
	/// A factory tone's record as hex, or nullptr.
	static const char* factoryToneHex(int32_t index);

	void noteOn(int32_t note, int32_t velocity) override;
	void noteOff(int32_t note) override;
	void allNotesOff() override;
	void allSoundOff() override;
	void sustainPedal(bool down) override;
	void pitchBend(int32_t bend) override;
	/// The eight live controls (Eric, 2026-12-24): cutoff, resonance, filter envelope amount; the LOUDNESS
	/// envelope's attack, decay and release; a fade between the two oscillators; the chorus, all four settings.
	enum Control : int32_t { kCutoff, kResonance, kEnvAmount, kAttack, kDecay, kRelease, kOscMix, kChorus };
	[[nodiscard]] ControlInfo controlInfo(int32_t control) const override;
	[[nodiscard]] int32_t patchPosition(int32_t control) const override;
	[[nodiscard]] bool controlIdle(int32_t control) const override;
	void setControl(int32_t control, int32_t position) override;
	void controlText(int32_t control, int32_t position, std::span<char> text) const override;

	[[nodiscard]] int32_t paramCount() const override { return FM_PARAM_COUNT; }
	void setParam(int32_t id, int32_t value) override;
	[[nodiscard]] int32_t param(int32_t id) const override;
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override;
	[[nodiscard]] int32_t voiceLimit() const override { return kVoices; }
	[[nodiscard]] size_t maxRecordBytes() const override { return PATCH_REC_BYTES; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return FM_SOUND_REVISION; }
	[[nodiscard]] const char* name() const override { return name_; }

	/// The engine's param as it sounds now, a live control included (param() gives the record's).
	[[nodiscard]] int32_t playing(int32_t id) const;

private:
	void play(uint16_t id, int32_t value);

	fm_engine engine_;
	int32_t record_[FM_PARAM_COUNT]; // the record's values: what save() and param() give, under the live controls
	int32_t live_[kControls];        // the position each control plays, where liveSet_
	bool liveSet_[kControls];
	char savedName_[STORE_NAME_LEN + 1]; // as the record had it, so a save gives the record back
	char name_[STORE_NAME_LEN + 1];      // sanitized
	// The tail after the voices end (the chorus line drains): sounding() holds until FM_RENDER_ADD_TAIL frames after
	// the voices, from when every sample the engine adds is exactly 0 (fm1_8p.h). While a Sound skips rendering, the
	// engine's LFO, chorus and releases stand still.
	bool rang_ = false;        // a note has played since the last silence
	uint32_t idleFrames_ = 0;  // frames rendered, in blocks that began with no voice sounding
};

} // namespace hosted
