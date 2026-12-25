// The scroll in the running firmware (headless profile): the command's act() (command_path_engine.h) is in
// scroll_command_engine.cpp, and what the view can do is said from the Command path's task.
#pragma once

namespace scroll_command {

/// The firmware's thread, often: says which ways the view that is up can scroll (possible()), every kSayEvery seconds.
void say();
inline constexpr double kSayEvery = 0.005;

} // namespace scroll_command
