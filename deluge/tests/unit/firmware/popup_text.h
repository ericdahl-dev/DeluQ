// The popup part of the engine-state snapshot (GLOSSARY): the firmware's current popup as text, so the Push 2's screen
// and the HDMI output can draw it natively instead of showing the OLED's picture (docs/push2-ux-spec.md, section 4.1).
// The firmware's thread writes it (popup_display.h); any number of threads read it, at any time. The writer never
// waits, and a reader only reads again if the writer put two states while it read one.
//
// Standard C++ only, no firmware: the drawing threads' code needn't know the firmware's headers.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace popup_text {

/// The longest text kept, with its terminating zero. The OLED shows at most 4 lines of 19 characters.
constexpr size_t kTextBytes = 128;

enum class Kind : uint8_t {
	none,         ///< No popup
	popup,        ///< A popup over the view: text, until it times out or the firmware takes it away
	notification, ///< The strip at the top while a value changes: "name: value"
	working,      ///< The loading or saving animation. The text is empty when the firmware started it without any, and
	              ///< while a notification shows over it
	freeze,       ///< The firmware stopped at an error and waits for a press of the select encoder. The text is the error's
	              ///< code and what to do
};

struct State {
	Kind kind = Kind::none;
	/// Shown to stay until the firmware takes it away. For display only: a reader shows a popup for as long as it's here,
	/// never by a timeout of its own (false with an empty text, where it isn't known; and a timed popup stays if the
	/// animation ran under it).
	bool persistent = false;
	bool truncated = false; ///< The text was longer than the field
	uint8_t spare = 0;      ///< No padding, so Slot can compare and copy a state as words
	int32_t type = 0;        ///< The firmware's own PopupType (hid/display/display.h), 0 with no popup
	uint32_t changes = 0;    ///< Moves on with each change, by Slot::put(): a reader redraws when it differs
	/// Zero-terminated UTF-8. Empty with a popup showing: the firmware drew it in a way the host can't read, so show
	/// the OLED's picture.
	std::array<char, kTextBytes> text{};

	/// Adds to the text what fits, cut between two characters; after a cut, nothing.
	void append(std::string_view more);
};
static_assert(std::has_unique_object_representations_v<State>);

class Slot {
public:
	/// The firmware's thread: the popup now. The same as the last (but for changes) is no change.
	void put(State const& state);
	/// Any thread: the last state put, whole.
	State read() const;

private:
	static constexpr size_t kWords = sizeof(State) / sizeof(uint32_t);
	using Copy = std::array<std::atomic<uint32_t>, kWords>;
	/// State number n is in copies_[n % 2], so writing one leaves the last whole for a reader.
	std::array<Copy, 2> copies_{};
	std::atomic<uint32_t> begun_{0}; ///< The number of the newest state the writer began to write
	std::atomic<uint32_t> whole_{0}; ///< The number of the newest state written whole
	State last_{};                   ///< The writer's own: the last state put
	static_assert(std::atomic<uint32_t>::is_always_lock_free);
};

/// The snapshot's popup: the firmware's thread puts, the drawing threads read.
Slot& slot();

} // namespace popup_text
