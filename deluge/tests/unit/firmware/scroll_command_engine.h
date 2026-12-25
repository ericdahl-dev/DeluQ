// The scroll command (scroll_command.h) in the running firmware (headless profile): a task of the firmware's own
// scheduler takes the scrolls the surface asked for, on the firmware's thread, and publishes which ways the view that
// is up can scroll.
#pragma once

namespace scroll_command {

/// Starts the task. On the firmware's thread, after start-up.
void install();
/// What the task runs: takes one waiting scroll, if the firmware can take it now, and publishes what is possible.
void poll();
/// The firmware's thread: drops the scroll asked for, if one waits: what is behind it on the front panel goes on.
void forget();
/// Stops the task; scrolls still waiting are dropped, and nothing is possible.
void uninstall();

} // namespace scroll_command
