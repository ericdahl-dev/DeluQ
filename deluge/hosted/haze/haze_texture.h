/* SPDX-License-Identifier: GPL-3.0-or-later */
// HAZE's sound: a second of what is sent to it, played again as grains or as a delay, and its freeze. Its order of things and
// its numbers follow granular_processor.cc of the source (PIN.md; MIT, Copyright 2014 Emilie Gillet), at 44.1 kHz.
//
// render() takes any number of frames and costs the same for each: what the source works out once a block is worked out
// every 44 samples (a millisecond, as there), wherever the renders are cut. What it renders doesn't depend on that cut.
// It allocates nothing and waits for nothing; making one zeroes its 0.3 MB, so that isn't for the audio routine.
#pragma once
#include "haze/grains/diffuser.h"
#include "haze/grains/granular_sample_player.h"
#include "haze/grains/looping_sample_player.h"
#include "haze/grains/pitch_shifter.h"
#include "haze/grains/reverb.h"
#include "haze/haze_values.h"
#include <cstddef>

namespace hosted::haze {

/// TONE's lowpass at OPEN, Hz. At 32 kHz the source's 16000 is all there is; here it would take a little of the top each time
/// an echo goes round.
inline constexpr float kOpen = 19800;

/// What the sound is made of, as the source's own numbers.
struct Sound {
	Mode mode = Mode::granular;
	hazelib::GranularParameters grains{};
	hazelib::LoopingParameters loop{};
	float ratio = 1;       ///< DELAY: the echoes' pitch
	float diffusion = 0;   ///< 0 to 1
	float lowpass = kOpen; ///< DELAY, Hz
	float highpass = 15.6f;
	float feedback = 0; ///< 0 to 1
	float reverb = 0;   ///< 0 to 1
	float level = 1;    ///< The return, 1 being 0 dB
	/// The source gives a frozen sound more reverb by its feedback. HAZE doesn't: only for a clip to compare.
	bool frozenFeedbackIsReverb = false;
};

/// The settings, a sixteenth being this many samples and a frozen DELAY this many of them back.
Sound soundOf(Settings const& settings, double sixteenth, int32_t stepsBack);

/// After Svf in the source's filter.h (stmlib).
class Filter {
public:
	void set(float hertz, float resonance);
	template <bool highpass>
	float process(float in) {
		float const hp = (in - r_ * state1_ - g_ * state1_ - state2_) * h_;
		float const bp = g_ * hp + state1_;
		state1_ = g_ * hp + bp;
		float const lp = g_ * bp + state2_;
		state2_ = g_ * bp + lp;
		return highpass ? hp : lp;
	}
	/// What is far below hearing becomes nothing, so silence isn't dearer than sound.
	void settle() {
		state1_ = (state1_ + 1.0e-10f) - 1.0e-10f;
		state2_ = (state2_ + 1.0e-10f) - 1.0e-10f;
	}
	void clear() { state1_ = state2_ = 0; }

private:
	float g_ = 0, r_ = 1, h_ = 1, state1_ = 0, state2_ = 0;
};

class Texture {
public:
	static constexpr int32_t kStep = 44; ///< Samples from one look at the settings to the next
	static constexpr int32_t kLate = kStep + hazelib::PitchShifter::kDelay + hazelib::LoopingSamplePlayer::kReadDelay;
	static constexpr int32_t kShortestLoop = 200;
	static constexpr int32_t kMostGrains = hazelib::GranularSamplePlayer::kMaxNumGrains;

	Texture();
	Texture(Texture const&) = delete;
	Texture& operator=(Texture const&) = delete;

	/// Heard from the next step on, without a click whatever changes. The first is there at once.
	void set(Sound const& sound);
	/// From the next sample rendered on.
	void freeze(bool on) {
		if (on != frozen_) {
			newFreeze_ = frozen_ = on;
		}
	}
	[[nodiscard]] bool frozen() const { return frozen_; }
	/// No more grains than this, 1 to kMostGrains. Those too many end within 5 ms.
	void limitGrains(int32_t most) { mostGrains_ = most; }
	/// Whether a grain was held back for the limit in the last render.
	[[nodiscard]] bool limited() const { return limited_; }
	[[nodiscard]] int32_t grains() const { return player_.active_grains(); }

	/// in: what is sent, 1 being full scale. Adds nothing to out: it is written.
	void render(hazelib::FloatFrame const* in, hazelib::FloatFrame* out, size_t frames);

	/// The most that was heard since the last call, 1 being full scale.
	float takePeak() {
		float const peak = peak_;
		peak_ = 0;
		return peak;
	}

	/// For whoever has to free it later (haze.cpp).
	Texture* nextToFree = nullptr;

private:
	void step();
	void run(hazelib::FloatFrame const* in, hazelib::FloatFrame* out, int32_t frames);

	Sound wanted_{};
	Sound now_{}; ///< wanted_, the parts that glide on their way there
	bool any_ = false;
	bool frozen_ = false;
	bool newFreeze_ = false;
	bool limited_ = false;
	int32_t mostGrains_ = kMostGrains;
	int32_t at_ = 0;       ///< Samples since the last step
	float freezing_ = 0;   ///< To 1 while it is frozen, slowly: frozenFeedbackIsReverb alone
	float recording_ = 1;  ///< To 0 while it is frozen, and the feedback with it
	float feedbackGain_ = 0, feedbackStep_ = 0, feedbackTarget_ = 0;
	float level_ = 0, levelStep_ = 0;
	float duck_ = 1;   ///< To 0 and back around a change of mode
	int32_t wait_ = 0; ///< Samples still to stay at 0
	float peak_ = 0;

	hazelib::AudioBuffer memory_;
	hazelib::GranularSamplePlayer player_;
	hazelib::LoopingSamplePlayer looper_;
	hazelib::Diffuser diffuser_;
	hazelib::PitchShifter shifter_;
	hazelib::Reverb reverb_;
	Filter feedbackFilter_[2], lowpass_[2], highpass_[2];
	/// The last step's, both one step long: what was sent, and what comes round again. So an echo and its repeats are the
	/// same time apart.
	hazelib::FloatFrame late_[kStep] = {};
	hazelib::FloatFrame feedback_[kStep] = {};
	float envelope_[kStep] = {};
};

} // namespace hosted::haze
