/* SPDX-License-Identifier: GPL-3.0-or-later */
// Where a Sound keeps its hosted engine (hosted_engine.h): empty in the Deluge's own synth modes. The one thing the
// engine patch adds to a Sound, so that making, freeing and choosing the engine stay on this side.
#pragma once

#include "hosted_engine.h"

namespace hosted {

/// The hosted engines. A new one is a value here, a row in kEngines and a case in Slot::set(): no engine patch
/// line. The values are not saved; a file names its engine by savedName.
enum class Kind : uint8_t { NONE, FM1_8P, BASS_303 };

struct EngineInfo {
	Kind kind;
	const char* savedName; ///< in a song or preset file: hostedEngine="fm1-8p". Never changes once files exist
	const char* menuName;  ///< its option in the synth mode menu, and its name on a display
};
inline constexpr EngineInfo kEngines[] = {
    {Kind::FM1_8P, "fm1-8p", "FM1-8P"},
    {Kind::BASS_303, "303", "303"}, // Open303 (bass303/open303_hosted.h)
};
inline constexpr int32_t kNumEngines = sizeof kEngines / sizeof kEngines[0];

/// The engine a file names: NONE for a name this build doesn't know (a later DeluQ's engine).
Kind kindOfSavedName(const char* savedName);
/// Its row; nullptr for NONE.
const EngineInfo* infoOf(Kind kind);

/// There is no synth mode for a hosted engine: a Sound with one is in the Deluge's FM mode (no Deluge filter, noise
/// or osc types) and the Slot says which engine plays it. In the synth mode menu each engine is an option of its
/// own, the engines in kEngines' order from option `at` on, the Deluge's later modes after them. These map between
/// the menu's option and (the Sound's mode number, its engine); the menu (engine patch 0019) holds no list.
namespace menu {
constexpr int32_t optionOf(int32_t mode, Kind kind, int32_t at) {
	for (int32_t i = 0; i < kNumEngines; i++) {
		if (kEngines[i].kind == kind) {
			return at + i;
		}
	}
	return mode < at ? mode : mode + kNumEngines;
}
constexpr Kind kindOf(int32_t option, int32_t at) {
	return (option >= at && option < at + kNumEngines) ? kEngines[option - at].kind : Kind::NONE;
}
/// `hostMode`: the mode a hosted sound is in (SynthMode::FM's number).
constexpr int32_t modeOf(int32_t option, int32_t at, int32_t hostMode) {
	return option < at ? option : option < at + kNumEngines ? hostMode : option - kNumEngines;
}
/// Puts the engines' names into the menu's options, from `at` on.
template <typename Options>
void addNames(Options& options, int32_t at) {
	for (int32_t i = 0; i < kNumEngines; i++) {
		options.insert(options.begin() + at + i, kEngines[i].menuName);
	}
}
} // namespace menu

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
	/// The engine's name in a file; "" for an empty slot.
	[[nodiscard]] const char* savedName() const;
	/// A "hosted..." tag or attribute of a sound's file: hostedEngine makes that engine (an unknown name makes none,
	/// so the sound is a plain FM synth), hostedRecord loads its sound (text that isn't a record leaves the engine's
	/// first sound). Any other is skipped: hostedSoundRevision and hostedVoices are for readers of the file, and a
	/// later DeluQ's tags are not this build's. True when the slot holds an engine afterwards.
	bool readTag(const char* name, const char* value);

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
