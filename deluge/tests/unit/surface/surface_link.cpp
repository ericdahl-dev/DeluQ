#include "surface_link.h"
#include "command_path.h"
#include "scroll_command.h"

namespace surface {

FirmwareSeen Link::pump() {
	FirmwareSeen seen;
	seen.changes = panel_.pump();
	// Read before the screens refused: the firmware counts a refusal before the scroll is done
	bool const scrollWaiting = panel_.scrollWaiting();
	for (int i = 0; i < 2; i++) {
		uint32_t const refused = scroll_command::screensRefused[i].load(std::memory_order_acquire);
		seen.screensRefused[i] = refused - refusedSeen_[i];
		refusedSeen_[i] = refused;
	}
	// Else what the firmware says is from before a scroll asked for, or one that still waits its turn
	if (!scrollWaiting) {
		seen.scrolls = scroll_command::possible();
	}
	seen.says = command_path::says();
	seen.question = load_question::said();
	return seen;
}

} // namespace surface
