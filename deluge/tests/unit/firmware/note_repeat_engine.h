// Note repeat in the running firmware (headless profile): the repeater the surface plays (note_repeat.h), polled by a
// task of the firmware's own scheduler, which presses the pads as the firmware's pad reader does
// (matrixDriver.padAction()), at the velocity each was struck with.
#pragma once

namespace note_repeat {

/// Starts polling surfaceRepeater(). On the firmware's thread, after start-up; until then, and after uninstall(), the
/// surface sees no Note view, so it plays every pad on the front panel. Its task takes the pads waiting on the PIC link
/// too (pic_pads.h).
void install();
/// What the task runs, about every millisecond: the tests call it as they step the song.
void poll();
/// Releases every pad the repeater holds and stops polling. On the firmware's thread.
void uninstall();

/// Calls hook on the firmware's thread just before each press the repeater gives the firmware, one it can't take yet
/// too; null, the default: none. For the pad latency probe (pad_latency.h).
void setPressHook(void (*hook)());

} // namespace note_repeat
