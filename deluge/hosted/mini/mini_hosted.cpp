/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mini_hosted.h"

#include "../control_curves.h"
#include "../control_text.h"

#include <algorithm>
#include <cstring>

namespace hosted {
namespace {
constexpr float kRate = 44100.0f;
// The voice's float to the Sound's Q31. The ladder's stages cannot leave +-1 (below), so the voice peaks under
// 11 whatever the patch does (the volume's top 1.32, the drive's most make-up 2.52, the emphasis's 3.3): with 2^24.5
// here that is 16 dB under the Q31's limit. A plain bass peaks near 0.5, so near 2^24, where the 303's plain note
// is. By arithmetic, not by ear.
constexpr float kOutputScale = 23726566.0f;
constexpr uint8_t kMagic[4] = {'M', 'I', 'N', 'I'};
constexpr uint8_t kRecordVersion = 1;
constexpr float kNote0Hz = 8.1757989f;

constexpr uint8_t kMax[Mini::kParamCount] = {127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 1,  5,   5,  5,
                                             5,   5,   5,   127, 127, 127, 127, 1,   14,  14,  127, 127, 3, 127};

// 2^x from multiplies and adds alone, so every build gives the same bits: the nearest whole power by its exponent,
// the rest (within half an octave) by seven terms of the series, good to 1 part in 10^6.
float pow2(float x) {
	x = x < -100.0f ? -100.0f : (x > 100.0f ? 100.0f : x);
	const auto n = static_cast<int32_t>(x + (x >= 0.0f ? 0.5f : -0.5f));
	const float f = (x - static_cast<float>(n)) * 0.69314718f;
	const float p =
	    1.0f + f * (1.0f + f * (0.5f + f * (0.16666667f + f * (0.041666668f + f * (0.0083333338f + f * 0.0013888889f)))));
	const uint32_t bits = static_cast<uint32_t>(n + 127) << 23;
	float scale;
	std::memcpy(&scale, &bits, sizeof scale);
	return p * scale;
}

// 1 - e^-a, for a one-pole's coefficient; the short series where the float's own subtraction would lose it.
float onePole(float a) {
	return a < 0.001f ? a * (1.0f - 0.5f * a) : 1.0f - pow2(-1.442695f * a);
}

// A soft limit to +-1 that never passes it: what a transistor pair does to a signal too large for it.
inline float soft(float x) {
	x = x < -3.0f ? -3.0f : (x > 3.0f ? 3.0f : x);
	const float xx = x * x;
	return x * (27.0f + xx) / (27.0f + 9.0f * xx);
}

// What a step up at an edge must be given so that it is band-limited (polyBLEP): the difference between the step
// smoothed and the step itself. `t` is the phase past the edge, `dt` the phase a frame.
// Two points, one frame each side of the edge, for a step of two (a saw's fall, a pulse's edge): what low notes
// get, where nothing of the edge reaches the ear folded.
inline float edge2(float t, float dt) {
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
// The same for a unit step, to blend with the four-point one.
inline float blep2(float t, float dt) {
	return 0.5f * edge2(t, dt);
}
// Four points, two frames each side, the step smoothed by a cubic B-spline (Valimaki, Pekonen and Nam, 2012): what
// high notes get. It folds 11 dB less back than two points do (a saw at C7: the strongest stray partial 61 dB under
// the fundamental, not 50), and takes 3 dB off the top at 15 kHz, which is why low notes are left with two.
inline float blep4(float t, float dt) {
	float r = 0.0f;
	const float two = dt + dt;
	if (t < two) { // after the edge
		float d = t / dt;
		if (d < 1.0f) {
			r = d * (0.66666667f + d * d * (d * 0.125f - 0.33333333f)) - 0.5f;
		}
		else {
			d -= 1.0f;
			r = d * (0.16666667f + d * (d * (0.16666667f - d * 0.041666668f) - 0.25f)) - 0.041666668f;
		}
	}
	const float until = 1.0f - t;
	if (until <= two) { // before the next one
		float d = until / dt;
		if (d <= 1.0f) {
			d = 1.0f - d;
			r += 0.041666668f + d * (0.16666667f + d * (0.25f + d * (0.16666667f - d * 0.125f)));
		}
		else {
			d = 2.0f - d;
			const float dd = d * d;
			r += dd * dd * 0.041666668f;
		}
	}
	return r;
}
// `four` is how much of the four-point correction a note gets: none under 459 Hz (a 96th of the rate), all of it
// from 919 Hz, a blend over the octave between so that a glide passes no seam.
inline float blep(float t, float dt, float four) {
	if (four <= 0.0f) {
		return blep2(t, dt);
	}
	if (four >= 1.0f) {
		return blep4(t, dt);
	}
	const float two = blep2(t, dt);
	return two + four * (blep4(t, dt) - two);
}

// And for a corner, where the slope changes by one a frame: the same idea one integration on (a two-point
// polyBLAMP). `t` is the phase past the corner; the result is in frames, to be scaled by the slope's change.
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

// What a triangle (-1 at phase 0, 1 at a half) is given at its two corners from 459 Hz up (`four`, as for the edges),
// to round them as much as band-limiting asks: the slope changes by 8 dt a frame at each. Nothing under that, so a
// low triangle is the samples it always was.
inline float corners(float p, float dt, float four) {
	if (four <= 0.0f) {
		return 0.0f;
	}
	float half = p + 0.5f;
	half = half >= 1.0f ? half - 1.0f : half;
	return four * 8.0f * dt * (blamp(p, dt) - blamp(half, dt));
}

// One frame of the three oscillators, mixed, for when one of them is at 459 Hz or over (chosen once a control
// chunk, Mini::chunk()): each blends its edges by its own pitch.
template <class Oscs>
inline float oscillatorsHigh(Oscs& oscs) {
	float mix = 1.0e-18f; // never exactly nothing, so the ladder's stages do not decay into denormals
	for (auto& osc : oscs) {
		const float p = osc.phase;
		const float dt = osc.inc;
		if (osc.level > 0.0f) {
			const float four = osc.four;
			float v;
			if (osc.wave == 0) {
				v = 1.0f - 4.0f * (p < 0.5f ? 0.5f - p : p - 0.5f) + corners(p, dt, four);
			}
			else if (osc.wave <= 2) {
				v = 2.0f * p - 1.0f - 2.0f * blep(p, dt, four);
				if (osc.wave == 1) {
					v = 0.5f * (v + 1.0f - 4.0f * (p < 0.5f ? 0.5f - p : p - 0.5f)) + 0.5f * corners(p, dt, four);
				}
			}
			else {
				const float w = osc.width;
				float past = p - w;
				past = past < 0.0f ? past + 1.0f : past;
				v = (p < w ? 1.0f : -1.0f) - (2.0f * w - 1.0f) + 2.0f * (blep(p, dt, four) - blep(past, dt, four));
			}
			mix += v * osc.level;
		}
		float next = p + dt;
		next = next >= 1.0f ? next - 1.0f : next;
		osc.phase = next;
		osc.inc = dt + osc.incStep;
	}
	return mix;
}

constexpr float kRangeSemis[6] = {-48.0f, -24.0f, -12.0f, 0.0f, 12.0f, 24.0f};
constexpr float kPulseWidth[6] = {0.5f, 0.5f, 0.5f, 0.5f, 0.25f, 0.125f};

bool isControl(int32_t control) {
	return control >= 0 && control < Engine::kControls;
}
constexpr const char* kControlNames[Engine::kControls] = {"CUTOFF", "EMPHASIS", "CONTOUR", "ATTACK",
                                                          "DECAY",  "SUSTAIN",  "GLIDE",   "DRIVE"};
} // namespace

int32_t Mini::paramMax(int32_t id) {
	return (id >= 0 && id < kParamCount) ? kMax[id] : 0;
}

// cutoff emphasis contour f.attack f.decay f.sustain glide drive | l.attack l.decay l.sustain decay switch |
// ranges | waves | levels | noise pink | semitones | cents | key tracking | volume
const Mini::Preset Mini::kPreset[Mini::kPresets] = {
    // three oscillators, two saws a few cents apart and a square an octave down: what a new sound is
    {"FAT BASS", {40, 30, 62, 0, 62, 25, 0, 72, 0, 80, 110, 1, 3, 3, 2, 2, 2, 3, 110, 105, 95, 0, 0, 7, 7, 73, 56, 1, 96}},
    // a triangle and a quiet square, hardly any contour: the floor under a track
    {"SUB BASS", {34, 0, 25, 0, 70, 60, 0, 64, 2, 80, 120, 0, 2, 3, 3, 0, 3, 2, 127, 60, 0, 0, 0, 7, 7, 64, 64, 2, 104}},
    // a short contour on a closed filter with some emphasis: each note snaps
    {"PLUCK BASS", {36, 70, 92, 0, 58, 8, 0, 70, 0, 72, 0, 1, 3, 3, 3, 2, 3, 2, 110, 90, 0, 0, 0, 7, 7, 64, 64, 1, 127}},
    // every level up into the mixer's overload
    {"DRIVEN BASS", {46, 55, 55, 0, 66, 35, 0, 118, 0, 85, 115, 1, 3, 3, 2, 2, 3, 2, 127, 127, 127, 0, 0, 7, 7, 70, 58, 1, 120}},
    // two saws and one an octave up, open, with glide
    {"SAW LEAD", {74, 35, 40, 8, 75, 80, 52, 70, 4, 90, 115, 1, 3, 3, 4, 2, 2, 2, 110, 110, 60, 0, 0, 7, 7, 72, 58, 2, 92}},
    // a square with a narrow pulse on top: hollow, with a slower glide
    {"SQUARE LEAD", {68, 50, 45, 14, 70, 70, 62, 66, 6, 90, 115, 1, 3, 3, 4, 3, 5, 3, 115, 80, 0, 0, 0, 7, 7, 64, 68, 2, 96}},
    // the second oscillator a fifth up
    {"FIFTH LEAD", {78, 25, 35, 0, 72, 75, 40, 72, 2, 90, 115, 1, 3, 3, 2, 2, 2, 3, 110, 100, 70, 0, 0, 14, 7, 64, 64, 2, 90}},
    // the filter singing by itself, in tune with the keys, over a breath of pink noise
    {"WHISTLE", {64, 127, 0, 0, 60, 127, 48, 64, 30, 70, 120, 1, 3, 3, 3, 0, 0, 0, 0, 0, 0, 40, 1, 7, 7, 64, 64, 3, 80}},
};

bool Mini::loadPreset(int32_t index) {
	if (index < 0 || index >= kPresets) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, kPreset[index].pots[id]);
	}
	return true;
}

// A param of the record, played bare: any live control on it is gone
void Mini::setRecord(int32_t id, int32_t value) {
	const int32_t max = kMax[id];
	record_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	play_[id] = record_[id];
	dirty_ = true;
	for (int32_t control = 0; control < kControls; control++) {
		if (kLiveControls[control] == id) {
			controlSet_[control] = false;
		}
	}
}

void Mini::setParam(int32_t id, int32_t value) {
	if (id < 0 || id >= kParamCount) {
		return;
	}
	const int32_t max = kMax[id];
	record_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	for (int32_t control = 0; control < kControls; control++) {
		if (kLiveControls[control] == id && controlSet_[control]) {
			return; // the live control goes on playing its own value
		}
	}
	play_[id] = record_[id];
	dirty_ = true;
}

ControlInfo Mini::controlInfo(int32_t control) const {
	return isControl(control) ? ControlInfo{kControlNames[control], false, 0} : ControlInfo{"", false, 0};
}

int32_t Mini::patchPosition(int32_t control) const {
	return isControl(control) ? curve::notTheMarker(curve::linearPosition(record_[kLiveControls[control]], 0, 127)) : 0;
}

void Mini::setControl(int32_t control, int32_t position) {
	if (!isControl(control)) {
		return;
	}
	const int32_t id = kLiveControls[control];
	const auto pot = static_cast<uint8_t>(curve::linear(position, 0, 127));
	controlSet_[control] = true;
	if (play_[id] != pot) {
		play_[id] = pot;
		dirty_ = true;
	}
}

bool Mini::controlIdle(int32_t control) const {
	if (!isControl(control)) {
		return false;
	}
	switch (kLiveControls[control]) {
	case kFilterAttack:
	case kFilterDecay:
	case kFilterSustain:
		return play_[kContour] == 0;
	default:
		return false;
	}
}

void Mini::controlText(int32_t control, int32_t position, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	if (!isControl(control)) {
		return;
	}
	const int32_t id = kLiveControls[control];
	const int32_t pot = curve::linear(position, 0, 127);
	const auto times = [](int32_t ms, int32_t cents) { // ms times 2^(cents / 1200)
		return static_cast<int32_t>(ms * curve::milliHzOfCents(cents) / curve::milliHzOfCents(0));
	};
	switch (id) {
	case kCutoff: // note 12 and ten octaves over the pot
		text::hz(text, static_cast<long>((curve::milliHzOfCents(1200 + pot * 12000 / 127) + 500) / 1000));
		break;
	case kFilterAttack: // 1 ms to 10 s
		text::ms(text, times(1, pot * 15945 / 127));
		break;
	case kFilterDecay: // 5 ms to 10 s
		text::ms(text, times(5, pot * 13200 / 127));
		break;
	case kGlide: // 2 ms to 4 s
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else {
			text::ms(text, times(2, pot * 13200 / 127));
		}
		break;
	default:
		text::print(text, "%ld %%", (pot * 100L + 63) / 127);
		break;
	}
}

Mini::Mini() {
	std::memset(held_, 0, sizeof held_);
	loadPreset(0);
}

// Everything the params decide, worked out when one changed (at a chunk's start), not a frame at a time
void Mini::coefficients() {
	dirty_ = false;
	const auto pot = [this](int32_t id) { return static_cast<float>(play_[id]); };
	// a contour's time is to within 5 % of where it is going: three time constants
	const auto perFrame = [](float seconds) { return onePole(3.0f / (seconds * kRate)); };
	const float attackOctaves = 13.2877f / 127.0f, decayOctaves = 11.0f / 127.0f;
	const float quick = perFrame(0.010f);
	const bool decays = play_[kDecaySwitch] != 0;
	// the attack aims past the top (1.3) and is cut at 1, as a charging capacitor is: 1.47 time constants
	fAttack_ = onePole(1.4663f / (0.001f * pow2(pot(kFilterAttack) * attackOctaves) * kRate));
	fDecay_ = perFrame(0.005f * pow2(pot(kFilterDecay) * decayOctaves));
	fSustain_ = pot(kFilterSustain) / 127.0f;
	fRelease_ = decays ? fDecay_ : quick;
	aAttack_ = onePole(1.4663f / (0.001f * pow2(pot(kLoudAttack) * attackOctaves) * kRate));
	aDecay_ = perFrame(0.005f * pow2(pot(kLoudDecay) * decayOctaves));
	aSustain_ = pot(kLoudSustain) / 127.0f;
	aRelease_ = decays ? aDecay_ : quick;
	glide_ = play_[kGlide] == 0
	             ? 1.0f
	             : onePole(3.0f * kChunk / (0.002f * pow2(pot(kGlide) * decayOctaves) * kRate));
	// the mixer: 64 is plain; up to 16 dB into the overload, with half of it taken back after the filter
	driveIn_ = pow2((pot(kDrive) - 64.0f) / 24.0f);
	driveOut_ = pow2(-(pot(kDrive) - 64.0f) / 48.0f);
	// the loop gain: the ladder sings from 4, which the dial passes near 111
	feedback_ = 4.6f * pot(kEmphasis) / 127.0f;
	cutoffBase_ = 12.0f + pot(kCutoff) * (120.0f / 127.0f);
	contourRange_ = pot(kContour) * (72.0f / 127.0f);
	keyTrack_ = pot(kKeyTrack) / 3.0f;
	// the emphasis takes the passband down by 1 / (1 + loop gain); half of that is given back after the filter
	gain_ = pot(kVolume) / 96.0f * driveOut_ * (1.0f + 0.5f * feedback_);
	for (int32_t i = 0; i < 3; i++) {
		const float level = pot(kLevel1 + i) / 127.0f;
		osc_[i].level = level * level * 0.6f;
		osc_[i].wave = play_[kWave1 + i];
		osc_[i].width = kPulseWidth[osc_[i].wave];
	}
	const float noise = pot(kNoise) / 127.0f;
	noiseLevel_ = noise * noise * 0.6f;
	pinkNoise_ = play_[kNoisePink] != 0;
}

// The pitches and the cutoff, every kChunk frames; the frames ramp to them
void Mini::chunk() {
	untilChunk_ = kChunk;
	if (dirty_) {
		coefficients();
	}
	pitch_ += glide_ * (note_ - pitch_);
	const float key = pitch_ + bend_;
	bool high = false;
	for (int32_t i = 0; i < 3; i++) {
		float semis = key + kRangeSemis[play_[kRange1 + i]];
		if (i > 0) {
			semis += static_cast<float>(play_[kSemi2 + i - 1]) - 7.0f;
			semis += (static_cast<float>(play_[kFine2 + i - 1]) - 64.0f) * (0.5f / 64.0f);
		}
		float inc = kNote0Hz * pow2(semis * (1.0f / 12.0f)) * (1.0f / kRate);
		inc = inc > 0.45f ? 0.45f : inc;
		Osc& osc = osc_[i];
		if (osc.inc == 0.0f) {
			osc.inc = inc; // the first chunk: nothing to ramp from
		}
		osc.incStep = (inc - osc.inc) * (1.0f / kChunk);
		const float four = inc * 96.0f - 1.0f; // 0 at a 96th of the rate, 1 at a 48th
		osc.four = four < 0.0f ? 0.0f : (four > 1.0f ? 1.0f : four);
		high = high || osc.four > 0.0f;
	}
	high_ = high;
	float cutoff = cutoffBase_ + contourRange_ * filter_.level + keyTrack_ * (key - 60.0f);
	cutoff = cutoff < 0.0f ? 0.0f : (cutoff > 134.0f ? 134.0f : cutoff); // 8 Hz to 18.8 kHz
	const float hz = kNote0Hz * pow2(cutoff * (1.0f / 12.0f));
	const float g = onePole(6.2831853f * hz / (2.0f * kRate));
	if (g_ == 0.0f) {
		g_ = g;
	}
	gStep_ = (g - g_) * (1.0f / kChunk);
}

void Mini::trigger(int32_t note, bool legato) {
	note_ = static_cast<float>(note);
	gate_ = true;
	untilChunk_ = 0; // the new pitch from the next frame on
	if (!legato) {
		filter_.stage = kAttack;
		loudness_.stage = kAttack;
		if (play_[kEmphasis] >= 100) {
			stage_[0] += 0.004f; // what sets a singing filter off when no oscillator is up: a real one has its hiss
		}
	}
}

void Mini::release() {
	gate_ = false;
	filter_.stage = kRelease;
	loudness_.stage = kRelease;
}

void Mini::noteOn(int32_t note, int32_t velocity) {
	if (note < 0 || note > 127 || velocity < 1 || velocity > 127) {
		return;
	}
	if (heldCount_ == kHeldMax) {
		std::memmove(held_, held_ + 1, kHeldMax - 1);
		heldCount_--;
	}
	const bool legato = heldCount_ > 0 && gate_;
	held_[heldCount_++] = static_cast<int8_t>(note);
	trigger(note, legato);
}

void Mini::noteOff(int32_t note) {
	for (int32_t i = heldCount_ - 1; i >= 0; i--) {
		if (held_[i] == note) {
			std::memmove(held_ + i, held_ + i + 1, static_cast<size_t>(heldCount_ - 1 - i));
			heldCount_--;
			break;
		}
	}
	if (heldCount_ == 0) {
		if (gate_) {
			release();
		}
	}
	else if (gate_) {
		trigger(held_[heldCount_ - 1], true); // back to the note still held
	}
}

void Mini::pitchBend(int32_t bend) {
	bend = bend < -8192 ? -8192 : (bend > 8191 ? 8191 : bend);
	bend_ = static_cast<float>(bend) * (2.0f / 8192.0f);
}

void Mini::allNotesOff() {
	heldCount_ = 0;
	if (gate_) {
		release();
	}
}

void Mini::allSoundOff() {
	heldCount_ = 0;
	release();
	filter_.level = 0.0f;
	loudness_.level = 0.0f;
	loud_ = 0.0f;
	for (float& stage : stage_) {
		stage = 0.0f;
	}
	lastIn_ = 0.0f;
	untilChunk_ = 0;
}

// Up to `frames` frames within one control chunk; returns how many it rendered, fewer when the voice came to rest.
// `High` is whether an oscillator is at 459 Hz or over (Mini::chunk()). The two are separate loops so that the one
// every lower sound runs, which is most of what a bass plays, is the code it was before the four-point edges: the
// compiler specializes that loop by what does not change within it, and did not with both kinds in one.
template <bool High>
size_t Mini::run(int32_t* stereo, size_t frames) {
	for (size_t i = 0; i < frames; i++) {
		if (!sounding()) {
			return i;
		}

		// the contours
		switch (filter_.stage) {
		case kAttack:
			filter_.level += fAttack_ * (1.3f - filter_.level);
			if (filter_.level >= 1.0f) {
				filter_.level = 1.0f;
				filter_.stage = kDecay;
			}
			break;
		case kDecay:
			filter_.level += fDecay_ * (fSustain_ - 0.001f - filter_.level);
			filter_.level = filter_.level < fSustain_ ? fSustain_ : filter_.level;
			break;
		case kRelease:
			filter_.level += fRelease_ * (-0.001f - filter_.level);
			filter_.level = filter_.level < 0.0f ? 0.0f : filter_.level;
			break;
		}
		switch (loudness_.stage) {
		case kAttack:
			loudness_.level += aAttack_ * (1.3f - loudness_.level);
			if (loudness_.level >= 1.0f) {
				loudness_.level = 1.0f;
				loudness_.stage = kDecay;
			}
			break;
		case kDecay:
			loudness_.level += aDecay_ * (aSustain_ - 0.001f - loudness_.level);
			loudness_.level = loudness_.level < aSustain_ ? aSustain_ : loudness_.level;
			break;
		case kRelease:
			loudness_.level += aRelease_ * (-0.001f - loudness_.level);
			loudness_.level = loudness_.level < 0.0f ? 0.0f : loudness_.level;
			break;
		}
		loud_ = loudness_.level;

		// the oscillators, which run on between notes as the original's do
		float mix = 1.0e-18f; // never exactly nothing, so the ladder's stages do not decay into denormals
		if (High) {
			mix = oscillatorsHigh(osc_);
		}
		else {
			for (Osc& osc : osc_) { // every oscillator under 459 Hz: two-point edges, plain triangles
				const float p = osc.phase;
				const float dt = osc.inc;
				if (osc.level > 0.0f) {
					float v;
					if (osc.wave == 0) {
						v = 1.0f - 4.0f * (p < 0.5f ? 0.5f - p : p - 0.5f);
					}
					else if (osc.wave <= 2) {
						v = 2.0f * p - 1.0f - edge2(p, dt);
						if (osc.wave == 1) {
							v = 0.5f * (v + 1.0f - 4.0f * (p < 0.5f ? 0.5f - p : p - 0.5f));
						}
					}
					else {
						const float w = osc.width;
						float past = p - w;
						past = past < 0.0f ? past + 1.0f : past;
						v = (p < w ? 1.0f : -1.0f) - (2.0f * w - 1.0f) + edge2(p, dt) - edge2(past, dt);
					}
					mix += v * osc.level;
				}
				float next = p + dt;
				next = next >= 1.0f ? next - 1.0f : next;
				osc.phase = next;
				osc.inc = dt + osc.incStep;
			}
		}
		if (noiseLevel_ > 0.0f) {
			noiseState_ = noiseState_ * 1664525u + 1013904223u;
			float white = static_cast<float>(static_cast<int32_t>(noiseState_)) * (1.0f / 2147483648.0f);
			if (pinkNoise_) {
				pink_[0] = 0.99765f * pink_[0] + white * 0.0990460f;
				pink_[1] = 0.96300f * pink_[1] + white * 0.2965164f;
				pink_[2] = 0.57000f * pink_[2] + white * 1.0526913f;
				white = (pink_[0] + pink_[1] + pink_[2] + white * 0.1848f) * 0.25f;
			}
			mix += white * noiseLevel_;
		}

		// the mixer's overload, then the ladder at twice the rate: the input and the feedback meet in one soft limit
		// (the first transistor pair), then four one-pole stages. The limit keeps what enters within +-1 and each
		// stage moves only part of the way to what enters it, so no stage can leave +-1: it cannot blow up, whatever
		// the emphasis, the drive or the note.
		const float in = soft(mix * driveIn_);
		const float g = g_;
		float out = 0.0f;
		float x = 0.5f * (lastIn_ + in);
		for (int32_t half = 0; half < 2; half++) {
			const float u = soft(x - feedback_ * stage_[3]);
			stage_[0] += g * (u - stage_[0]);
			stage_[1] += g * (stage_[0] - stage_[1]);
			stage_[2] += g * (stage_[1] - stage_[2]);
			stage_[3] += g * (stage_[2] - stage_[3]);
			out += stage_[3];
			x = in;
		}
		lastIn_ = in;
		g_ = g + gStep_;

		const auto sample = static_cast<int32_t>(0.5f * out * loud_ * gain_ * kOutputScale);
		stereo[2 * i] += sample;
		stereo[2 * i + 1] += sample;
	}
	return frames;
}

void Mini::renderAdd(int32_t* stereo, size_t frames) {
	size_t at = 0;
	while (at < frames) {
		if (!sounding()) {
			// at rest: the ladder is emptied, so nothing small is left to decay, and the oscillators stand still
			for (float& stage : stage_) {
				stage = 0.0f;
			}
			lastIn_ = 0.0f;
			filter_.level = 0.0f;
			untilChunk_ = 0;
			return;
		}
		if (untilChunk_ == 0) {
			chunk();
		}
		const size_t want = std::min(frames - at, static_cast<size_t>(untilChunk_));
		const size_t done = high_ ? run<true>(stereo + 2 * at, want) : run<false>(stereo + 2 * at, want);
		untilChunk_ -= static_cast<int32_t>(done);
		at += done;
	}
}

size_t Mini::save(std::span<uint8_t> record) const {
	if (record.size() < kRecordBytes) {
		return 0;
	}
	std::memcpy(record.data(), kMagic, 4);
	record[4] = kRecordVersion;
	std::memcpy(record.data() + 5, record_, kParamCount);
	return kRecordBytes;
}

bool Mini::load(std::span<const uint8_t> record) {
	if (record.size() != kRecordBytes || std::memcmp(record.data(), kMagic, 4) != 0 || record[4] != kRecordVersion) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		if (record[5 + static_cast<size_t>(id)] > kMax[id]) {
			return false;
		}
	}
	allNotesOff();
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, record[5 + static_cast<size_t>(id)]);
	}
	return true;
}

} // namespace hosted
