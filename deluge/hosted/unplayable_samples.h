/* SPDX-License-Identifier: GPL-3.0-or-later */
// The sample files a song or a preset uses that the engine could not play: missing from the card, or refused (over
// 96 kHz, 64-bit float, compressed, more than two channels, empty, too big). The Deluge's loader skips such a file
// without a word and the sound is silent there. The engine patch (0050) notes each one as the loader fails on it, and
// says so once, in a popup, when the song or the preset has loaded.
//
// Plain C++ with no firmware: the text of the popup is made here, so that it can be tested alone. All of it runs on
// the firmware's thread (the loaders do).
#pragma once

#include <cstddef>
#include <cstdint>

namespace hosted::unplayable {

/// Why a file could not be played.
enum class Why : uint8_t {
	MISSING, ///< not on the card (or not readable)
	REFUSED, ///< there, but the engine can't play it
	UNFINISHED, ///< a recording that the power or the card cut off: the clip plays what there is, or, an overdub, what it had before
};

/// A load begins: forget what the last one noted.
void begin();

/// A file failed to load. An empty path is no file (a sample slot nobody filled in), and a path noted already in this
/// load counts once: a song's samples are tried again as it loads.
void note(char const* path, Why why);

/// How many different files have been noted since begin().
int32_t count();

/// What to tell the player, in `text` (zero-terminated, at most `size` bytes with the zero), and forgets the files:
/// "MISSING: Kick.wav +3" (the first file noted, and how many more), or "CAN'T PLAY: Kick.wav" when the first was
/// there but refused, or "NOT FINISHED: Kick.wav". False, and nothing written, if no file was noted.
bool take(char* text, size_t size);

} // namespace hosted::unplayable
