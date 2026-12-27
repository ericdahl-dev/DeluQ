// The question before a song is loaded over work that isn't saved (docs/ux/push-everyday.md, section 5): SAVE, THEN
// LOAD, LOAD ANYWAY or CANCEL. Asked when a song is chosen in the song browser, by Master or by Browse, and the song's
// work has changed since it was loaded or last saved (song_changes.h: by what a save would write). Performance alone
// (which clips play, mutes, the song's volume, the tempo) never asks: the song browser says it.
//
// The same is asked before a new song (Shift + Browse), in the place of the Deluge's own Clear song?, which stays for a song
// with nothing to lose: SAVE, THEN NEW, NEW ANYWAY or CANCEL.
//
// The firmware tells the two moments it alone knows (engine patch 0055, deluge/hosted/song_file_hooks.h): a song
// chosen, and a save that succeeded. The MIDI command for the next song, the start song and the host's own loads don't
// go that way and are never asked about. But while the question before a new song is open, or its answer is under way, the
// MIDI command does nothing, as with a browser open: the player is being asked about the work that load would lose.
//
// The firmware's thread, all of it. The surface reads load_question_state.h.
#pragma once
#include "load_question_state.h"
#include "song_changes.h"

namespace load_question {

/// Takes the hooks. Once, before the first song.
void install();
void uninstall();

/// A song has come up, loaded or new: it is as its file. Its sums, which later ones are compared with, are taken once
/// the load has settled: at the next state() with the song browser gone, or before the first comparison.
void songIsUp();

/// What has changed since.
struct Changed {
	bool work = false;
	bool performance = false;
};
Changed changed();

/// The question as it is, and as it is said to the surface (said()). Closed by itself once the song browser isn't the UI
/// on top any more. As often as the firmware's thread likes: the song's sums are taken once after a load and once as the
/// song browser has opened, and never while a song loads or anything else is under way (a UI mode).
State state();

/// Whether the MIDI command for the next song is to do nothing now, as above. With the question open it says why.
bool holdsNextSong();

/// An answer. Nothing without an open question. saveThenLoad saves under the name the question shows, a free one, never
/// over a file, and loads only if that worked: otherwise the question stays, failed, with CANCEL first. True if the
/// state changed.
bool answer(Choice choice);

} // namespace load_question
