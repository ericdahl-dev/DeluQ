/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "haze/haze_values.h"
#include "haze/grains/granular_sample_player.h"

namespace hosted::haze {
static_assert(kMemory == hazelib::AudioBuffer::kSize);

float ratioOf(float semitones) {
	return m24lib::SemitonesToRatio(semitones);
}

float grainSize(Settings const& settings) {
	float const turned = static_cast<float>(settings.get(Mode::granular, Control::size)) * 0.01f;
	// 32 ms, times 2 to the power of 3.4 at the other end
	float const size = 1411.2f * ratioOf(12 * 3.4f * turned);
	return std::min(size, hazelib::GranularSamplePlayer::LargestGrain(settings.get(Mode::granular, Control::pitch)));
}

float grainPosition(Settings const& settings) {
	float const size = grainSize(settings);
	float const room = kMemory - size * (1 + ratioOf(settings.get(Mode::granular, Control::pitch)));
	return static_cast<float>(settings.get(Mode::granular, Control::position)) * 0.01f * room;
}

float toneLowpass(int32_t tone) {
	return 16000 * ratioOf(12 * 18 * 0.01f * static_cast<float>(std::min(tone - 50, 0)));
}
float toneHighpass(int32_t tone) {
	return 8000 * ratioOf(12 * 18 * 0.01f * static_cast<float>(std::max(tone, 50) - 100));
}

int32_t timesThatFit(double sixteenth) {
	int32_t n = 0;
	while (n < int32_t(kTimes.size()) && kTimes[size_t(n)].sixteenths * sixteenth <= kLongestTime) {
		n++;
	}
	return n;
}

int32_t timeThatPlays(int32_t chosen, double sixteenth) {
	int32_t const fit = timesThatFit(sixteenth);
	int32_t plays = std::clamp<int32_t>(chosen, 0, kTimes.size() - 1);
	while (plays >= fit) {
		if (fit == 0) {
			return kAll;
		}
		double const half = kTimes[size_t(plays)].sixteenths / 2 * 1.0001;
		int32_t next = plays - 1;
		while (next > 0 && kTimes[size_t(next)].sixteenths > half) {
			next--;
		}
		plays = next;
	}
	return plays;
}

double timeInSamples(int32_t plays, double sixteenth) {
	return plays == kAll ? kLongestTime : kTimes[size_t(plays)].sixteenths * sixteenth;
}

int32_t mostStepsBack(int32_t loop, double sixteenth) {
	return static_cast<int32_t>((kMemory - timeInSamples(timeThatPlays(loop, sixteenth), sixteenth)) / sixteenth);
}

} // namespace hosted::haze
