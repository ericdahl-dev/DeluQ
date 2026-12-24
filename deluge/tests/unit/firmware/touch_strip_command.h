// The Push 2's touch strip and the firmware (docs/push2-ux-spec.md 7.3): where the view that is up is among its rows, which
// the firmware says (command_path::says()) and the surface shows on the strip's LEDs and keeps a swipe within. The bend it
// asks for in Note view is a command (command.h, Bend); row scrolling is the Y encoder's (front_panel.h). No firmware
// headers.
#pragma once

namespace touch_strip_command {

/// Where the view that is up stands among its rows: how many rows it can still scroll down (below) and up (above), as
/// the Y encoder's turn would.
struct RowPlace {
	int below;
	int above;
	bool operator==(RowPlace const&) const = default;
};

} // namespace touch_strip_command
