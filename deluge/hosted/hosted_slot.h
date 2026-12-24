/* SPDX-License-Identifier: GPL-3.0-or-later */
// Where a Sound keeps its hosted engine (hosted_engine.h): empty in the Deluge's own synth modes. The one thing the
// engine patch adds to a Sound, so that making, freeing and choosing the engine stay on this side.
#pragma once

#include "hosted_engine.h"

namespace hosted {

enum class Kind : uint8_t { NONE, FM1_8P };

class Slot {
public:
	Slot() = default;
	~Slot() { set(Kind::NONE); }
	Slot(const Slot&) = delete;
	Slot& operator=(const Slot&) = delete;

	/// Makes the engine of `kind`, or frees the one there for NONE; the same kind again keeps the engine and its
	/// sound. It allocates: never from the audio routine, and not while the audio routine may be rendering this
	/// Sound (a mode change or a file load, as for the Sound's other state). Without memory the slot stays empty and
	/// the Sound is silent.
	void set(Kind kind);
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
};

} // namespace hosted
