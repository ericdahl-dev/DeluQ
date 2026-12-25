// The question before a song is loaded over work that isn't saved (docs/ux/push-everyday.md, section 5): SAVE, THEN
// LOAD, LOAD ANYWAY or CANCEL. Asked when a song is chosen in the song browser, by Master or by Browse, and the song's
// work has changed since it was loaded or last saved (song_changes.h: by what a save would write). Performance alone
// (which clips play, mutes, the song's volume, the tempo) never asks.
//
// The firmware tells the two moments it alone knows (engine patch 0055, deluge/hosted/song_file_hooks.h): a song
// chosen, and a save that succeeded. The MIDI command for the next song, the start song and the host's own loads don't
// go that way and are never asked about.
//
// The firmware's thread, all of it.
#pragma once
#include "song_changes.h"
#include <cstdint>

namespace load_question {

enum class Choice : uint8_t { saveThenLoad, loadAnyway, cancel };

/// Why a save asked for from the question didn't happen.
enum class Failed : uint8_t { no, overdubsPending, card };

/// What the surface shows and lights.
struct State {
	bool open = false;     ///< The question is asked: nothing is loaded until it is answered
	Failed failed = Failed::no; ///< The save was tried and failed: the title says why, and CANCEL is first
	Choice first = Choice::saveThenLoad; ///< What a press of Master does as the question opens
	bool neverSaved = false; ///< The song has no file yet
	char song[25]{};       ///< The song loaded, cut to 24 characters; empty for one never saved
	char toLoad[25]{};     ///< The song chosen
	bool operator==(State const&) const = default;
};

/// Takes the hooks. Once, before the first song.
void install();
void uninstall();

/// The song is as its file: it has just been loaded, or made, or saved. What it is now is what later is compared with.
void songIsAsItsFile();

/// What has changed since: for the question, and for the song browser's NOT SAVED line.
struct Changed {
	bool work = false;
	bool performance = false;
};
Changed changed();

/// The question as it is. Closed by itself once the song browser isn't the UI on top any more.
State state();

/// An answer. Nothing without an open question. saveThenLoad saves under the next free name, never over a file, and
/// loads only if that worked: otherwise the question stays, failed. True if the state changed.
bool answer(Choice choice);

} // namespace load_question
