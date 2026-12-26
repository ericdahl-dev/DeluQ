/* SPDX-License-Identifier: GPL-3.0-or-later */
// One voice of M24: one of the sound models in models/ (PIN.md says from where), and the envelope and gate that make a
// note of it. The models' headers stay behind m24_voice.cpp. Everything is counted in blocks of 12 frames, as the models
// are written; whoever plays a voice cuts time as it likes (m24_hosted.cpp).
#pragma once

#include <cstddef>
#include <cstdint>

namespace hosted::m24 {

/// Numbers fading to nothing are taken as nothing while one of these lives: they cost a processor many times the
/// others, and six of the models make them. The thread's setting is as it was afterwards.
class FlushDenormals {
public:
	FlushDenormals();
	~FlushDenormals();
	FlushDenormals(const FlushDenormals&) = delete;
	FlushDenormals& operator=(const FlushDenormals&) = delete;

private:
	uint32_t before_;
};

/// The random numbers the models draw, for as long as one of these lives: `state` goes on where it was.
class Dice {
public:
	explicit Dice(uint32_t& state);
	~Dice();
	Dice(const Dice&) = delete;
	Dice& operator=(const Dice&) = delete;

private:
	uint32_t& state_;
};

/// What a voice plays for one block. Knobs are 0 to 1.
struct Playing {
	float note = 60.0f; ///< MIDI, with a fraction
	float knobs[3] = {0.5f, 0.5f, 0.5f};
	float env = 0.0f;     ///< -1 to 1: how far the note's own fall moves the second of them
	float decay = 0.5f;   ///< 0 to 1
	float sustain = 0.0f; ///< 0 to 1
	float attackMs = 0.0f;   ///< 0: as fast as the note's pitch lets it be without a click
	float releaseMs = -1.0f; ///< under 0: as `decay`
	float darken = 0.5f;     ///< 0 to 1: how much of the highs go as it fades
	bool held = true;
};

class Voice {
public:
	static constexpr int32_t kBlock = 12;
	/// What the largest of the models needs, and the most memory one asks for beside itself (a delay line).
	static constexpr size_t kObjectBytes = 512;
	static constexpr size_t kMemoryBytes = 16384;
	/// The two outputs' limiters and gate filters.
	static constexpr size_t kPostBytes = 128;
	/// Which notes a chip's arpeggio is at: one for all the voices of a sound, so that it goes on from note to note.
	static constexpr size_t kArpeggioBytes = 12;

	/// Becomes that model (a number of m24_labels.h that plays), new and silent. No allocation.
	void become(int32_t number);
	[[nodiscard]] int32_t number() const { return number_; }
	/// A note starts with the next block: from where the gate is, so without a step.
	void trigger();
	/// The next kBlock frames of the model's two outputs, through the gate; +-1 is the most the original gives.
	/// `arpeggio` is kArpeggioBytes, all 0 at first.
	void render(const Playing& playing, float* first, float* second, uint8_t* arpeggio);
	/// The note has died away: nothing more to hear until the next one.
	[[nodiscard]] bool over() const { return over_; }
	/// The model has an envelope of its own: decay, sustain, attack, release and darken do nothing.
	static bool ownEnvelope(int32_t number);

private:
	alignas(16) uint8_t object_[kObjectBytes];
	alignas(16) uint8_t memory_[kMemoryBytes];
	int32_t number_ = 0;
	bool starts_ = false, over_ = true;
	int32_t quiet_ = 0;  ///< blocks of next to nothing in a row
	float fall_ = 0.0f;  ///< the note's fall, 1 at its start
	float gate_ = 0.0f;  ///< the gate's state, which is its level
	bool rising_ = false;
	alignas(16) uint8_t post_[kPostBytes];
};

} // namespace hosted::m24
