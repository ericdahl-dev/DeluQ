// The firmware's end of the surface adapter: the Push 2 played as the Deluge's front panel. It holds the front panel over
// the PIC link and the encoders' pins (../firmware/front_panel.h, through the PIC's Plug: front_panel_plug.h), on which the
// Push session (push_session.h) plays what the Push 2's controls mean, and reads what the firmware shows. The Push 2 itself
// is not here. The OLED image is not moved: pump() says when there is a new one, and mirror() holds it.
// Used from one thread, not the firmware's real-time one: it allocates.
#pragma once
#include "front_panel.h"
#include "front_panel_plug.h"
#include "push_session.h"
#include "scroll_command.h"
#include <cstdint>

namespace surface {

/// Plugs into the PIC's serial port item; while the link lives, the Push 2 is what's connected to it.
class Link {
public:
	/// What to play the Push 2's controls on. It goes to the firmware at the next pump() or sendToFirmware(): presses,
	/// releases, encoder turns and commands, in the order they came.
	front_panel::FrontPanel& panel() { return panel_; }

	/// Sends the firmware what waits, and reads what it has shown since. now: seconds, on any steady clock.
	FirmwareSeen pump(double now);

	/// Between two pumps: what came from the Push 2 goes on to the firmware now, and nothing else is done. What the
	/// firmware shows waits for the next pump().
	void sendToFirmware() { panel_.send(); }

	/// Bytes the firmware sent the PIC that were written over before pump() drained them, since the link was made.
	uint64_t picBytesLost() const { return panel_.picBytesLost(); }

	/// The front panel as the firmware last showed it.
	front_panel::Mirror const& mirror() const { return panel_.mirror(); }

	/// How long a scroll may wait for the firmware to take it before the link gives up on it (scroll_command::cancel()):
	/// what waits behind it on the front panel then goes on. The firmware takes one within a poll, or after the last
	/// scroll's animation; it takes none while a song loads.
	static constexpr double kScrollGiveUpAfter = 0.5;

private:
	/// Gives up on a scroll waiting longer than kScrollGiveUpAfter, and reads which screens were refused.
	void scrollsTaken(double now, FirmwareSeen& seen);

	front_panel::PlugPort port_;
	front_panel::PicFrontPanel panel_{port_};
	double scrollAskedAt_ = -1; ///< When the scroll waiting was first seen waiting, or -1
	uint32_t asksSeen_ = 0;      ///< scroll_command::asks when scrollAskedAt_ was set
	/// scroll_command::screensRefused as last seen: earlier, later
	uint32_t refusedSeen_[2]{scroll_command::screensRefused[0].load(), scroll_command::screensRefused[1].load()};
};

} // namespace surface
