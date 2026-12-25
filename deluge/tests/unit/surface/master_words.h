// What the Push 2's Master knob does, in the words of its panel and of its box on the Mix and Device pages (the design:
// docs/ux/push-everyday.md, section 2), from what the engine says (engine_status::Master). Pure.
#pragma once
#include "engine_status.h"
#include "master_panel.h"
#include "push_page.h"
#include <string>

namespace surface {

/// The panel right of the OLED's picture. touched: a finger is on Master, or it was turned just now.
MasterPanel masterPanel(engine_status::Master const& master, bool touched);

/// The box at the right end of the Mix and Device pages' top strip: none (no text) at rest.
struct MasterBox {
	std::string text;     ///< At most 19 characters
	bool wide = false;    ///< Shift's: over the BPM too. Else the volume's, over the bank
	bool red = false;     ///< A turn stops everything
	bool filled = false;
	bool operator==(MasterBox const&) const = default;
};
MasterBox masterBox(MasterPanel const& panel);
void drawMasterBox(push_page::Canvas const& s, MasterBox const& box);

} // namespace surface
