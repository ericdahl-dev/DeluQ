/* SPDX-License-Identifier: GPL-3.0-or-later */
// Two moments of a song's file that only the firmware's own UIs know, told to whoever hosts the engine (engine patch
// 0055): a song has been chosen in the song browser, before it is loaded over the one that is there; and a save of
// the song has succeeded. A host that has nothing to say leaves both null, and the firmware is as it was.
//
// Plain C++ with no firmware. Both are called on the firmware's thread.
#pragma once

namespace hosted::song_file {

/// A song was chosen in the song browser (LoadSongUI::enterKeyPress()). True: don't load it now, the host has a
/// question to ask first and loads it itself, or not. Null: load.
extern bool (*asksBeforeLoad)();

/// The song's file has been written and is in its place (the end of SaveSongUI::performSave()). Not called for a save
/// that failed, or that stopped at a question of its own.
extern void (*saved)();

} // namespace hosted::song_file
