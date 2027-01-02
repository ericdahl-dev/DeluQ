// The question before a song is loaded over work that isn't saved, as the surface shows it (load_question.h asks it;
// docs/ux/push-everyday.md, section 5). The firmware's thread writes it; any thread reads it, at any time, whole. Neither
// waits (latest_slot.h).
//
// Standard C++ only, no firmware: the drawing threads' code needn't know the firmware's headers.
#pragma once
#include "latest_slot.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace load_question {

enum class Choice : uint8_t { saveThenLoad, loadAnyway, cancel };

/// Why a save asked for from the question didn't happen.
enum class Failed : uint8_t {
	no,
	overdubsPending,
	card,
	recording, ///< The song is written, but lacks a recording that the card failed, or its rest
};

enum class Phase : uint8_t {
	none,
	asking,  ///< Nothing is loaded until it is answered
	saving,  ///< SAVE, THEN LOAD was chosen: the song is being written
	loading, ///< A song chosen in the browser is being read, asked about or not
	armed,   ///< Read, with a song playing: it starts at that one's loop's end, after loops of them
};

struct State {
	Phase phase = Phase::none;
	Failed failed = Failed::no;          ///< The save was tried and failed: the title says why
	Choice first = Choice::saveThenLoad; ///< What a press of Master does as the question opens, or once a save failed
	bool neverSaved = false;             ///< The song has no file yet
	/// The song browser is up, and of the performance these differ from the song's file: for its NOT SAVED line
	bool mutes = false;
	bool volume = false;
	bool tempo = false;
	bool playing = false; ///< The song plays on meanwhile
	uint16_t loops = 0; ///< Armed: how many until it starts, this one counted, as the Deluge does
	bool newSong = false; ///< It is for a new song (Shift + Browse), not one chosen in the browser: toLoad is empty
	uint8_t spare = 0;
	std::array<char, 40> song{};   ///< The song loaded, zero-terminated; empty for one never saved
	std::array<char, 40> toLoad{}; ///< The song chosen
	std::array<char, 40> saveAs{}; ///< The name SAVE, THEN LOAD saves under, a free one; empty while not known
	bool operator==(State const&) const = default;

	bool open() const { return phase == Phase::asking; }
	template <size_t kBytes>
	static void put(std::array<char, kBytes>& out, char const* text) {
		out.fill(0);
		std::strncpy(out.data(), text != nullptr ? text : "", kBytes - 1);
	}
};
static_assert(std::has_unique_object_representations_v<State>);

namespace detail {
inline latest::Slot<State> last;
} // namespace detail

/// Any thread: the last state said, whole.
inline State said() {
	return detail::last.read().value_or(State{});
}

/// The firmware's thread.
inline void say(State const& state) {
	if (state != said()) {
		detail::last.put(state);
	}
}

} // namespace load_question
