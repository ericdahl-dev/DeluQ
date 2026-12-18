// The touch strip (touch_strip_command.h) in the running firmware (headless profile): a task of the firmware's own
// scheduler bends the instrument of the clip that is up as the surface asks, and publishes where the view that is up
// stands among its rows.
#pragma once

namespace touch_strip_command {

/// Starts the task. On the firmware's thread, after start-up.
void install();
/// What the task runs: applies the latest bend asked for, and publishes the row place.
void poll();
/// Stops the task; a bend still waiting is dropped, and no place is published.
void uninstall();

} // namespace touch_strip_command
