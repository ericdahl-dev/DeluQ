#include "surface_link.h"
#include "command_path.h"
#include "scroll_command.h"

namespace surface {

FirmwareSeen Link::pump(double now) {
	FirmwareSeen seen;
	seen.changes = panel_.pump();
	// Read before the screens refused: the firmware counts a refusal before it marks the scroll taken
	bool const scrollWaiting = panel_.scrollWaiting();
	scrollsTaken(now, seen);
	// Else what the firmware says is from before a scroll asked for, or one still queued behind a full PIC buffer
	if (!scrollWaiting) {
		seen.scrolls = scroll_command::possible();
	}
	seen.says = command_path::says();
	return seen;
}

void Link::scrollsTaken(double now, FirmwareSeen& seen) {
	// Each scroll timed from its own ask: one taken and the next asked within one pump is a new ask, not the old one
	uint32_t const asks = scroll_command::asks.load(std::memory_order_acquire);
	if (!scroll_command::pending()) {
		scrollAskedAt_ = -1;
	}
	else if (scrollAskedAt_ < 0 || asks != asksSeen_) {
		scrollAskedAt_ = now;
		asksSeen_ = asks;
	}
	else if (now - scrollAskedAt_ > kScrollGiveUpAfter && scroll_command::cancel()) {
		scrollAskedAt_ = -1;
	}
	for (int i = 0; i < 2; i++) {
		uint32_t const refused = scroll_command::screensRefused[i].load(std::memory_order_acquire);
		seen.screensRefused[i] = refused - refusedSeen_[i];
		refusedSeen_[i] = refused;
	}
}

} // namespace surface
