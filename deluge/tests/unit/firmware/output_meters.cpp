#include "output_meters.h"
#include "model/song/song.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace output_meters {
namespace {
constexpr float kLevelSeconds = 0.3F; ///< The level's time constant
constexpr float kSampleRateF = 44100.0F;

int32_t magnitude(int64_t difference) {
	return static_cast<int32_t>(std::min<int64_t>(std::llabs(difference), INT32_MAX));
}
} // namespace

void Meters::rendered(int32_t index, std::span<StereoSample const> before, std::span<StereoSample const> after) {
	if (index == 0) {
		// A new render: outputs past those the last one had are gone, so read silence.
		for (int32_t gone = seen_; gone < kMaxOutputs && gone < outputs_.load(std::memory_order_relaxed); gone++) {
			smoothed_[gone] = 0;
			slots_[gone].level.store(0, std::memory_order_relaxed);
			slots_[gone].peak.store(0, std::memory_order_relaxed);
		}
		if (seen_ > 0) {
			outputs_.store(seen_, std::memory_order_relaxed);
		}
		seen_ = 0;
	}
	seen_ = std::max(seen_, index + 1);
	if (index < 0 || index >= kMaxOutputs || after.empty()) {
		return;
	}
	int32_t peak = 0;
	int64_t sumL = 0;
	int64_t sumR = 0;
	if (!before.empty()) {
		for (size_t i = 0; i < after.size(); i++) {
			// Subtracting in 64 bits: what the output added, whatever the mix already held.
			int32_t const l = magnitude(static_cast<int64_t>(after[i].l) - before[i].l);
			int32_t const r = magnitude(static_cast<int64_t>(after[i].r) - before[i].r);
			peak = std::max({peak, l, r});
			sumL += l;
			sumR += r;
		}
	}
	float const mean = static_cast<float>(std::max(sumL, sumR)) / static_cast<float>(after.size());
	float const toward = 1.0F - std::exp(-static_cast<float>(after.size()) / (kLevelSeconds * kSampleRateF));
	smoothed_[index] += (mean - smoothed_[index]) * toward;
	Slot& slot = slots_[index];
	slot.level.store(static_cast<int32_t>(smoothed_[index]), std::memory_order_relaxed);
	// Only the audio routine raises it. A take() between the load and the store can drop this render's peak from the
	// next window, which a meter can bear (as host_audio::LevelMeter::period()).
	if (peak > slot.peak.load(std::memory_order_relaxed)) {
		slot.peak.store(peak, std::memory_order_relaxed);
	}
}

Level Meters::take(int32_t index) {
	if (index < 0 || index >= kMaxOutputs) {
		return {0, 0};
	}
	Slot& slot = slots_[index];
	return {.peak = slot.peak.exchange(0, std::memory_order_relaxed),
	        .level = slot.level.load(std::memory_order_relaxed)};
}

Meters& meters() {
	static Meters theMeters;
	return theMeters;
}

namespace {
void feedMeters(int32_t index, Output const& /*output*/, std::span<StereoSample const> before,
                std::span<StereoSample const> after) {
	meters().rendered(index, before, after);
}
} // namespace

void install() {
	deluq::outputRenderedTap = feedMeters;
}
void uninstall() {
	deluq::outputRenderedTap = nullptr;
}

} // namespace output_meters
