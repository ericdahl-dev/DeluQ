// The engine's memory kept in memory (Dex szx0v0u7): a page of the engine that the kernel dropped, or never read, is
// fetched from the eMMC by the thread that touches it, which may be the audio routine's. Behind a switch, off unless
// asked for: nothing measured on the board yet says that such a fault ever made the engine late, and locking has a
// price of its own.
//   DELUQ_LOCK_MEMORY=touched  every page the process has touched stays; nothing is read or cleared ahead of its
//                              first use, so no call takes longer than it does today.
//   DELUQ_LOCK_MEMORY=1        the same, and everything mapped is read in now and at every later mapping: no first
//                              touch is left for the audio routine, but a big allocation is cleared at once, on the
//                              thread that asks.
//   unset, empty or 0          nothing, as before.
// Called once, before the firmware's thread is real-time. The card's image is read, never mapped (host_card.cpp), so it
// is not pinned. Needs a memlock limit (the service has LimitMEMLOCK=infinity); refused, the process is as it was.
#pragma once
#include <string>

namespace memory_lock {
enum class Mode { off, touched, all };
/// What the switch's text asks for. Anything unknown is off, and `unknown` says so.
struct Asked {
	Mode mode = Mode::off;
	bool unknown = false;
};
Asked parse(char const* text);
/// The flags for mlockall(), 0 for off.
int flags(Mode mode);
/// What was done: for the engine's start-up lines.
struct Result {
	Mode mode = Mode::off;
	bool locked = false;
	std::string said; ///< One line; empty when nothing was asked
};
/// Locks as the text asks. Where the kernel refuses, nothing stays locked.
Result apply(char const* text);
} // namespace memory_lock
