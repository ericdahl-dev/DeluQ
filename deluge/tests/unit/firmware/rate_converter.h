// The Codec ring's 44.1 kHz made 48 for a sound card that has nothing else: 160 frames for each 147. A polyphase FIR of
// 64 taps a frame, linear in phase, in single floats: each frame of the card's is a sum over the ring's last 64, weighted
// by where it falls between them. The weights are a sinc's, cut at 21.8 kHz, under a Kaiser window (beta 10).
//
// What that does to the sound, worked out from the weights (rate_converter_tests.cpp holds it to these): level to 0.001 dB up to
// 18 kHz and to 0.02 dB at 20; the images of what is under 20 kHz at -99 dB or less; the rest, rounding, under -130 dB. Heard
// 32 of the ring's frames later, 0.73 ms. A mix at full scale can come out a little over it, and is cut there, not wrapped.
//
// start() makes the weights and takes the memory, on the thread that opens the card. The rest is the player's: no wait, no
// allocation, and as much to do for every period of a channel pair, whatever is in it.
#pragma once
#include "ring_position.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <vector>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace host_audio {

class RateConverter {
public:
	static constexpr unsigned kTo = 48000;
	static constexpr unsigned kUp = 160;   ///< Frames out
	static constexpr unsigned kDown = 147; ///< for each of these in
	static constexpr unsigned kTaps = 64;
	static constexpr unsigned kIn = RingPosition::kPeriod;                ///< Frames in at a time
	static constexpr unsigned kMostOut = (kIn * kUp + kDown - 1) / kDown; ///< and out: 35, or one less

	/// For this many pairs of channels, from silence.
	void start(unsigned pairs) {
		if (weights_.empty()) {
			makeWeights();
		}
		held_.assign(size_t(pairs) * 2 * (kTaps - 1 + kIn), 0.0f);
		at_ = next_ = 0;
	}

	/// The next period begins: how many frames it comes to. pair() is then called once for each pair.
	unsigned begin() {
		at_ = next_;
		unsigned const out = (kIn * kUp - at_ + kDown - 1) / kDown;
		next_ = at_ + out * kDown - kIn * kUp;
		return out;
	}
	/// This pair's period: left(i) and right(i) for each frame i of kIn; to: begin()'s frames, left and right in turn.
	template <typename Left, typename Right>
	void pair(unsigned pair, Left left, Right right, int32_t* to) {
		float* const l = &held_[size_t(pair) * 2 * (kTaps - 1 + kIn)];
		float* const r = l + kTaps - 1 + kIn;
		for (unsigned i = 0; i < kIn; i++) {
			l[kTaps - 1 + i] = float(left(i));
			r[kTaps - 1 + i] = float(right(i));
		}
		for (unsigned at = at_; at < kIn * kUp; at += kDown, to += 2) {
			frame(&weights_[size_t(at % kUp) * kTaps], l + at / kUp, r + at / kUp, to);
		}
		std::memmove(l, l + kIn, (kTaps - 1) * sizeof(float));
		std::memmove(r, r + kIn, (kTaps - 1) * sizeof(float));
	}

	/// How much of the ring, in frames, went in with the periods so far and hasn't come out, once a period is done.
	[[nodiscard]] double held() const { return kTaps / 2 - double(next_) / kUp; }

private:
	/// One frame out: kTaps frames of each channel from l and r on, the oldest first.
	static void frame(float const* weights, float const* l, float const* r, int32_t* to) {
#ifdef __ARM_NEON
		float32x4_t left = vdupq_n_f32(0);
		float32x4_t right = vdupq_n_f32(0);
		for (unsigned i = 0; i < kTaps; i += 4) {
			float32x4_t const w = vld1q_f32(weights + i);
			left = vmlaq_f32(left, w, vld1q_f32(l + i));
			right = vmlaq_f32(right, w, vld1q_f32(r + i));
		}
		float32x2_t const sums = vpadd_f32(vadd_f32(vget_low_f32(left), vget_high_f32(left)),
		                                   vadd_f32(vget_low_f32(right), vget_high_f32(right)));
		vst1_s32(to, vcvt_s32_f32(sums)); // saturates
#else
		float left = 0;
		float right = 0;
		for (unsigned i = 0; i < kTaps; i++) {
			left += weights[i] * l[i];
			right += weights[i] * r[i];
		}
		to[0] = saturated(left);
		to[1] = saturated(right);
#endif
	}
	static int32_t saturated(float sample) {
		constexpr float kFull = 2147483648.0f;
		return sample >= kFull ? INT32_MAX : sample <= -kFull ? INT32_MIN : int32_t(sample);
	}

	/// For each place between two frames in, kUp of them: kTaps weights, the oldest frame's first. Each place's add up to 1, so
	/// that a level that stands still does so exactly.
	void makeWeights() {
		constexpr double kCut = 21800.0 / 44100;
		constexpr double kBeta = 10;
		auto const bessel = [](double x) { // I0
			double sum = 1;
			double term = 1;
			for (int k = 1; k < 40; k++) {
				term *= (x / 2 / k) * (x / 2 / k);
				sum += term;
			}
			return sum;
		};
		weights_.resize(size_t(kUp) * kTaps);
		for (unsigned place = 0; place < kUp; place++) {
			double weights[kTaps];
			double sum = 0;
			for (unsigned i = 0; i < kTaps; i++) {
				double const from = double(kTaps - 1 - i) + double(place) / kUp - kTaps / 2.0; // in frames, off the middle
				double const x = 2 * kCut * from * std::numbers::pi;
				double const half = from / (kTaps / 2.0);
				weights[i] = (x == 0 ? 1 : std::sin(x) / x) * bessel(kBeta * std::sqrt(std::max(0.0, 1 - half * half)));
				sum += weights[i];
			}
			for (unsigned i = 0; i < kTaps; i++) {
				weights_[size_t(place) * kTaps + i] = float(weights[i] / sum);
			}
		}
	}

	std::vector<float> weights_;
	std::vector<float> held_; ///< Each channel's last kTaps - 1 frames, and room for a period after them
	unsigned at_ = 0;   ///< Where the period's first frame out is, in kUp-ths of a frame in
	unsigned next_ = 0; ///< And the next one's
};

} // namespace host_audio
