// The question before a song is loaded over work that isn't saved, as the surface shows it (load_question.h asks it;
// docs/ux/push-everyday.md, section 5). The firmware's thread writes it; any thread reads it, at any time, whole. The
// writer never waits.
//
// Standard C++ only, no firmware: the drawing threads' code needn't know the firmware's headers.
#pragma once
#include <array>
#include <atomic>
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
static_assert(std::has_unique_object_representations_v<State> && sizeof(State) % sizeof(uint32_t) == 0);

namespace detail {
constexpr size_t kWords = sizeof(State) / sizeof(uint32_t);
/// Odd while the writer is in it.
inline std::atomic<uint32_t> writes{0};
inline std::array<std::atomic<uint32_t>, kWords> words{};
} // namespace detail

/// The firmware's thread.
inline void say(State const& state) {
	std::array<uint32_t, detail::kWords> now{};
	std::memcpy(now.data(), &state, sizeof(State));
	bool same = true;
	for (size_t i = 0; i < detail::kWords; i++) {
		same = same && detail::words[i].load(std::memory_order_relaxed) == now[i];
	}
	if (same) {
		return;
	}
	uint32_t const at = detail::writes.load(std::memory_order_relaxed); // the only writer
	detail::writes.store(at + 1, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release); // no word is seen before that it is odd
	for (size_t i = 0; i < detail::kWords; i++) {
		detail::words[i].store(now[i], std::memory_order_relaxed);
	}
	detail::writes.store(at + 2, std::memory_order_release);
}

/// Any thread: the last state said, whole.
inline State said() {
	std::array<uint32_t, detail::kWords> now{};
	for (;;) {
		uint32_t const before = detail::writes.load(std::memory_order_acquire);
		for (size_t i = 0; i < detail::kWords; i++) {
			now[i] = detail::words[i].load(std::memory_order_relaxed);
		}
		std::atomic_thread_fence(std::memory_order_acquire); // the words were read before the second look
		if ((before & 1u) == 0 && detail::writes.load(std::memory_order_relaxed) == before) {
			break;
		}
	}
	State state;
	std::memcpy(&state, now.data(), sizeof(State));
	return state;
}

} // namespace load_question
