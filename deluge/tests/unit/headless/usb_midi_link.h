// The USB MIDI out rings (usb_midi_out.h) connected to the engine's USB host port (host_usb_midi.h), on the firmware
// thread (Dex exz8vwb8): a task of the firmware's scheduler takes the MIDI writer's events (a port found is attached
// to the engine as a hosted USB device, a port gone detached), and when playback stops, sends all notes off on each
// channel with a note held. What the engine sends to a port goes into its ring, never to the port itself.
#pragma once
#include "usb_midi_out.h"

namespace usb_midi_link {

/// The engine sends to these rings from now on, and the task runs. Firmware thread, while the main loop isn't running.
void install(usb_midi::Out& out);
/// The task stopped, and every port the engine had detached: it sends to none. As install().
void uninstall();
/// What the task does, once: the events taken, playback watched.
void service();

} // namespace usb_midi_link
