// Waiting for a file (a rawmidi port's) to have bytes to read: poll(), with what it says of a port that has gone, which it
// reports at once and for ever, told apart, so nothing spins on it. No ALSA: tested on pipes.
#pragma once
#include <chrono>
#include <poll.h>
#include <span>

namespace surface {

enum class PortSays {
	bytes,   ///< There is something to read
	nothing, ///< The time was up
	gone,    ///< It has hung up or failed, and nothing is left to read (ALSA: unplugged)
	error,   ///< poll() itself failed, or there is nothing to poll: no telling, and no time has passed
};

/// Waits at most this long for one of these files, their events set to POLLIN, to have something.
PortSays waitForBytes(std::span<pollfd> files, std::chrono::nanoseconds atMost);

} // namespace surface
