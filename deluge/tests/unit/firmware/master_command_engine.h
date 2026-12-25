// The Push 2's Master knob in the running firmware (docs/ux/push-everyday.md section 2). Outside menus and browsers it is
// the song's volume, and with Shift what the Deluge's SELECT turns there: the next section, a preset. In a menu or a
// browser, or with something held that SELECT changes, it is the Deluge's SELECT. A TurnMaster command (command.h) is
// decided here as it is taken, from the engine as it is then. All on the firmware's thread.
#pragma once
#include "engine_status.h"

namespace master_command {

/// What the knob does now, with Shift and without, for the page to show. Changes nothing and allocates nothing.
void collect(engine_status::Master& master);

/// Whether the knob has another meaning than when this was last asked: Shift pressed or let go, a menu opened. The page is
/// then to say so at once.
bool changed();

/// Another song has taken the last one's place: steps short of a knob position or a detent are dropped.
void forgetSong();

} // namespace master_command
