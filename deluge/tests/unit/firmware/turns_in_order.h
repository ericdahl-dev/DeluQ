// The encoders' turns in order with the pads and buttons, at the firmware's end (docs/adr/0011-commands-in-order.md). The
// firmware reads the PIC's bytes in one task, a byte every 5 ms or so, and the encoders in another, so what is held while an
// encoder turns could be let go before all of the turn was taken: Shift, say, for a fast turn's last detents. With this:
//
// - A turn begins once the firmware has read the presses made before it (host_encoder_pins::turnAfter()).
// - A button's press or release, and a pad's release, is read once the turns made before it have been taken, though it waits
//   no longer than kLongestWait. What is behind it waits with it.
// - The Push's Master knob is a command (command.h, TurnMaster), and counts as a turn here.
// - A pad's press waits for no turn: a knob turning never holds up the pads.
// - A turn of a black encoder is taken a detent at each run of the encoder task, a millisecond or two apart, not over the
//   four runs that the pins' changes take, so that what waits doesn't wait long.
#pragma once

namespace turns_in_order {

/// On the firmware's thread, after start-up.
void install();
void uninstall();

/// The firmware leaves turns alone while the card is busy or stems are exported: what is held back for one goes on after
/// this long, in seconds, and so does what follows, until the turns have been taken.
inline constexpr double kLongestWait = 0.1;

} // namespace turns_in_order
