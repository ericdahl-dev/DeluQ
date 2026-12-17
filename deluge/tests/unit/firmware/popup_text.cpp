#include "popup_text.h"
#include <algorithm>
#include <bit>

namespace popup_text {

void State::append(std::string_view more) {
	if (truncated) {
		return;
	}
	size_t const had = std::string_view(text.data()).size();
	size_t fits = std::min(more.size(), text.size() - 1 - had);
	if (fits < more.size()) {
		truncated = true;
		// Back to the start of the character the cut would split (UTF-8: the bytes after a character's first are
		// 10xxxxxx, three at most).
		for (int back = 0; back < 3 && fits > 0 && (static_cast<uint8_t>(more[fits]) & 0xC0) == 0x80; back++) {
			fits--;
		}
	}
	std::copy_n(more.begin(), fits, text.begin() + had);
	text[had + fits] = 0;
}

// No fences and no plain data, so ThreadSanitizer follows it too: a reader that took in a word of state n, stored after
// begun_ said n, sees begun_ say at least n.
void Slot::put(State const& state) {
	State next = state;
	next.changes = last_.changes;
	using Words = std::array<uint32_t, kWords>;
	static_assert(sizeof(State) == sizeof(Words));
	if (std::bit_cast<Words>(next) == std::bit_cast<Words>(last_)) {
		return;
	}
	next.changes++;
	last_ = next;
	begun_.store(next.changes, std::memory_order_relaxed);
	Words const words = std::bit_cast<Words>(next);
	Copy& copy = copies_[next.changes % 2];
	for (size_t i = 0; i < kWords; i++) {
		copy[i].store(words[i], std::memory_order_release);
	}
	whole_.store(next.changes, std::memory_order_release);
}

State Slot::read() const {
	std::array<uint32_t, kWords> words{};
	while (true) {
		uint32_t const number = whole_.load(std::memory_order_acquire);
		Copy const& copy = copies_[number % 2];
		for (size_t i = 0; i < kWords; i++) {
			words[i] = copy[i].load(std::memory_order_acquire);
		}
		// The writer's next state goes to the other copy; only the one after that is written over this one.
		if (begun_.load(std::memory_order_relaxed) - number < 2) {
			return std::bit_cast<State>(words);
		}
	}
}

Slot& slot() {
	static constinit Slot the;
	return the;
}

} // namespace popup_text
