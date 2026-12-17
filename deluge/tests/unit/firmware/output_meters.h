// Each output's level in the song's mix, as another thread reads it (the HDMI mirror's publisher, the Push 2's Mix
// view) while the audio routine renders: from what each output added to the mix (engine patch 0007,
// deluq::outputRenderedTap, model/song/song.h). The audio routine is the only writer, once per output per render,
// with relaxed atomics that never wait; a reader takes them, as host_audio::LevelMeter's do.
//
// Levels are of the output's contribution to the song's mix, before the song's effects and master volume, as
// magnitudes of q31 samples (full scale 2^31 - 1), the larger of the two channels.
#pragma once
#include "dsp/stereo_sample.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <span>

class Output;

namespace output_meters {

/// Outputs metered, in the song's order; one past them is ignored.
constexpr int32_t kMaxOutputs = 64;

struct Level {
	int32_t peak;  ///< The largest magnitude the output added since the last take()
	int32_t level; ///< Its mean magnitude, smoothed over about 300 ms
};

class Meters {
public:
	/// From the audio routine, once per output per render, in the song's order (index 0 starts a render): the mix
	/// before and after the output rendered into it. An empty before: the output rendered nothing (after gives the
	/// render's length).
	void rendered(int32_t index, std::span<StereoSample const> before, std::span<StereoSample const> after);
	/// From any thread: the output's levels, its peak then starting again from silence. One reader at a time, or each
	/// misses peaks the other took: today the HDMI dashboard's (headless_tests.cpp, HeadlessPlayback).
	Level take(int32_t index);
	/// From any thread: how many outputs the last whole render had.
	int32_t outputs() const { return outputs_.load(std::memory_order_relaxed); }

private:
	struct Slot {
		std::atomic<int32_t> peak{0};
		std::atomic<int32_t> level{0};
	};
	std::array<Slot, kMaxOutputs> slots_{};
	std::array<float, kMaxOutputs> smoothed_{}; ///< The writer's own: each output's level, unrounded
	std::atomic<int32_t> outputs_{0};
	int32_t seen_ = 0; ///< The writer's own: outputs so far in this render
};

/// The meters the engine's tap feeds once install()ed.
Meters& meters();
/// Points the engine's tap (deluq::outputRenderedTap) at meters(), or nothing: each render then costs a copy of the mix
/// per output and a pass over it.
void install();
void uninstall();

} // namespace output_meters
