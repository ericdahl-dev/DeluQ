// The USB MIDI out rings (usb_midi_out.h) connected to the engine's USB host port (host_usb_midi.h), on the firmware
// thread (Dex exz8vwb8): a task of the firmware's scheduler takes the MIDI writer's events (a port found is attached
// to the engine as a hosted USB device, a port gone detached), sends the all notes off a full ring left owed, and when
// playback stops, sends all notes off on each channel with a note held. What the engine sends to a port goes into its
// ring, never to the port itself. With it, and only with it, the main loop dispatches the MIDI/gate output timer
// (pv7czb8k), which sends the engine's queued MIDI.
//
// USB MIDI in (Dex v6gzc943): what each port sent, read by the writer into the slot's input ring, is turned into
// USB-MIDI packets (usb_midi_in.h) and handed to the engine as the hosted device's received data, through the USB
// stack's stand-in (host_usb_midi.h), so the engine's own MIDI routine reads it, as a Deluge's does. A port that goes:
// what it sent before it went is read, then a release for each note it held and its pedal up, and only once the
// engine has read those is it detached (a Deluge leaves a held note held). Ports found meanwhile wait for that.
#pragma once
#include "usb_midi_out.h"

namespace usb_midi_link {

/// How many passes of service() a gone port waits for the engine to read its releases: past that (about a second at the
/// task's 5 ms) it is detached anyway, so that one the engine never reads can't hold up the ports found after it.
constexpr int kDetachWaitPasses = 200;

/// The engine sends to these rings from now on, and the task and the MIDI/gate timer's dispatch run. Firmware thread,
/// while the main loop isn't running.
void install(usb_midi::Out& out);
/// The tasks stopped, and every port the engine had detached: it sends to none. As install().
void uninstall();
/// At the end, the main loop having ended, before what the engine queued is sent: each key still down on a port is let
/// go in the engine, and its sustain pedal up, as when a port goes; and so is each note still held from a pad, whichever
/// view it is held in. So a synth that a track plays gets the note's own note off too. Firmware thread.
void letGo();
/// What the task does, once: the events taken, playback watched.
void service();

} // namespace usb_midi_link
