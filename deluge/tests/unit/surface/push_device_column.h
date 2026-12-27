// A column of the Push 2's Device page, one control under its encoder: its name, its value, its bar and AUTO, or why it does
// nothing (docs/ux/push-device-page.md, section 2). HAZE's page (push_haze_page.h) has the same columns.
#pragma once
#include "push_device_input.h"
#include "push_page.h"
#include <cstdint>

namespace surface::device {

/// What lies over the page, as far as it changes what is drawn under it.
struct Over {
	bool popup; ///< The banner: no values, whose lower rows would stick out under it
	bool dock;  ///< The dock hides some columns' values, which a touch then shows in the name's place
};

/// Column i. ink: the bar's color. touched: a finger is on its encoder.
void drawColumn(push_page::Canvas const& s, int i, Control const& control, uint16_t ink, bool touched, Over over);

} // namespace surface::device
