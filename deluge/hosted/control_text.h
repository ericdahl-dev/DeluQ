/* SPDX-License-Identifier: GPL-3.0-or-later */
// What a hosted engine's control shows on a screen (Engine::controlText): short texts, cut to the room given and
// always closed. No allocation.
#pragma once

#include <cstdint>
#include <cstdio>
#include <span>

namespace hosted::text {

inline void print(std::span<char> text, const char* format, long a = 0, long b = 0) {
	if (!text.empty()) {
		std::snprintf(text.data(), text.size(), format, a, b);
	}
}

/// "704 ms", "5.02 s", "40.0 s"
inline void ms(std::span<char> text, int32_t ms) {
	if (ms < 1000) {
		print(text, "%ld ms", ms);
	}
	else if (ms < 10000) {
		print(text, "%ld.%02ld s", ms / 1000, (ms % 1000) / 10);
	}
	else {
		print(text, "%ld.%ld s", ms / 1000, (ms % 1000) / 100);
	}
}

/// "523 Hz", "4.18 kHz", "13.2 kHz"
inline void hz(std::span<char> text, long hz) {
	if (hz < 1000) {
		print(text, "%ld Hz", hz);
	}
	else if (hz < 10000) {
		print(text, "%ld.%02ld kHz", hz / 1000, (hz % 1000) / 10);
	}
	else {
		print(text, "%ld.%ld kHz", hz / 1000, (hz % 1000) / 100);
	}
}

} // namespace hosted::text
