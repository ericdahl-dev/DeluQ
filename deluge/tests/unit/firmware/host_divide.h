// Integer division by zero, as on the Deluge. The firmware does some, e.g. finding the transients of digital silence as it
// is time-stretched (sample.cpp, fillPercCache()): on the Deluge a harmless value comes back and it plays on, but a Linux
// program is ended (SIGFPE). host_divide.cpp gives the Deluge's values, and counts, since each is a slip in the code.
#pragma once
#include <cstdint>

namespace host_divide {
struct ByZero {
	uint32_t count = 0;    ///< Since the program started
	uint32_t firstAt = 0;  ///< Where in the program the first was: addr2line -e deluq <it> says which line
};
/// From any thread.
ByZero byZero();
} // namespace host_divide
