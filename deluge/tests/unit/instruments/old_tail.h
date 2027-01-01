// What an effect still holds of a sound long gone, where a synth stops being rendered in its silence and goes on from what
// its effects held: the same note twice, two seconds apart, with the effect on for both or for the second alone. The
// second note has to sound the same.
#pragma once
#include "instruments.h"
#include "model/voice/voice.h"
#include "model/voice/voice_sample.h"
#include "modulation/patch/patcher.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <limits>
#include <vector>

extern uint32_t jcong; // the firmware's random numbers

namespace old_tail {
inline constexpr int32_t kOff = std::numeric_limits<int32_t>::min();
inline constexpr size_t kBlock = 64;
inline constexpr int32_t kRest = 2 * kSampleRate / int32_t(kBlock);
using Samples = std::vector<int32_t>;
using Turn = std::function<void(ParamManagerForTimeline&)>;

/// A synth's render through its track, which clears some effects while it is silent; or by itself, as a kit renders its drums
enum class Render { AS_A_TRACK, AS_A_DRUM };
struct Sounding {
	hosted::Kind engine = hosted::Kind::NONE;
	Render render = Render::AS_A_TRACK;
	DistortionMode distortion = DistortionMode::SMOOTH;
};

inline void unpatched(ParamManagerForTimeline& at, int32_t p, int32_t value) {
	at.getUnpatchedParamSet()->params[p].setCurrentValueBasicForSetup(value);
}

inline int32_t peak(Samples const& samples) {
	int32_t most = 0;
	for (int32_t sample : samples) {
		most = std::max(most, std::abs(sample));
	}
	return most;
}

/// The first blocks of the second of two notes, each with its own settings
inline Samples secondNote(Sounding const& sounding, Turn const& for_the_first, Turn const& for_the_second,
                          int32_t first_velocity = 127) {
	Instruments instruments;
	SoundInstrument& synth = *instruments.synth;
	synth.distortionMode = sounding.distortion;
	ParamManagerForTimeline& params = instruments.synth_clip->paramManager;
	if (sounding.engine != hosted::Kind::NONE) {
		synth.setSynthMode(SynthMode::FM, instruments.song);
		synth.hosted_.set(sounding.engine);
		CHECK_TRUE(static_cast<bool>(synth.hosted_));
	}
	synth.setupPatchingForAllParamManagers(instruments.song);
	synth.patcher.performInitialPatching(synth, params);
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	ModelStackWithThreeMainThings* stack = instruments.stack(memory)
	                                           ->addTimelineCounter(instruments.synth_clip)
	                                           ->addOtherTwoThingsButNoNoteRow(&synth, &params);
	auto render = [&](int32_t blocks) {
		Samples out;
		for (int32_t block = 0; block < blocks; block++) {
			std::array<StereoSample, kBlock> output{};
			std::array<int32_t, 2 * kBlock> reverb{};
			if (sounding.render == Render::AS_A_TRACK) {
				std::array<char, MODEL_STACK_MAX_SIZE> track_memory{};
				synth.renderOutput(instruments.stack(track_memory), output, reverb.data(), 0, 0, false, true);
			}
			else {
				synth.render(stack, output, reverb.data(), 0);
			}
			AudioEngine::audioSampleTimer += kBlock;
			for (StereoSample const& sample : output) {
				out.push_back(sample.l);
			}
		}
		return out;
	};
	auto play = [&](int32_t blocks, int32_t velocity) {
		jcong = 380116160;
		std::array<int16_t, kNumExpressionDimensions> mpe{};
		synth.noteOnPostArpeggiator(stack->addSoundFlags(), 45, 45, velocity, mpe.data(), 0, 0, 0);
		Samples out = render(blocks);
		synth.killAllVoices();
		return out;
	};
	for_the_first(params);
	const Samples first = play(200, first_velocity);
	CHECK(peak(first) > 1000);
	render(kRest);
	CHECK_TRUE(synth.isSkippingRendering());
	for_the_second(params);
	return play(8, 127);
}

inline void checkTheSame(Samples const& held, Samples const& fresh) {
	int32_t differ = 0;
	for (size_t i = 0; i < held.size(); i++) {
		differ = std::max(differ, std::abs(held[i] - fresh[i]));
	}
	CHECK_TEXT(differ <= peak(fresh) / 1000,
	           StringFromFormat("differs by %d of %d", int(differ), int(peak(fresh))).asCharString());
}

/// The second note is the same with the effect on for the first as without it
inline void checkNothingIsLeft(Sounding const& sounding, Turn const& on, Turn const& off) {
	checkTheSame(secondNote(sounding, on, on), secondNote(sounding, off, on));
}

inline Turn turns(int32_t p, int32_t value) {
	return [=](ParamManagerForTimeline& at) { unpatched(at, p, value); };
}
} // namespace old_tail
