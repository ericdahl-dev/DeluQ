#include "port_wait.h"
#include <algorithm>
#include <cerrno>

namespace surface {

PortSays waitForBytes(std::span<pollfd> files, std::chrono::nanoseconds atMost) {
	if (files.empty()) {
		return PortSays::error;
	}
	auto const until = std::chrono::steady_clock::now() + atMost;
	for (;;) {
		// ppoll(), where there is one, as poll() counts whole milliseconds.
		auto const left = std::max(until - std::chrono::steady_clock::now(), std::chrono::steady_clock::duration::zero());
#ifdef __linux__
		auto const seconds = std::chrono::duration_cast<std::chrono::seconds>(left);
		timespec const time{.tv_sec = time_t(seconds.count()),
		                    .tv_nsec = long(std::chrono::duration_cast<std::chrono::nanoseconds>(left - seconds).count())};
		int const n = ::ppoll(files.data(), nfds_t(files.size()), &time, nullptr);
#else
		int const n =
		    ::poll(files.data(), nfds_t(files.size()), int(std::chrono::ceil<std::chrono::milliseconds>(left).count()));
#endif
		if (n == 0) {
			return PortSays::nothing;
		}
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return PortSays::error;
		}
		bool gone = false;
		for (pollfd const& file : files) {
			if ((file.revents & POLLIN) != 0) {
				return PortSays::bytes; // also from one that has hung up: what it sent first is still to be read
			}
			gone = gone || (file.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0;
		}
		return gone ? PortSays::gone : PortSays::error;
	}
}

} // namespace surface
