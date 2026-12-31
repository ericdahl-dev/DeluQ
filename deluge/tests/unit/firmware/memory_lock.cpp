#include "memory_lock.h"
#include <cerrno>
#include <cstring>
#include <sys/mman.h>

namespace memory_lock {
Asked parse(char const* text) {
	if (text == nullptr || *text == 0 || std::strcmp(text, "0") == 0) {
		return {};
	}
	if (std::strcmp(text, "1") == 0) {
		return {.mode = Mode::all};
	}
	if (std::strcmp(text, "touched") == 0) {
		return {.mode = Mode::touched};
	}
	return {.mode = Mode::off, .unknown = true};
}

int flags(Mode mode) {
	switch (mode) {
	case Mode::all:
		return MCL_CURRENT | MCL_FUTURE;
	case Mode::touched:
		return MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT;
	case Mode::off:
		break;
	}
	return 0;
}

Result apply(char const* text) {
	Asked const asked = parse(text);
	if (asked.unknown) {
		return {.said = std::string("memory not locked: DELUQ_LOCK_MEMORY is 1, touched or 0, not '") + text + "'"};
	}
	if (asked.mode == Mode::off) {
		return {};
	}
	if (mlockall(flags(asked.mode)) != 0) {
		int const why = errno;
		munlockall(); // a refusal may leave a part locked
		return {.mode = asked.mode, .said = std::string("memory not locked (") + std::strerror(why) + "): as before"};
	}
	return {.mode = asked.mode,
	        .locked = true,
	        .said = asked.mode == Mode::all ? "memory locked: everything mapped, now and later"
	                                        : "memory locked: every page once it is touched"};
}
} // namespace memory_lock
