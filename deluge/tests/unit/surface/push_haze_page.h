// The Push 2's page for HAZE, the song's texture effect (the design: docs/ux/push-haze.md): the eight controls of the mode
// that plays, one under each encoder as on the Device page, or the shares of the current kit's drums; over them the modes'
// keys and what of HAZE there is to say; under them the tracks or the drums. And how FROZEN stands on the other pages.
//
// Display only, and pure. What a control sounds as is the engine's to say (engine_status::Haze); how it is written is here.
#pragma once
#include "engine_status.h"
#include "push2_frame.h"
#include "push_device_input.h"
#include "push_device_page.h"
#include "push_mix_page.h"
#include "push_page.h"
#include <array>
#include <optional>
#include <string>

namespace surface::haze_page {

/// Words in a color.
struct Words {
	std::string text;
	uint16_t color = 0;
	bool operator==(Words const&) const = default;
};

/// The page as shown: everything render() draws.
struct Page : push_page::Strip {
	int mode = 0;                    ///< The one that plays: its key is filled
	std::array<bool, engine_status::Haze::kModes> changed{}; ///< Another than the song was loaded with: a square in its key
	bool drums = false;              ///< The columns are the kit's drums' shares, and the modes' keys aren't there
	std::string drumsKey;            ///< Over the last button: "DRUMS", "DRUMS 1/2"; empty with no kit
	bool back = false;               ///< Upper key 7 says BACK, not SONG
	std::optional<Words> box;        ///< In the name's place: black on a box of the color
	bool frozen = false;             ///< FROZEN beside the name, or beside the box
	Words said;                      ///< Plain words after those
	std::string line;                ///< Under the bars, in the middle; with one nothing else stands there
	uint16_t color = 0;              ///< The color bar's and the bars': the song's, or the kit's
	std::array<device::Control, push_page::kColumns> columns{};
	std::array<Words, push_page::kColumns> under{}; ///< Under a column's bar
	std::array<bool, push_page::kColumns> noSend{}; ///< On the drums: one with no sound of its own, so no share
	std::optional<int> touched;
	std::array<push_page::NameKey, push_page::kColumns> keys{};
	std::string popup;
	bool dock = false;
};

/// The page for what the Mix page's model shows now, the state it shows it from, and what the hands are on: with a song there.
Page pageOf(mix::Page const& mix, engine_status::Status const& status, device::Hand const& hand);

/// Draws the page on black into pixels, the dock with oled in it.
void render(Page const& page, OledImage oled, push_page::Pixels pixels);

/// On the Mix page and every other state of the Device page: FROZEN over the seventh button, which opens HAZE's page. ends:
/// Convert is held and letting go of it ends the freeze, which it says over the last two instead.
void drawFrozenKey(push_page::Canvas const& s, bool ends);

inline constexpr char const* kEnds = "LET GO: ENDS";

} // namespace surface::haze_page
