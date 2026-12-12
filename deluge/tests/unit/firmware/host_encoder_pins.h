// The Deluge's encoders' pins, as the firmware reads them (readInput(), port 1): each encoder is two quadrature pins,
// A and B, which hid/encoders.cpp polls and decodes into detents (black encoders) or edges (gold knobs). A turn asked
// for here, e.g. a Push 2 encoder's from the surface core, changes the pins as the encoder's contacts would, one pin
// change each time the firmware polls them, so the firmware reads it as it reads a real turn.
#pragma once
#include "surface_core.h"
#include <cstdint>
#include <optional>

namespace host_encoder_pins {
/// Turns a Deluge encoder by this many detents, positive clockwise; each call at most 1000 either way (more is 1000).
/// From any thread, without blocking: the firmware reads the turn over its next polls of the pins, four pin changes a
/// detent (a gold knob's turn two more, which confirm its last edge). An encoder value outside DelugeEncoder is
/// ignored. Turns asked for before the firmware takes them add up, past 1000 too, as the firmware's own detent count
/// does: a turn and an equal one the other way, both waiting, cancel. The firmware holds a gold knob's edges in 8 bits
/// (ContinuousEncoder), so more than 31 detents of a gold knob between two of its encoder task's runs wrap.
void turn(surface::DelugeEncoder encoder, int detents);
/// Every turn the surface core asks for (Output::encoderTurns), in order.
void turn(surface::Output const& output);
/// What an encoder's pin reads, 1 high or 0 low; nothing for any other pin. Only the firmware's thread reads the pins.
std::optional<uint16_t> read(uint8_t port, uint8_t pin);
} // namespace host_encoder_pins
