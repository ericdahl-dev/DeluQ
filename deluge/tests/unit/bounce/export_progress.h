// How far an export is, a line at a time (firmware/export_lines.h), for the program that started it: deluq-bounce --progress has the
// lines on its standard output.
#pragma once
#include "export_lines.h"
#include "host_audio_offline.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>

namespace bounce {
struct Result;

namespace progress {
/// Where the lines go; none: nobody wants them.
inline std::function<void(std::string const& line)> tell;

struct Now {
	export_lines::Progress at;
	uint64_t from = 0;      ///< host_audio_offline::taken() as the step began
	uint64_t ofFrames = 0;  ///< The bars' frames, by which the bar is told; 0: rendered() leaves the place alone
	std::chrono::steady_clock::time_point said;
};
inline Now now;

inline void say(std::string const& line) {
	if (tell) {
		tell(line);
	}
}
/// A step begins, of so many frames, which can be reckoned only roughly. With ofFrames the bars take so many of them.
inline void begin(export_lines::Step step, uint32_t of = 0, uint64_t frames = 0, uint64_t ofFrames = 0) {
	now = {.at = {.step = step, .at = ofFrames > 0, .of = of, .total = frames}, .from = host_audio_offline::taken(), .ofFrames = ofFrames};
	say(line(now.at));
}
/// Frames have been rendered. Told four times a second at most.
inline void rendered() {
	auto const time = std::chrono::steady_clock::now();
	if (!tell || time - now.said < std::chrono::milliseconds(250)) {
		return;
	}
	now.said = time;
	now.at.done = host_audio_offline::taken() - now.from;
	if (now.ofFrames > 0) {
		now.at.at = now.at.done >= now.ofFrames ? now.at.of + 1 : uint32_t(now.at.done * now.at.of / now.ofFrames) + 1;
	}
	say(line(now.at));
}
/// So many bytes of the card's image were read. A sign of life, which can be minutes on a slow disk: how far it is, isn't told.
inline void copied(uint64_t bytes) {
	now.at.done += bytes;
	auto const time = std::chrono::steady_clock::now();
	if (tell && time - now.said >= std::chrono::milliseconds(250)) {
		now.said = time;
		say(line(now.at));
	}
}
/// The section it is in, from 1.
inline void section(uint32_t which) {
	now.at.at = which;
	now.said = {};
	rendered();
}
/// What isn't right in a finished export, or why there is none.
void end(Result const& result);
} // namespace progress
} // namespace bounce
