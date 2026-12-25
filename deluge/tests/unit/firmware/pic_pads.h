// Pads over the PIC link, taken as they come (Dex 3a32d282). The firmware's buttons-and-pads task takes one byte of the
// PIC's every 5 ms, so eight pads pressed together started over 35 ms, and a release, two bytes, took 10. Here a run
// every millisecond takes the pads that wait, several at a time, through the firmware's own reader (readButtonsAndPads()),
// so each byte is read by the same code, in the same order, as ever. The firmware's task runs on, and takes what is left
// to it:
// - a button is always the firmware's own task's, and a pad after one waits 5 ms, as it did: what the button changed (Shift,
//   a view) has as long to take hold;
// - a pad's release waits until 5 ms after the last press, so a tap that arrives all at once still sounds.
#pragma once

namespace pic_pads {

/// One run, on the firmware's thread, from a task. Note repeat's task calls it (note_repeat_engine.h): the scheduler has
/// few places left for tasks, and this wants the same pace, installed at the same time.
void poll();

/// Pads a run takes at most: as many as the engine starts voices between two renders. The rest are taken a millisecond
/// later, after the audio routine if it is due.
constexpr int kPadsARun = 4;
constexpr double kApart = 0.005; ///< The firmware's own task's interval (registerTasks(), deluge.cpp)

} // namespace pic_pads
