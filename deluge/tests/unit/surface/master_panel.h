// What the Push 2's Master knob does now, in words (the design: docs/ux/push-everyday.md, section 2): what the panel
// right of the OLED's picture says (push_oled_view.h). Whoever decides what the knob does fills it in; whoever draws it
// decides nothing. Plain data.
#pragma once
#include <optional>
#include <string>

namespace surface {

struct MasterPanel {
	bool shown = true;  ///< Not without a song
	bool shift = false; ///< Shift is held: the label is SHIFT + MASTER, and the rest what that does
	/// What a turn does, in capitals: "SELECT", "SECTION 3", "STOP ALL", "PRESET". At most 14 characters. Not drawn with
	/// a volume, which is always SONG VOLUME.
	std::string does;
	/// The line under it: "PRESS: LOAD", "WHEN THE LOOP ENDS"; with a volume, what Shift would do: "SHIFT: PRESET". At
	/// most 21 characters, or empty.
	std::string under;
	bool lasting = false; ///< The line under it is a warning: CAN'T BE UNDONE
	bool stops = false;   ///< A turn stops everything: red, in a frame, filled once Master is touched
	bool touched = false; ///< A finger is on Master, or it was just turned
	std::optional<int> volume; ///< The song's volume as its knob position, 0 to 128, when that is what Master turns
	bool operator==(MasterPanel const&) const = default;
};

} // namespace surface
