// How long the Command path's commands hold the firmware's thread, which renders the audio too: a command can't be
// interrupted, so the longest one is time the audio routine waits. Counted on the firmware's thread, and read there, for
// the engine's status line (deluq_instance.cpp). No firmware headers.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace command_times {

/// What is timed: a command of each kind; and a
/// whole run of the path's task that ran any, with the publishing of what they changed.
enum class What : uint8_t {
	volume, pan, select, mute, bend, shift, hosted, reset, touch, quantize, browse, answer, clip, drum, song, haze, scroll, master, run
};
inline constexpr size_t kWhats = 19;
constexpr char const* nameOf(What what) {
	constexpr char const* names[kWhats] = {"volume", "pan", "select", "mute or solo", "bend", "Shift used", "hosted control",
	                                          "hosted reset", "touch", "quantize", "browse", "load answer",
	                                          "delete or duplicate", "drum key", "song control", "HAZE", "scroll",
	                                          "Master", "a run"};
	return names[size_t(what)];
}

struct Time {
	uint32_t count = 0;
	double seconds = 0; ///< In all
	double longest = 0;
	bool operator==(Time const&) const = default;
};
using Times = std::array<Time, kWhats>;

/// Since the program started.
inline Times times{};

inline void add(What what, double seconds) {
	Time& time = times[size_t(what)];
	time.count++;
	time.seconds += seconds;
	time.longest = std::max(time.longest, seconds);
}

} // namespace command_times
