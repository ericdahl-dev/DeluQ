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
	/// int16 from the engine to the Sound's Q31. PROVISIONAL: set against a plain Deluge synth track and against
	/// Eric's FM-1 when the mode plays through a Sound. At 6 voices a note is 3.5 dB quieter than at the FM-1's 4.
	static constexpr int32_t kOutputShift = 14;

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

private:
	fm_engine engine_;
	char savedName_[STORE_NAME_LEN + 1]; // as the record had it, so a save gives the record back
	char name_[STORE_NAME_LEN + 1];      // sanitized
	// The tail after the voices end (the chorus line drains): sounding() holds until kQuietFrames of zeros have come
	// out in a row, or kTailCapFrames at most, since nobody has checked that the chorus reaches exact zero in every
	// mode. While a Sound skips rendering, the engine's LFO, chorus and releases stand still.
	static constexpr uint32_t kQuietFrames = 2048;
	static constexpr uint32_t kTailCapFrames = 5 * 44100;
	bool rang_ = false;        // a note has played since the last silence
	uint32_t zeroRun_ = 0;     // frames of zeros in a row, up to now
	uint32_t idleFrames_ = 0;  // frames rendered since the voices ended
};

} // namespace hosted
