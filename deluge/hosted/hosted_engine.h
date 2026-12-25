/* SPDX-License-Identifier: GPL-3.0-or-later */
// A hosted engine: a whole synth that is not the Deluge's own, played by one Sound in place of its Voices
// (README.md). The Sound gives it notes, bends and params; it picks its own voices and adds its block to the Sound's
// buffer, before the Sound's effects. fm1-8p is the first (fm18p_hosted.h); the 303 and the Minimoog are meant to
// follow, so nothing here names a particular synth.
//
// What a caller must know:
// - One context at a time. An engine takes no locks: every call, render included, comes from the audio routine (or
//   from wherever nothing else is calling it). With Sounds rendered on several cores, one engine is one unit of work.
// - No call allocates or blocks. Integer maths, or single-precision float that is deterministic: no double, built
//   without fused multiply-add (-ffp-contract=off), nothing left to denormals. An engine that uses float says so in
//   its header.
// - An engine shares no state with another engine or with the rest of the program (no statics that change), so a
//   whole engine can be one job on another core.
// - There is no Deluge Voice behind a note. The engine has voiceLimit() voices of its own and steals among them; the
//   Deluge's culler neither sees nor frees them. sounding() is the Sound's only way to know that a tail is still out.
// - Wherever the Sound ends its own voices (stop, a song swap, a preset change, a clip deleted while it plays), it
//   must end the engine's too: allNotesOff() where voices would release, allSoundOff() where they would be cut.
// - This header uses no firmware types, so the engine side builds without the firmware.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace hosted {

/// One of an engine's live controls, as a screen needs it.
struct ControlInfo {
	const char* name; ///< at most 8 characters; "" for a slot the engine doesn't use
	bool bipolar;     ///< the bar starts at the center
	uint8_t choices;  ///< 0: continuous; otherwise the number of positions
};

class Engine {
public:
	virtual ~Engine() = default;

	/// Live controls: the eight things of this engine a player turns and automates. The Deluge keeps each as an
	/// ordinary param ("hosted control 1 to 8"), so recording, drawing, undo and saving are the Deluge's own; what
	/// a control is called, what it does and how its value reads are the engine's. A position is a Deluge param
	/// value, the whole signed 32-bit range (control_curves.h), so the caller knows nothing about units.
	/// The controls lie on top of the record: save() gives the record's own values whatever the controls play, and
	/// a control nobody has set plays the record's value. An engine with fewer than eight leaves the rest nameless.
	static constexpr int32_t kControls = 8;
	[[nodiscard]] virtual ControlInfo controlInfo(int32_t /*control*/) const { return {"", false, 0}; }
	/// Where the control stands for the loaded record: setControl(i, patchPosition(i)) plays exactly the record.
	[[nodiscard]] virtual int32_t patchPosition(int32_t /*control*/) const { return 0; }
	/// Whether the control does nothing with the sound that is loaded (a loudness envelope's times on a tone whose amp
	/// is a gate): a screen says so, and a host turns nothing, so that no edit nobody hears is saved.
	[[nodiscard]] virtual bool controlIdle(int32_t /*control*/) const { return false; }
	/// Plays the control at a position, from the next render on. No allocation: the audio routine calls it.
	virtual void setControl(int32_t /*control*/, int32_t /*position*/) {}
	/// The value at a position as a screen shows it, unit included ("1.20 kHz"), with a closing 0; "" for no room.
	virtual void controlText(int32_t /*control*/, int32_t /*position*/, std::span<char> text) const {
		if (!text.empty()) {
			text[0] = 0;
		}
	}

	/// MIDI note 0..127 and velocity 1..127; anything else is ignored.
	virtual void noteOn(int32_t note, int32_t velocity) = 0;
	virtual void noteOff(int32_t note) = 0;
	/// Every note is released, held by the pedal or not; tails ring out.
	virtual void allNotesOff() = 0;
	/// Silence now, without tails: a stop that must not ring.
	virtual void allSoundOff() = 0;
	/// A kit chokes this drum (another of its choke group was hit): end what sounds, quickly. Cut, unless the engine
	/// has something gentler.
	virtual void choke() { allSoundOff(); }
	virtual void sustainPedal(bool down) = 0;
	/// -8192..8191 around the center, over the engine's own bend range.
	virtual void pitchBend(int32_t bend) = 0;

	/// The engine's own params, 0..paramCount()-1, in its own units; a value out of range is clamped. These are the
	/// record's values: a live control on top of one goes on playing its own position.
	[[nodiscard]] virtual int32_t paramCount() const = 0;
	virtual void setParam(int32_t id, int32_t value) = 0;
	[[nodiscard]] virtual int32_t param(int32_t id) const = 0;

	/// Adds `frames` frames to `stereo` (left, right, left, ...; Q31, at the level a Sound's summed voices have).
	/// Any block size; the result does not depend on how a stretch of time is cut into blocks.
	virtual void renderAdd(int32_t* stereo, size_t frames) = 0;
	/// A note or a tail is still coming out (attack through release). False means render would add silence, but
	/// for effects inside the engine that ring on (a chorus line draining), which the Sound's own tail time covers.
	[[nodiscard]] virtual bool sounding() const = 0;
	[[nodiscard]] virtual int32_t voiceLimit() const = 0;

	/// The sound as bytes, for a song or a preset: the engine's own record. save returns the bytes written, 0 when
	/// `record` is too small (maxRecordBytes() always fits). load returns false, and changes nothing, for bytes that
	/// are not a record it reads; a good load releases every note first.
	[[nodiscard]] virtual size_t maxRecordBytes() const = 0;
	virtual size_t save(std::span<uint8_t> record) const = 0;
	virtual bool load(std::span<const uint8_t> record) = 0;
	/// Which sound the engine's code makes of a record: saved beside it, so a later engine can tell an older save.
	[[nodiscard]] virtual int32_t soundRevision() const = 0;
	/// The sound's name, safe for XML and the screens: A-Z, a-z, 0-9, space, '-' and '_' only, never empty.
	[[nodiscard]] virtual const char* name() const = 0;
};

/// A record as text, for a song's XML: lower-case hex, two digits a byte, with a closing 0. Returns the characters
/// written (without the 0), or 0 when `text` has no room for 2 * bytes + 1.
size_t recordToHex(std::span<const uint8_t> record, std::span<char> text);
/// And back: returns the bytes, or 0 for text that isn't whole hex bytes (either case), is empty, or doesn't fit.
size_t hexToRecord(const char* text, std::span<uint8_t> record);
/// Copies `from` into `to` as a name safe for XML and the screens: every other character becomes '_', spaces at the
/// ends go, and an empty result becomes `fallback`.
void sanitizeName(const char* from, std::span<char> to, const char* fallback);

} // namespace hosted
