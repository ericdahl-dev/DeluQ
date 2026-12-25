#include "turns_in_order.h"
#include "command_path.h"
#include "hid/encoders.h"
#include "host_encoder_pins.h"
#include "scheduler_api.h"
#include "serial_ports.h"

namespace turns_in_order {
namespace {
namespace encoders = deluge::hid::encoders;

double waitingSince = -1; ///< When the byte that waits was first held back, or -1 for none
bool gaveUp = false;      ///< Whether one has waited kLongestWait, and the turns still haven't been taken

/// The firmware's thread: as DetentedEncoder counts one from the pins.
void detent(front_panel::Encoder encoder, int one) {
	switch (encoder) {
	case front_panel::Encoder::SCROLL_X: encoders::scrollX.restore(one); break;
	case front_panel::Encoder::SCROLL_Y: encoders::scrollY.restore(one); break;
	case front_panel::Encoder::TEMPO: encoders::tempo.restore(one); break;
	case front_panel::Encoder::SELECT: encoders::select.restore(one); break;
	default: break; // The gold knobs' edges come from the pins
	}
}

/// Whether the firmware has counted turns that it hasn't acted on yet.
bool untaken() {
	return encoders::scrollX.pending() || encoders::scrollY.pending() || encoders::tempo.pending()
	       || encoders::select.pending() || encoders::mod0.pending() || encoders::mod1.pending();
}

/// The firmware's thread: whether it may read the button's byte, or the release, that is next.
bool mayRead() {
	if (!host_encoder_pins::turning() && !untaken()
	    && !command_path::queue().masterWaits(serial_ports::picBytesRead())) {
		waitingSince = -1;
		gaveUp = false;
		return true;
	}
	double const now = getSystemTime();
	if (waitingSince < 0) {
		waitingSince = now;
	}
	gaveUp |= now - waitingSince >= kLongestWait;
	return gaveUp;
}
} // namespace

void install() {
	waitingSince = -1;
	gaveUp = false;
	host_encoder_pins::giveDetentsTo(&detent);
	serial_ports::setPicGate(&mayRead);
}

void uninstall() {
	serial_ports::setPicGate(nullptr);
	host_encoder_pins::giveDetentsTo(nullptr);
}

} // namespace turns_in_order
