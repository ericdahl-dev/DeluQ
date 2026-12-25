// A song that has just been loaded starts as it was saved: what was played on the Push 2 while it loaded is forgotten
// (Eric, 2026-12-24). The firmware can't take it meanwhile, and would play it into the new song. That is, all that the
// firmware hasn't read when the song's view opens: the presses of pads and buttons, each with its release; the encoders'
// turns; and the pads of Note view (note repeat's). The front panel forgets what still waits
// there, as it sees the song change. What was held before the load and has been let go since is
// let go. The commands asked for on the old song are dropped by the Command path itself (command_path.h).
//
// Headless profiles only. setUIForLoadedSong(), which the firmware calls as it opens the view of a song it has loaded, or of
// a cleared one, is wrapped at link time (CMakeLists.txt).
#pragma once

namespace song_loads {

/// The firmware's thread: forgets it all, now.
void forgetInput();

/// The firmware's thread: called too as it does; null for none. For note repeat, which not every program has.
void forgetTooWith(void (*forget)());

} // namespace song_loads
