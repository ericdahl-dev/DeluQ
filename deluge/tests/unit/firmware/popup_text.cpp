#include "popup_text.h"
#include <algorithm>
#include <cstring>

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

void Slot::put(State const& state) {
	State const last = read(); // the writer's own, so nothing overtakes it
	State next = state;
	next.changes = last.changes;
	if (std::memcmp(&next, &last, sizeof(State)) == 0) {
		return;
	}
	next.changes++;
	last_.put(next);
}

State Slot::read() const {
	return last_.read().value_or(State{});
}

Slot& slot() {
	static constinit Slot the;
	return the;
}

} // namespace popup_text
