// The wait of a firmware freeze (FREEZE_WITH_ERROR, Dex 1xh6b3ca): the Deluge shows the error, waits for a press of the
// select encoder and carries on where it was. The host's wait is the firmware's own (wait_for_select_encoder_press(),
// hid/display/display.cpp), with two differences: it sleeps between looks at the PIC link, where the Deluge spins (here
// that would hold a core at a real-time priority until the spin guard stepped in, ADR 0009), and a stop asked for
// (host_stop.h) ends it too, so the engine still stops cleanly.
//
// It runs on the firmware's thread, wherever the firmware froze: in the audio routine, in a card operation, in any
// task. It calls nothing of the firmware's but the PIC link, takes no lock, and nothing else in the process waits for
// the firmware's thread, so the surface runner goes on bringing the presses and showing the screens.
//
// Off until enabled: where nobody can press the select encoder (the tests, the bounce, the voice benchmark, start-up),
// a freeze ends the program through the host's failure path instead (popup_display.cpp).
#pragma once

namespace freeze_wait {

/// Freezes wait from now on. onWait is called on the firmware's thread as a wait begins (true) and ends (false): the
/// DeluQ instance silences the sound card meanwhile.
void enable(void (*onWait)(bool waiting));
void disable();
bool enabled();

/// The firmware's thread: returns at a new press of the select encoder (true), or once a stop is asked for (false). A
/// press before the wait or a release isn't one, so the press that caused the freeze doesn't end the wait, nor its end.
/// Whatever else is pressed or let go meanwhile is dropped, as on the Deluge.
bool untilSelectPress();

/// The firmware's thread: how long it has waited in all, in seconds, for timings that shouldn't count it.
double secondsWaited();

} // namespace freeze_wait
