// The Push 2's display while the engine asks before a song is loaded over work that isn't saved, and while it saves and
// loads after the answer (the design: docs/ux/push-everyday.md, section 5): a display of its own, in place of the OLED
// and the pages. Pure: pageOf() puts the engine's question (load_question_state.h) into words, render() draws them.
#pragma once
#include "load_question_state.h"
#include "push_page.h"
#include <array>
#include <optional>
#include <string>

namespace surface::load_view {

struct Page {
	std::string title; ///< 3x, white
	std::string line;  ///< 2x under it
	std::string hint;    ///< While the song waits for the loop's end: what Master does
	std::string warning; ///< And that the question isn't asked again
	/// The question's own, not drawn while it saves or loads
	bool keys = false;
	bool newSong = false; ///< The keys' words are a new song's
	std::string toLoad;  ///< "TO LOAD: FOUR ENGINES"
	std::string saveAs;  ///< Over the first key: "AS NIGHT BUS 2", or empty while the name isn't known
	int chosen = 0;      ///< The key a press of Master would press: 0 SAVE, THEN LOAD, 1 LOAD ANYWAY, 2 CANCEL
	bool operator==(Page const&) const = default;
};

/// The three keys' words, from the left; each is over two of the buttons below the display.
constexpr std::array<char const*, 3> kChoices{"SAVE, THEN LOAD", "LOAD ANYWAY", "CANCEL"};
constexpr std::array<char const*, 3> kNewSongChoices{"SAVE, THEN NEW", "NEW ANYWAY", "CANCEL"};
/// The first of the two columns each is over.
constexpr std::array<int, 3> kChoiceColumns{0, 3, 6};

/// The display for this state, or none when the engine neither asks nor works on an answer. chosen: as Page's.
std::optional<Page> pageOf(load_question::State const& state, int chosen);

void render(Page const& page, push_page::Pixels pixels);

} // namespace surface::load_view
