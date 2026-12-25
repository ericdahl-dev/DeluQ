// The Push 2's Device page (the design: docs/ux/push-device-page.md): the eight live controls of the synth on the
// selected track, one under each encoder: its name, its value, a bar with the preset's own place on it, and AUTO. The
// top strip says what is being turned: the track's number, the synth and the preset. A track without a hosted synth
// shows what the Deluge's two gold knobs turn. The readouts, the name keys, the popup and the dock are the Mix page's
// (push_page.h).
//
// Display only, and pure. There is no model of its own: what the two pages share over time (the readouts, NO SONG, the
// popup) is the Mix page's Model's, which follows the engine whichever page shows. pageOf() puts the engine's controls
// (push_device_input.h) in its place; render() draws the result.
#pragma once
#include "engine_status.h"
#include "push2_frame.h"
#include "push_device_input.h"
#include "push_mix_page.h"
#include "push_page.h"
#include <array>
#include <optional>
#include <string>

namespace surface::device {

using push_page::Pixels;

/// The page as shown: everything render() draws.
struct Page : push_page::Strip {
	std::string message; ///< "SELECT A TRACK BELOW", "NO SONG" or "STARTING" in the middle, or empty
	bool shown = false;  ///< A track: without one there is only the message
	std::string number;  ///< Its place in the Session grid, from 1; empty for one that isn't in it
	std::string engine;  ///< "FM1-8P", "SYNTH"
	std::string preset;  ///< Cut to fit when drawn
	uint16_t color = 0;  ///< The track's, trackColor(), full
	bool dimmed = false; ///< The engine wouldn't play the track: its color bar dims, its controls don't
	Input input{};       ///< The controls or the gold knobs
	std::optional<int> touched; ///< The encoder a hand is on, 0 to 7
	std::array<push_page::NameKey, push_page::kColumns> keys{};
	std::string popup; ///< The popup banner's text, or empty
	bool dock = false; ///< The OLED's picture in the middle (and no banner)
};

/// The page for what the Mix page's model shows now, the state it shows it from (mix::Model::status()), the engine's
/// controls, and the encoder touched, if any.
Page pageOf(mix::Page const& mix, engine_status::Status const& status, Input const& input, std::optional<int> touched);

/// Draws the page on black into pixels, the dock with oled in it.
void render(Page const& page, OledImage oled, Pixels pixels);

/// Where a control's position is on its bar's 100 pixels: 0 to 99, a bipolar one's center 50. The nearer end for what
/// is out of range, the bottom for what isn't a number.
int barPlace(float position, bool bipolar);

} // namespace surface::device
