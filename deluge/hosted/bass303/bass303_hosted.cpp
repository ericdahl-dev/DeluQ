/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "bass303_hosted.h"

#include <cmath>
#include <cstring>

namespace hosted {
namespace {

constexpr float kSampleRate = 44100.0f;
constexpr uint32_t kControlEvery = 8; // samples between control steps (pitch, cutoff)
// One-pole steps, each 1 - exp(-1 / (seconds * rate)), written out so no library call decides them.
constexpr float kSlideStep = 0.00903f;   // a control step toward the pitch: 20 ms, so a slide lands in about 60 ms
constexpr float kAttackStep = 0.0224f;   // the gate opening: 1 ms
constexpr float kReleaseStep = 0.00283f; // the gate closing: 8 ms
constexpr float kAmpDecay = 0.99999093f; // a held note fades over 2.5 s
constexpr float kAccentDecay = 0.99988663f; // an accented note's filter envelope: 200 ms
constexpr float kSilent = 1.0e-4f;       // -80 dB: the tail is over
constexpr float kOutputScale = 67108864.0f; // float 1.0 to Q31 2^26, the level one loud Deluge voice has
constexpr uint8_t kMagic[4] = {'B', '3', '0', '3'};
constexpr uint8_t kRecordVersion = 1;
constexpr uint8_t kDefaults[Bass303::kParamCount] = {48, 80, 80, 48, 100, 0, 64};

int32_t potMax(int32_t id) {
	return id == Bass303::kWave ? 1 : 127;
}

// tanh's shape, bounded to +-1 and cheap: what keeps the filter's feedback from running away.
inline float softClip(float x) {
	if (x > 3.0f) {
		return 1.0f;
	}
	if (x < -3.0f) {
		return -1.0f;
	}
	const float x2 = x * x;
	return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// The step a naive edge needs so it does not alias (polyBLEP), for a phase `t` and an increment `dt`.
inline float blep(float t, float dt) {
	if (t < dt) {
		t /= dt;
		return t + t - t * t - 1.0f;
	}
	if (t > 1.0f - dt) {
		t = (t - 1.0f) / dt;
		return t * t + t + t + 1.0f;
	}
	return 0.0f;
}

} // namespace

Bass303::Bass303() {
	std::memcpy(pot_, kDefaults, sizeof(pot_));
	derive();
}

void Bass303::derive() {
	baseHz_ = 80.0f * std::exp2(6.0f * static_cast<float>(pot_[kCutoff]) / 127.0f); // 80 Hz to 5.1 kHz
	feedback_ = 3.95f * static_cast<float>(pot_[kResonance]) / 127.0f;
	envOctaves_ = 4.5f * static_cast<float>(pot_[kEnvMod]) / 127.0f;
	const float seconds = 0.2f * std::exp2(3.32f * static_cast<float>(pot_[kDecay]) / 127.0f); // 0.2 s to 2 s
	decayCoef_ = std::exp(-1.0f / (seconds * kSampleRate));
	accent_ = static_cast<float>(pot_[kAccent]) / 127.0f;
	tuneSemis_ = (static_cast<float>(pot_[kTune]) - 64.0f) / 64.0f;
	if (active_) {
		envCoef_ = accented_ ? kAccentDecay : decayCoef_;
	}
}

void Bass303::setParam(int32_t id, int32_t value) {
	if (id < 0 || id >= kParamCount) {
		return;
	}
	const int32_t max = potMax(id);
	pot_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	derive();
}

int32_t Bass303::param(int32_t id) const {
	return (id < 0 || id >= kParamCount) ? 0 : pot_[id];
}

void Bass303::trigger(int32_t note, bool accent) {
	if (!active_) { // out of silence: a clean start
		y1_ = y2_ = y3_ = y4_ = hpX_ = hpY_ = 0.0f;
		phase_ = 0.0f;
		ampGate_ = 0.0f;
	}
	active_ = true;
	gate_ = true;
	accented_ = accent;
	targetNote_ = static_cast<float>(note);
	pitch_ = targetNote_ + bendSemis_ + tuneSemis_; // a new note jumps; only an overlap slides
	env_ = 1.0f;
	envCoef_ = accent ? kAccentDecay : decayCoef_;
	ampEnv_ = 1.0f;
	tick_ = 0;
}

void Bass303::noteOn(int32_t note, int32_t velocity) {
	if (note < 0 || note > 127 || velocity < 1 || velocity > 127) {
		return;
	}
	if (heldCount_ == kHeldMax) { // the oldest goes
		std::memmove(held_, held_ + 1, kHeldMax - 1);
		heldCount_--;
	}
	const bool slide = heldCount_ > 0 && gate_;
	held_[heldCount_++] = static_cast<int8_t>(note);
	if (slide) {
		targetNote_ = static_cast<float>(note); // the envelopes carry on
	}
	else {
		trigger(note, velocity >= kAccentVelocity);
	}
}

void Bass303::noteOff(int32_t note) {
	for (int32_t i = heldCount_ - 1; i >= 0; i--) {
		if (held_[i] == note) {
			std::memmove(held_ + i, held_ + i + 1, static_cast<size_t>(heldCount_ - 1 - i));
			heldCount_--;
			break;
		}
	}
	if (heldCount_ == 0) {
		gate_ = false;
	}
	else if (gate_) {
		targetNote_ = static_cast<float>(held_[heldCount_ - 1]); // back to the note still held, sliding
	}
}

void Bass303::allNotesOff() {
	heldCount_ = 0;
	gate_ = false;
}

void Bass303::allSoundOff() {
	heldCount_ = 0;
	gate_ = false;
	active_ = false;
	ampGate_ = ampEnv_ = env_ = 0.0f;
	y1_ = y2_ = y3_ = y4_ = hpX_ = hpY_ = 0.0f;
}

void Bass303::pitchBend(int32_t bend) {
	bend = bend < -8192 ? -8192 : (bend > 8191 ? 8191 : bend);
	bendSemis_ = 2.0f * static_cast<float>(bend) / 8192.0f;
}

void Bass303::control() {
	const float target = targetNote_ + bendSemis_ + tuneSemis_;
	pitch_ += (target - pitch_) * kSlideStep;
	if (std::fabs(target - pitch_) < 0.001f) {
		pitch_ = target;
	}
	inc_ = 440.0f * std::exp2((pitch_ - 69.0f) / 12.0f) / kSampleRate;
	if (inc_ > 0.45f) {
		inc_ = 0.45f;
	}
	float octaves = envOctaves_ * env_;
	if (accented_) {
		octaves += 2.0f * accent_ * env_; // the accent opens the filter further
	}
	float hz = baseHz_ * std::exp2(octaves);
	hz = hz > 12000.0f ? 12000.0f : hz;
	const float w = 6.2831853f * hz / kSampleRate;
	g_ = w / (1.0f + w);
}

void Bass303::renderAdd(int32_t* stereo, size_t frames) {
	if (!active_) {
		return;
	}
	const bool square = pot_[kWave] != 0;
	const float level = accented_ ? 1.0f + accent_ : 1.0f;
	for (size_t i = 0; i < frames; i++) {
		if (tick_ == 0) {
			control();
		}
		tick_ = (tick_ + 1) % kControlEvery;

		float osc;
		if (square) {
			float half = phase_ + 0.5f;
			half -= half >= 1.0f ? 1.0f : 0.0f;
			osc = (phase_ < 0.5f ? 0.6f : -0.6f) + 0.6f * (blep(phase_, inc_) - blep(half, inc_));
		}
		else {
			osc = 2.0f * phase_ - 1.0f - blep(phase_, inc_);
		}
		phase_ += inc_;
		phase_ -= phase_ >= 1.0f ? 1.0f : 0.0f;

		// Four one-pole lowpasses in a row with the last fed back, the feedback bounded: 24 dB an octave here,
		// where the 303's own ladder is nearer 18. Bass lost to resonance is partly given back at the input.
		const float in = softClip(osc * (0.5f + 0.12f * feedback_) - feedback_ * y4_);
		y1_ += g_ * (in - y1_);
		y2_ += g_ * (y1_ - y2_);
		y3_ += g_ * (y2_ - y3_);
		y4_ += g_ * (y3_ - y4_);
		// The coupling capacitors: a highpass at about 20 Hz, which also takes the square's offset.
		hpY_ = 0.99716f * (hpY_ + y4_ - hpX_);
		hpX_ = y4_;

		env_ *= envCoef_;
		ampEnv_ *= kAmpDecay;
		ampGate_ += gate_ ? (1.0f - ampGate_) * kAttackStep : -ampGate_ * kReleaseStep;
		const float amp = ampGate_ * ampEnv_;
		if (!gate_ && amp < kSilent) { // the tail is over: nothing more comes out until a note
			allSoundOff();
			return;
		}
		const auto out = static_cast<int32_t>(hpY_ * amp * level * kOutputScale);
		stereo[2 * i] += out;
		stereo[2 * i + 1] += out;
	}
}

size_t Bass303::save(std::span<uint8_t> record) const {
	if (record.size() < kRecordBytes) {
		return 0;
	}
	std::memcpy(record.data(), kMagic, 4);
	record[4] = kRecordVersion;
	std::memcpy(record.data() + 5, pot_, kParamCount);
	return kRecordBytes;
}

bool Bass303::load(std::span<const uint8_t> record) {
	if (record.size() != kRecordBytes || std::memcmp(record.data(), kMagic, 4) != 0 || record[4] != kRecordVersion) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		if (record[5 + static_cast<size_t>(id)] > potMax(id)) {
			return false;
		}
	}
	allNotesOff();
	std::memcpy(pot_, record.data() + 5, kParamCount);
	derive();
	return true;
}

} // namespace hosted
