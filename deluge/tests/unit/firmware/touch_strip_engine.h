// The touch strip in the running firmware (headless profile): what a Bend command does (command_path_engine.h), and where
// the view that is up stands among its rows, for its LEDs.
#pragma once
#include "touch_strip_command.h"
#include <optional>

namespace touch_strip_command {

/// Another song has taken the last one's place. A bend held then stays with the one that has gone: the new song isn't bent
/// until the strip has been let go.
void forgetSong();
/// Nobody plays the strip any more, or not yet: no bend is held.
void reset();

/// Where the view that is up stands among its rows: a clip's rows in the clip view; nothing elsewhere. Reads only.
std::optional<RowPlace> rowPlace();

} // namespace touch_strip_command
