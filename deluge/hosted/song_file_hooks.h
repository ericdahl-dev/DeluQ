/* SPDX-License-Identifier: GPL-3.0-or-later */
// What the firmware tells or asks whoever hosts the engine about a song's file. Two moments that only its own UIs know (engine
// patch 0055): a song has been chosen in the song browser, before it is loaded over the one that is there; and a save of
// the song has succeeded. And, while the host only looks at what a save would write, which of a kit's drums those are
// (engine patch 0102). A host that has nothing to say leaves them null, and the firmware is as it was.
//
// Plain C++ with no firmware but the names of its classes. All are called on the firmware's thread.
#pragma once

#include <span>

class Drum;
class InstrumentClip;
class Kit;
class Song;

namespace hosted::song_file {

/// A song was chosen in the song browser (LoadSongUI::enterKeyPress()). True: don't load it now, the host has a
/// question to ask first and loads it itself, or not. Null: load.
extern bool (*asksBeforeLoad)();

/// The song's file has been written and is in its place (the end of SaveSongUI::performSave()). Not called for a save
/// that failed, or that stopped at a question of its own.
extern void (*saved)();

/// Set only while Song::writeToFile() runs for a look, with nothing written to a file. A save of a song gives a kit's drums the
/// order of a clip's rows, deletes the drums no clip has a row for and with that drops the undo history (Kit's
/// writeDataToFile()). For a look the kit asks here instead, and stays as it is: the drums a save would write, in its order.
/// orderFrom is the clip whose rows give it, or null. What it returns holds until the next call.
extern std::span<Drum* const> (*drumsForALook)(Kit& kit, InstrumentClip* orderFrom, Song& song);

} // namespace hosted::song_file
