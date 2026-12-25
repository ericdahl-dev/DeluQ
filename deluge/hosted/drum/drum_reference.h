// A drum voice of DeluQ's own: a tone part and a noise part, mixed, then drive. Own code throughout.
#pragma once
#include <cmath>
#include <cstdint>

namespace drum {
constexpr float kRate = 44100.0f;

struct Patch {
	// tone
	int wave = 0;            // 0 sine, 1 triangle, 2 saw, 3 square
	float pitchHz = 55.0f;   // where the pitch lands
	float dropSemis = 24.0f; // how far above it the hit starts
	float dropTime = 0.03f;  // the drop's time constant, seconds
	float toneAttack = 0.0f; // seconds
	float toneDecay = 0.25f; // time constant, seconds
	float vibratoHz = 0.0f;
	float vibratoSemis = 0.0f;
	// noise
	float filterMorph = 1.0f; // 0 low, 1 band, 2 high, and between
	float filterHz = 2000.0f;
	float filterQ = 0.8f;
	float noiseAttack = 0.0f;
	float noiseDecay = 0.1f;
	int clap = 0; // 0 none, else that many quick bursts before the tail
	// both
	float mix = 0.3f;   // 0 tone only .. 1 noise only
	float drive = 0.0f; // 0..1
	float level = 1.0f;
};

inline float soft(float x) {
	x = x > 3.0f ? 3.0f : (x < -3.0f ? -3.0f : x);
	return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}
inline float edge2(float t, float dt) { // two-point polyBLEP for a step of two
	if (t < dt) {
		t = t / dt;
		return t + t - t * t - 1.0f;
	}
	if (t > 1.0f - dt) {
		t = (t - 1.0f) / dt;
		return t * t + t + t + 1.0f;
	}
	return 0.0f;
}
inline float blamp(float t, float dt) {
	float d;
	if (t < dt) {
		d = 1.0f - t / dt;
	}
	else if (t > 1.0f - dt) {
		d = 1.0f - (1.0f - t) / dt;
	}
	else {
		return 0.0f;
	}
	return d * d * d * 0.16666667f;
}

class Voice {
public:
	Patch p;
	void hit(float velocity) {
		vel_ = velocity;
		phase_ = 0.0f;
		vibPhase_ = 0.0f;
		t_ = 0;
		drop_ = p.dropSemis * (0.85f + 0.15f * velocity);
		toneEnv_ = p.toneAttack > 0.0f ? 0.0f : 1.0f;
		toneRising_ = p.toneAttack > 0.0f;
		noiseEnv_ = p.noiseAttack > 0.0f ? 0.0f : 1.0f;
		noiseRising_ = p.noiseAttack > 0.0f;
		burst_ = 0;
		burstAt_ = 0;
		ic1_ = ic2_ = 0.0f;
		on_ = true;
		// coefficients
		dropK_ = std::exp(-1.0f / (p.dropTime * kRate));
		toneK_ = std::exp(-1.0f / (p.toneDecay * kRate));
		noiseK_ = std::exp(-1.0f / (p.noiseDecay * kRate));
		toneUp_ = p.toneAttack > 0.0f ? 1.0f / (p.toneAttack * kRate) : 1.0f;
		noiseUp_ = p.noiseAttack > 0.0f ? 1.0f / (p.noiseAttack * kRate) : 1.0f;
		burstK_ = std::exp(-1.0f / (0.0035f * kRate));
		const float g = std::tan(3.14159265f * (p.filterHz > 20000.0f ? 20000.0f : p.filterHz) / kRate);
		k_ = 1.0f / p.filterQ;
		a1_ = 1.0f / (1.0f + g * (g + k_));
		a2_ = g * a1_;
		a3_ = g * a2_;
		const float m = p.filterMorph;
		lowMix_ = m < 1.0f ? 1.0f - m : 0.0f;
		bandMix_ = m < 1.0f ? m : 2.0f - m;
		highMix_ = m > 1.0f ? m - 1.0f : 0.0f;
		const float d = p.drive * (0.85f + 0.15f * velocity);
		driveIn_ = std::exp2(d * 4.5f);
		driveOut_ = 1.0f / soft(driveIn_);
		gain_ = p.level * velocity * std::sqrt(velocity);
	}
	bool sounding() const { return on_; }
	void rekey() { noiseK_ = std::exp(-1.0f / (p.noiseDecay * kRate)); } // a new noise decay for the sound in flight (a choke)
	float next() {
		if (!on_) {
			return 0.0f;
		}
		// tone
		float semis = drop_;
		drop_ *= dropK_;
		if (p.vibratoSemis != 0.0f) {
			semis += p.vibratoSemis * std::sin(6.2831853f * vibPhase_);
			vibPhase_ += p.vibratoHz / kRate;
			vibPhase_ -= vibPhase_ >= 1.0f ? 1.0f : 0.0f;
		}
		float dt = p.pitchHz * std::exp2(semis * (1.0f / 12.0f)) / kRate;
		dt = dt > 0.45f ? 0.45f : dt;
		const float ph = phase_;
		float tone;
		switch (p.wave) {
		case 0:
			tone = std::sin(6.2831853f * ph);
			break;
		case 1: { // rises from 0 at the hit, as the sine does
			float q = ph + 0.25f;
			q -= q >= 1.0f ? 1.0f : 0.0f;
			float h = q + 0.5f;
			h -= h >= 1.0f ? 1.0f : 0.0f;
			tone = 4.0f * (q < 0.5f ? q : 1.0f - q) - 1.0f + 8.0f * dt * (blamp(q, dt) - blamp(h, dt));
			break;
		}
		case 2: {
			float q = ph + 0.5f; // starts at 0
			q -= q >= 1.0f ? 1.0f : 0.0f;
			tone = 2.0f * q - 1.0f - edge2(q, dt);
			break;
		}
		default: {
			float h = ph + 0.5f;
			h -= h >= 1.0f ? 1.0f : 0.0f;
			tone = (ph < 0.5f ? 1.0f : -1.0f) + edge2(ph, dt) - edge2(h, dt);
			break;
		}
		}
		phase_ = ph + dt;
		phase_ -= phase_ >= 1.0f ? 1.0f : 0.0f;
		if (toneRising_) {
			toneEnv_ += toneUp_;
			if (toneEnv_ >= 1.0f) {
				toneEnv_ = 1.0f;
				toneRising_ = false;
			}
		}
		else {
			toneEnv_ *= toneK_;
		}
		// noise
		seed_ = seed_ * 1664525u + 1013904223u;
		const float white = static_cast<float>(static_cast<int32_t>(seed_)) * (1.0f / 2147483648.0f);
		const float v3 = white - ic2_;
		const float v1 = a1_ * ic1_ + a2_ * v3;
		const float v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
		ic1_ = 2.0f * v1 - ic1_;
		ic2_ = 2.0f * v2 - ic2_;
		const float noise = lowMix_ * v2 + bandMix_ * v1 + highMix_ * (white - k_ * v1 - v2);
		if (burst_ < p.clap) { // the quick bursts of a clap: each a short decay, 11 ms apart, then the tail
			noiseEnv_ *= burstK_;
			if (++burstAt_ >= kBurstGap) {
				burstAt_ = 0;
				burst_++;
				noiseEnv_ = 1.0f;
			}
		}
		else if (noiseRising_) {
			noiseEnv_ += noiseUp_;
			if (noiseEnv_ >= 1.0f) {
				noiseEnv_ = 1.0f;
				noiseRising_ = false;
			}
		}
		else {
			noiseEnv_ *= noiseK_;
		}
		const float x = (1.0f - p.mix) * tone * toneEnv_ + p.mix * noise * noiseEnv_;
		const float y = soft(x * driveIn_) * driveOut_ * gain_;
		t_++;
		if (toneEnv_ < 1.0e-4f && noiseEnv_ < 1.0e-4f && burst_ >= p.clap && !toneRising_ && !noiseRising_) {
			on_ = false;
		}
		return y;
	}

private:
	static constexpr int kBurstGap = 485; // 11 ms
	float vel_ = 1.0f, phase_ = 0.0f, vibPhase_ = 0.0f, drop_ = 0.0f, dropK_ = 0.0f;
	float toneEnv_ = 0.0f, toneK_ = 0.0f, toneUp_ = 1.0f, noiseEnv_ = 0.0f, noiseK_ = 0.0f, noiseUp_ = 1.0f, burstK_ = 0.0f;
	bool toneRising_ = false, noiseRising_ = false, on_ = false;
	int burst_ = 0, burstAt_ = 0;
	long t_ = 0;
	uint32_t seed_ = 22222u;
	float ic1_ = 0.0f, ic2_ = 0.0f, a1_ = 0.0f, a2_ = 0.0f, a3_ = 0.0f, k_ = 1.0f;
	float lowMix_ = 0.0f, bandMix_ = 1.0f, highMix_ = 0.0f;
	float driveIn_ = 1.0f, driveOut_ = 1.0f, gain_ = 1.0f;
};
} // namespace drum
