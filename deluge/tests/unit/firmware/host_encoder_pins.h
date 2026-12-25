// The Deluge's encoders' pins, as the firmware reads them (readInput(), port 1): each encoder is two quadrature pins,
// A and B, which hid/encoders.cpp polls and decodes into detents (black encoders) or edges (gold knobs). A turn asked
// for here, e.g. by the front panel (front_panel.h) for a Push 2 encoder's, changes the pins as the encoder's contacts would, one pin
// change each time the firmware polls them, so the firmware reads it as it reads a real turn. In the engine the black
// encoders' turns come quicker, a detent a poll (giveDetentsTo()).
#pragma once
#include "front_panel.h"
#include <cstdint>
#include <optional>

namespace host_encoder_pins {
/// Turns a Deluge encoder by this many detents, positive clockwise; each call at most 1000 either way (more is 1000).
/// From any thread, without blocking: the firmware reads the turn over its next polls of the pins, four pin changes a
/// detent (a gold knob's turn two more, which confirm its last edge). An encoder value outside front_panel::Encoder is
/// ignored. Turns asked for before the firmware takes them add up, past 1000 too, as the firmware's own detent count
/// does: a turn and an equal one the other way, both waiting, cancel. The firmware holds a gold knob's edges in 8 bits
/// (ContinuousEncoder), so more than 31 detents of a gold knob between two of its encoder task's runs wrap.
void turn(front_panel::Encoder encoder, int detents);
/// As turn(), but not begun before the firmware has read this many of the PIC link's bytes (serial_ports::picBytesRead()):
/// the turn comes after the presses before it. From one thread, whichever it is, without blocking; if kMostWaiting wait
/// already, it adds up with those under way, as turn()'s do.
void turnAfter(uint32_t picBytes, front_panel::Encoder encoder, int detents);
inline constexpr uint32_t kMostWaiting = 64;
/// The firmware's thread: whether a turn that can begin, or has, hasn't been read to its end.
bool turning();
/// The firmware's thread: the turns asked for until now that it hasn't read are dropped. One under way ends with its
/// detent, so the pins come to rest.
void forget();
/// The firmware's thread: from now on a black encoder's turn is given to the firmware as detents, 1 or -1 at each poll,
/// and its pins rest. Null, as at first: its pins turn. For whoever has the firmware's encoders (turns_in_order.h).
void giveDetentsTo(void (*detent)(front_panel::Encoder encoder, int one));
/// What an encoder's pin reads, 1 high or 0 low; nothing for any other pin. Only the firmware's thread reads the pins.
std::optional<uint16_t> read(uint8_t port, uint8_t pin);
} // namespace host_encoder_pins
