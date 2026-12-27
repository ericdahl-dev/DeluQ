/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "haze/haze_texture.h"
#include "m24/models/stmlib/dsp/dsp.h"
#include <algorithm>
#include <cmath>

namespace hosted::haze {
using hazelib::FloatFrame;
using m24lib::SoftLimit;

namespace {
constexpr float kRate = 44100;

/// What the source's knobs do between two positions, as its converters smooth them: 63 % of the way in 10 ms.
void glide(float& now, float wanted) {
	now += 0.1f * (wanted - now);
	if (std::fabs(wanted - now) < 1.0e-5f) {
		now = wanted;
	}
}
} // namespace

Sound soundOf(Settings const& settings, double sixteenth, int32_t stepsBack) {
	Sound sound;
	auto const part = [&](Control control) { return static_cast<float>(settings.get(control)) * 0.01f; };
	int32_t const level = settings.get(Control::level);
	int32_t const pitch = settings.get(Control::pitch);
	sound.mode = settings.mode;
	sound.feedback = part(Control::feedback);
	sound.reverb = part(Control::reverb);
	// A decibel is 2 to the power of 0.166096, or 1.99316 semitones of level
	sound.level = level == 0 ? 0.0f : ratioOf(1.9931569f * static_cast<float>(returnDecibels(level)));
	if (settings.mode == Mode::granular) {
		float const smooth = part(Control::smooth);
		// The source's DENSITY from 0.62 to 1: its random half, without the silence in the middle
		float const density = 0.62f + 0.38f * part(Control::density);
		sound.grains.position = part(Control::position);
		sound.grains.grain_size = grainSize(settings);
		sound.grains.pitch = static_cast<float>(pitch);
		sound.grains.overlap = (density - 0.53f) * 2.12f;
		sound.grains.window_shape = smooth < 0.75f ? smooth * 1.333f : 1.0f;
		sound.grains.stereo_spread = static_cast<float>(settings.spread) * 0.01f;
		sound.diffusion = std::max((smooth - 0.75f) * 4.0f, 0.0f);
	}
	else {
		int32_t const time = timeThatPlays(settings.get(Control::position), sixteenth);
		int32_t const loop = timeThatPlays(settings.get(Control::size), sixteenth, Control::size);
		// What is late by itself is taken off, so the echo is in time: the memory is written a step late, and the shifter
		sound.loop.delay = std::floor(timeInSamples(time, sixteenth) + 0.5) - Texture::kLate;
		sound.loop.loop_duration = timeInSamples(loop, sixteenth);
		sound.loop.loop_point =
		    std::clamp<int32_t>(stepsBack, 0, mostStepsBack(settings.get(Control::size), sixteenth)) * sixteenth;
		sound.ratio = pitch == 0 ? 1.0f : ratioOf(static_cast<float>(pitch));
		sound.diffusion = part(Control::density);
		sound.lowpass = settings.get(Control::smooth) >= 50 ? kOpen : toneLowpass(settings.get(Control::smooth));
		sound.highpass = toneHighpass(settings.get(Control::smooth));
	}
	return sound;
}

void Filter::set(float hertz, float resonance) {
	// The source's fast tangent
	constexpr float kPi = 3.14159265f;
	constexpr float a = 3.260e-01f * 31.00627668f;
	constexpr float b = 1.823e-01f * 306.0196848f;
	float const f = std::min(hertz / kRate, 0.45f);
	g_ = f * (kPi + f * f * (a + b * f * f));
	r_ = 1.0f / resonance;
	h_ = 1.0f / (1.0f + r_ * g_ + g_ * g_);
}

Texture::Texture() {
	reverb_.set_diffusion(0.7f);
	reverb_.set_input_gain(0.2f);
}

void Texture::set(Sound const& sound) {
	wanted_ = sound;
	if (!any_) {
		any_ = true;
		now_ = sound;
		level_ = sound.level;
		feedbackTarget_ = sound.feedback;
	}
}

void Texture::step() {
	if (now_.mode != wanted_.mode && duck_ <= 0) {
		// Silent: the other mode takes over what the memory holds
		now_.mode = wanted_.mode;
		now_.lowpass = wanted_.lowpass;
		now_.highpass = wanted_.highpass;
		now_.diffusion = wanted_.diffusion;
		player_.Clear();
		looper_.Clear();
		shifter_.Clear();
		for (int side = 0; side < 2; side++) {
			lowpass_[side].clear();
			highpass_[side].clear();
		}
		// The shifter has nothing to give yet
		wait_ = now_.mode == Mode::delay ? hazelib::PitchShifter::kWindowSize : 0;
	}
	if (now_.mode == wanted_.mode) {
		now_.grains = wanted_.grains;
		now_.loop = wanted_.loop;
		now_.ratio = wanted_.ratio;
		glide(now_.diffusion, wanted_.diffusion);
		now_.lowpass += 0.1f * (wanted_.lowpass - now_.lowpass);
		now_.highpass += 0.1f * (wanted_.highpass - now_.highpass);
		now_.frozenFeedbackIsReverb = wanted_.frozenFeedbackIsReverb;
		glide(now_.feedback, wanted_.feedback);
		glide(now_.reverb, wanted_.reverb);
		glide(now_.level, wanted_.level);
	}

	freezing_ += 0.0005f * ((frozen_ ? 1.0f : 0.0f) - freezing_); // About 2 s, as the source has it
	glide(recording_, frozen_ ? 0.0f : 1.0f);
	float const feedback = now_.feedback;
	// From where the last step was to end: what rounding leaves would never be nothing, and slow
	feedbackGain_ = feedbackTarget_;
	feedbackTarget_ = feedback * recording_;
	feedbackStep_ = (feedbackTarget_ - feedbackGain_) * (1.0f / kStep);
	// Keeps the very low from building up
	feedbackFilter_[0].set(20.0f + 100.0f * feedback * feedback, 1.0f);
	feedbackFilter_[1].set(20.0f + 100.0f * feedback * feedback, 1.0f);
	for (int side = 0; side < 2; side++) {
		feedbackFilter_[side].settle();
		lowpass_[side].settle();
		highpass_[side].settle();
	}

	diffuser_.set_amount(now_.diffusion, kStep);
	if (now_.mode == Mode::granular) {
		player_.Prepare(now_.grains, std::clamp(mostGrains_, 1, kMostGrains));
	}
	else {
		shifter_.set_ratio(now_.ratio);
		// The source's, 1 at its open end; from there to ours it goes to none
		float const resonance = now_.lowpass <= 16000
		                            ? 1.0f + 3.0f * (1.0f - feedback) * (0.5f - now_.lowpass / 32000.0f)
		                            : 1.0f - 0.25f * (now_.lowpass - 16000) / (kOpen - 16000);
		for (int side = 0; side < 2; side++) {
			lowpass_[side].set(now_.lowpass, resonance);
			highpass_[side].set(now_.highpass, 1.0f);
		}
	}

	float reverb = now_.reverb * 0.95f;
	if (now_.frozenFeedbackIsReverb) {
		reverb = std::min(reverb + feedback * (2.0f - feedback) * freezing_, 1.0f);
	}
	reverb_.set_amount(reverb * 0.54f, kStep);
	reverb_.set_time(0.35f + 0.63f * reverb);
	reverb_.set_lp(hazelib::Damping(feedback));

	levelStep_ = (now_.level - level_) * (1.0f / kStep);
}

void Texture::render(FloatFrame const* in, FloatFrame* out, size_t frames) {
	limited_ = false;
	while (frames > 0) {
		if (at_ == 0) {
			step();
		}
		int32_t const n = static_cast<int32_t>(std::min<size_t>(frames, size_t(kStep - at_)));
		run(in, out, n);
		in += n;
		out += n;
		frames -= size_t(n);
		at_ = (at_ + n) % kStep;
	}
}

void Texture::run(FloatFrame const* in, FloatFrame* out, int32_t frames) {
	size_t const n = static_cast<size_t>(frames);
	FloatFrame* const late = &late_[at_];
	FloatFrame* const round = &feedback_[at_];

	// What came out a step ago comes round again, on top of what was sent then
	float gain = feedbackGain_;
	for (size_t i = 0; i < n; i++) {
		gain += feedbackStep_;
		float const roundL = feedbackFilter_[0].process<true>(round[i].l);
		float const roundR = feedbackFilter_[1].process<true>(round[i].r);
		FloatFrame const sent = late[i];
		late[i] = in[i];
		out[i].l = sent.l + gain * (SoftLimit(gain * 1.4f * roundL + sent.l) - sent.l);
		out[i].r = sent.r + gain * (SoftLimit(gain * 1.4f * roundR + sent.r) - sent.r);
	}
	feedbackGain_ = gain;
	memory_.WriteFade(out, frames, !frozen_);

	if (now_.mode == Mode::granular) {
		player_.Play(memory_, now_.grains, frozen_, out, envelope_, n);
		limited_ = limited_ || player_.limited();
		diffuser_.Process(out, n);
	}
	else {
		// FREEZE takes effect between steps too. Its first round needs the new POSITION and LOOP now.
		auto const& loop = newFreeze_ && wanted_.mode == Mode::delay ? wanted_.loop : now_.loop;
		looper_.Play(memory_, loop, frozen_, newFreeze_, out, n);
		diffuser_.Process(out, n);
		shifter_.Process(out, n);
		for (size_t i = 0; i < n; i++) {
			out[i].l = highpass_[0].process<true>(lowpass_[0].process<false>(out[i].l));
			out[i].r = highpass_[1].process<true>(lowpass_[1].process<false>(out[i].r));
		}
	}

	newFreeze_ = false;
	// A change of mode goes through silence, before the reverb, whose tail goes on: 5 ms
	// each way, and 32 in between where the shifter fills up
	float const duckStep = (now_.mode == wanted_.mode ? 1.0f : -1.0f) / 220.0f;
	if (duck_ < 1.0f || duckStep < 0) {
		for (size_t i = 0; i < n; i++) {
			if (wait_ > 0) {
				wait_--;
			}
			else {
				duck_ = std::clamp(duck_ + duckStep, 0.0f, 1.0f);
			}
			out[i].l *= duck_;
			out[i].r *= duck_;
		}
	}

	std::copy(&out[0], &out[n], round); // The reverb isn't fed back
	reverb_.Process(out, n);

	float level = level_;
	float peak = peak_;
	for (size_t i = 0; i < n; i++) {
		level += levelStep_;
		// The source's output: 1.2 times, and a soft limit at twice full scale
		float const l = 2.0f * m24lib::SoftClip(0.6f * out[i].l) * level;
		float const r = 2.0f * m24lib::SoftClip(0.6f * out[i].r) * level;
		out[i] = {l, r};
		peak = std::max({peak, std::fabs(l), std::fabs(r)});
	}
	level_ = at_ + frames == kStep ? now_.level : level;
	peak_ = peak;
}

} // namespace hosted::haze
