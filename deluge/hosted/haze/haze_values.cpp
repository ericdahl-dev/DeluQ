/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "haze/haze_values.h"
#include "haze/haze_texture.h"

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

Range playableTimes(double sixteenth, Control control) {
	Range range{0, kTimes.size() - 1};
	// TIME is rounded to a whole sample. LOOP keeps its fraction from one round to the next.
	double const shortest = control == Control::size ? Texture::kShortestLoop : Texture::kLate - 0.5;
	while (range.least <= range.most && kTimes[size_t(range.least)].sixteenths * sixteenth < shortest) {
		range.least++;
	}
	while (range.most >= range.least && kTimes[size_t(range.most)].sixteenths * sixteenth > kLongestTime) {
		range.most--;
	}
	return range;
}

int32_t timeThatPlays(int32_t chosen, double sixteenth, Control control) {
	Range const range = playableTimes(sixteenth, control);
	if (range.least > range.most) {
		return range.most < 0 ? kAll : (control == Control::size ? kMinLoop : kMinTime);
	}
	int32_t plays = std::clamp<int32_t>(chosen, range.least, kTimes.size() - 1);
	while (plays > range.most) {
		double const half = kTimes[size_t(plays)].sixteenths / 2 * 1.0001;
		int32_t next = plays - 1;
		while (next > 0 && kTimes[size_t(next)].sixteenths > half) {
			next--;
		}
		plays = std::max<int32_t>(next, range.least);
	}
	return plays;
}

double timeInSamples(int32_t plays, double sixteenth) {
	if (plays == kMinTime) {
		return Texture::kLate;
	}
	if (plays == kMinLoop) {
		return Texture::kShortestLoop;
	}
	return plays == kAll ? kLongestTime : kTimes[size_t(plays)].sixteenths * sixteenth;
}

int32_t mostStepsBack(int32_t loop, double sixteenth) {
	int32_t const plays = timeThatPlays(loop, sixteenth, Control::size);
	return static_cast<int32_t>((kMemory - timeInSamples(plays, sixteenth)) / sixteenth);
}

} // namespace hosted::haze
