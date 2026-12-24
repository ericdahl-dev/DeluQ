#include "pic_pads.h"
#include "extern.h"
#include "scheduler_api.h"
#include "serial_ports.h"

namespace pic_pads {

void poll() {
	using serial_ports::PicEvent;
	static bool polling = false; // a pad played can reach the scheduler again (yield()), and so this
	static uint32_t seen = 0;    // serial_ports::PicTaken::count, when last looked at
	static double lastAt = -1;   // when the last event was taken: no earlier than it was
	static double pressAt = -1;  // and the last pad's press
	if (polling || sdRoutineLock) {
		return; // while the card routine runs the firmware takes few pads: its own task sees to that
	}
	polling = true;
	for (int pads = 0;; pads++) {
		auto const taken = serial_ports::picTaken();
		double const now = getSystemTime();
		if (taken.count != seen) {
			seen = taken.count;
			lastAt = now;
			if (taken.last == PicEvent::padPress) {
				pressAt = now;
			}
		}
		PicEvent const next = serial_ports::picNext();
		bool const pad = next == PicEvent::padPress || next == PicEvent::padRelease;
		if (pads == kPadsARun || !pad || (taken.last == PicEvent::other && now - lastAt < kApart)
		    || (next == PicEvent::padRelease && now - pressAt < kApart)) {
			break;
		}
		// The firmware's reader takes a byte a call, and a release is two. It says no when it can't take the pad now, and
		// has put it back.
		while (serial_ports::picTaken().count == taken.count && readButtonsAndPads()) {
		}
		if (serial_ports::picTaken().count == taken.count) {
			break;
		}
	}
	polling = false;
}

} // namespace pic_pads
