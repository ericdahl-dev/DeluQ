// The Push 2's display while it shows the Deluge's OLED (the design: docs/ux/push-everyday.md, section 1): the picture at
// 3x in the middle, and round it what the Push's own controls do: left the selected track and why it is silent, right
// what Master does (master_panel.h), below the names of the eight keys there, lit as the keys are. Pure: viewOf() puts
// the engine's state in its place, render() draws the result.
#pragma once
#include "engine_status.h"
#include "master_panel.h"
#include "push2_frame.h"
#include "push_page.h"
#include <array>
#include <cstdint>
#include <string>

namespace surface::oled_view {

/// Why the selected track is silent, in the design's words.
enum class Silent : uint8_t { no, muted, clipOff, otherSolo };

/// Everything drawn round the OLED's picture.
struct View {
	bool track = false;  ///< A track is selected: without one the left is black
	std::string number;  ///< Its place in the Session grid, from 1; empty for one that isn't in it
	std::string name;    ///< Whole; cut to fit when drawn
	uint16_t color = 0;  ///< trackColor(), full
	Silent silent = Silent::no;
	std::string unsaved; ///< In the song browser, what a load would lose: "MUTES, TEMPO"; empty for nothing
	MasterPanel master;
	std::array<bool, push_page::kColumns> keys{}; ///< The keys below the display that are bright: filled
	bool operator==(View const&) const = default;
};

/// The track of a view, from the engine's state. The rest is the caller's.
View viewOf(engine_status::Status const& status);

/// Whether the OLED has anything lit in its rows 0 to 3: then it shows whole, over the keys' names.
bool needsAllRows(OledImage oled);

/// Draws the picture and what is round it, on black.
void render(View const& view, OledImage oled, push_page::Pixels pixels);

} // namespace surface::oled_view
