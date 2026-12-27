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
#include <optional>
#include <string>

namespace surface::oled_view {

/// Why the selected track is silent, in the design's words.
enum class Silent : uint8_t { no, muted, clipOff, otherSolo };

/// Mute or Solo held: the keys below are the tracks', and the left says what a press and letting go do (section 3).
struct Held {
	bool solo = false;    ///< Else Mute
	std::string letGo;    ///< What letting go does: "TAP: START NOW", "LET GO: NOTHING"; empty while Mute is latched
	std::array<push_page::NameKey, push_page::kColumns> tracks{}; ///< In place of the keys' names
	bool operator==(Held const&) const = default;
};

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
	std::optional<Held> held;
	std::string frozen; ///< HAZE is: "HAZE FROZEN", or what letting go of Convert does; empty while it isn't
	bool operator==(View const&) const = default;
};

/// The track of a view, from the engine's state. The rest is the caller's.
View viewOf(engine_status::Status const& status);

/// Whether a tap of Mute switches the selected track's clip on, at once: it is off, and not soloed.
bool startsNow(engine_status::Status const& status);

/// Whether the OLED has anything lit in its rows 0 to 3: then it shows whole, over the keys' names.
bool needsAllRows(OledImage oled);

/// What Held::letGo says for a tap, of Mute or of Solo, or for no tap any more.
std::string letGoLine(engine_status::Status const& status, bool solo, bool tap);

/// Draws the picture and what is round it, on black.
void render(View const& view, OledImage oled, push_page::Pixels pixels);

} // namespace surface::oled_view
