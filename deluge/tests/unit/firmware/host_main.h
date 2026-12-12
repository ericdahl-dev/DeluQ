// The firmware's start-up and main loop on a Linux host, headless (DELUGE_HOST_MAIN_LOOP): deluge.cpp's deluge_main()
// without its hardware set-up, then the firmware's own task scheduler (OSLikeStuff/task_scheduler) in this thread.
#pragma once

namespace host_main {
// Starts the firmware as deluge_main() does, without the hardware: settings, the audio engine, the blank song.
void boot();
// Runs the firmware's tasks (deluge.cpp's registerTasks()) on its task scheduler, in this thread, for this long.
void run(double seconds);
} // namespace host_main
