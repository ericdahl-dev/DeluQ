/* SPDX-License-Identifier: GPL-3.0-or-later */
// Where a Sound keeps its hosted engine (hosted_engine.h): empty in the Deluge's own synth modes. The one thing the
// engine patch adds to a Sound, so that making, freeing and choosing the engine stay on this side.
#pragma once

#include "hosted_engine.h"

namespace hosted {

enum class Kind : uint8_t { NONE, FM1_8P };

/// The engine a synth mode is played by, from SynthMode's number (definitions_cxx.hpp; this side has no firmware
/// types): NONE for the Deluge's own modes. A new hosted mode is a new SynthMode and a line here; Sound and
/// synth_mode::isHosted() ask this, so the engine patch's hunks in Sound stay as they are.
constexpr Kind kindOfSynthMode(int32_t synthMode) {
	return synthMode == 4 ? Kind::FM1_8P : Kind::NONE; // SynthMode::FM1_8P (checked in fm18p_hosted_tests.cpp)
}

/// Alive while the audio routine runs: AudioEngine::routine() holds one (engine patch 0019). The trap that keeps
/// an engine from being made or freed there (Slot::set).
class InAudioRoutine {
public:
	InAudioRoutine() { depth_++; }
	~InAudioRoutine() { depth_--; }
	InAudioRoutine(const InAudioRoutine&) = delete;
	InAudioRoutine& operator=(const InAudioRoutine&) = delete;
	[[nodiscard]] static bool now() { return depth_ > 0; }

private:
	static inline int32_t depth_ = 0;
};

class Slot {
public:
	Slot() = default;
	~Slot() { set(Kind::NONE); }
	Slot(const Slot&) = delete;
	Slot& operator=(const Slot&) = delete;

	/// Makes the engine of `kind`, or frees the one there for NONE; the same kind again keeps the engine and its
	/// sound. It allocates: never from the audio routine, and not while the audio routine may be rendering this
	/// Sound (a mode change or a file load, as for the Sound's other state). Without memory the slot stays empty and
	/// the Sound is silent. Trapped: a call inside the audio routine (InAudioRoutine), or while this slot renders, does
	/// nothing but count itself (refusedSets()), so a wrong caller costs a mode change and never the audio.
	void set(Kind kind);
	/// How many set() calls the trap has refused since start-up: 0 unless something is wrong.
	[[nodiscard]] static uint32_t refusedSets() { return refused_; }

	/// The engine's renderAdd, with the slot marked as rendering meanwhile; nothing for an empty slot.
	void renderAdd(int32_t* stereo, size_t frames) {
		if (engine_ != nullptr) {
			rendering_ = true;
			engine_->renderAdd(stereo, frames);
			rendering_ = false;
		}
	}
	[[nodiscard]] Kind kind() const { return kind_; }

	[[nodiscard]] Engine* get() const { return engine_; }
	Engine* operator->() const { return engine_; }
	explicit operator bool() const { return engine_ != nullptr; }
	/// A note or a tail is out: false for an empty slot.
	[[nodiscard]] bool sounding() const { return engine_ != nullptr && engine_->sounding(); }

	/// The sound as a song's text (hex of the engine's record, with a closing 0), into `text`: the characters
	/// written, 0 for an empty slot or too little room. kMaxRecordText always fits.
	static constexpr size_t kMaxRecordText = 2 * 512 + 1;
	size_t recordText(std::span<char> text) const;
	/// Loads such text; false, and the sound as it was, for an empty slot or text that isn't a record.
	bool loadRecordText(const char* text);

private:
	Engine* engine_ = nullptr;
	Kind kind_ = Kind::NONE;
	volatile bool rendering_ = false;
	static inline uint32_t refused_ = 0;
};

} // namespace hosted
