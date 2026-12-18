// The Push 2's User Port over ALSA rawmidi, in and out, non-blocking (midi_port.h). Checked on the board, not by the
// unit tests.
//
// Push 2 doc (Ableton's "Push 2 MIDI and Display Interface Manual", github.com/Ableton/push-interface), MIDI Interface
// Access and MIDI Mode: the Push 2 has two USB MIDI ports, the Live Port (port 1) and the User Port (port 2). In User
// mode (Set MIDI Mode, command 0A, mode 1) it ignores non-sysex MIDI coming in on the Live Port and sends all of its
// own non-sysex MIDI (pads, buttons, encoders, touch strip) out of the User Port only. Sysex is taken on both ports,
// and each reply goes back on the port its request came in on; the reply to Set MIDI Mode goes out on both. So the
// surface talks to the User Port only: its LED messages are taken there in User mode, and its palette requests'
// replies come back there.
#pragma once
#include "midi_port.h"
#include <memory>

namespace surface {

/// Opens the rawmidi subdevice whose name holds "Push 2 User Port" (ALSA names it "Ableton Push 2 User Port"; on the
/// UNO Q, hw:1,0,1 today, but the card's number is looked up, not assumed), for input and output, non-blocking. Null
/// if there is none or it won't open: one line on stderr says why, unless quiet (the surface runner looking again for
/// a Push 2 that isn't there, every second).
std::unique_ptr<MidiPort> openPush2UserPort(bool quiet = false);

} // namespace surface
