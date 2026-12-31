/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "drum_hosted.h"

#include "../control_curves.h"
#include "../control_text.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace hosted {
namespace {
constexpr float kRate = 44100.0f;
// The voice's float to the Sound's Q31. The soft limit keeps the voice within the volume's top (1.32) times the
// drive's make-up at no drive (1.29): 1.7, so with 2^25 here a full hit of the loudest preset peaks near 2^25,
// 36 dB under the Q31's limit, about where one of the Deluge's own drums sits before the kit's volume. By
// arithmetic, not by ear.
constexpr float kOutputScale = 33554432.0f;
constexpr uint8_t kMagic[4] = {'D', 'R', 'U', 'M'};
// Where each version of the record ends: before CLICK, before SLOPE, and with all of them
constexpr int32_t kVersionParams[3] = {Drum::kClick, Drum::kNoiseSlope, Drum::kParamCount};
constexpr int32_t kClickFrames = 216;      // 4.9 ms, whole chunks
constexpr float kClickLow = 1200.0f;       // Hz, where it falls to
constexpr float kNote0Hz = 8.1757989f;
constexpr int32_t kBurstGap = 485;  // 11 ms between a clap's bursts
constexpr float kBurstTime = 0.0035f; // and each one's time constant
constexpr float kSilent = 1.0e-4f;  // an envelope 80 dB down is over
constexpr const char* kControlNames[Engine::kControls] = {"PITCH",    "DROP",    "DROPTIME", "T DECAY",
                                                          "N FILTER", "N DECAY", "MIX",      "DRIVE"};
// The settings' pages: a param for each slot, or -1
constexpr int32_t kSettingParams[2][Engine::kSettingsAPage] = {
    {Drum::kWave, Drum::kToneAttack, Drum::kVibratoRate, Drum::kVibratoDepth, Drum::kFilterType, Drum::kFilterQ,
     Drum::kNoiseAttack, Drum::kClap},
    {Drum::kFine, Drum::kClick, Drum::kEqFreq, Drum::kEqGain, Drum::kNoiseWidth, Drum::kNoiseSlope, -1, Drum::kVolume},
};
// from kWave on, in the params' order
constexpr const char* kSettingNames[15] = {"WAVE",     "FINE",     "T ATTACK", "FLT TYPE", "FLT RES",
                                           "N ATTACK", "CLAP",     "VIB RATE", "VIB DPTH", "LEVEL",
                                           "CLICK",    "N SLOPE",  "EQ FREQ",  "EQ GAIN",  "N WIDTH"};
int32_t settingParam(int32_t page, int32_t slot) {
	return (page >= 0 && page < 2 && slot >= 0 && slot < Engine::kSettingsAPage) ? kSettingParams[page][slot] : -1;
}
bool isControl(int32_t control) {
	return control >= 0 && control < Engine::kControls;
}

constexpr uint8_t kMax[Drum::kParamCount] = {127, 127, 127, 127, 127, 127, 127, 127, 3,
                                             127, 127, 127, 127, 127, 4,   127, 127, 127, 127, 127, 127, 127, 127};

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

// The sine of a part of a turn, 0..1, by five terms of the series over a quarter turn: within 4 parts in a million.
inline float sinTurn(float turn) {
	float x = turn < 0.5f ? turn : turn - 1.0f;
	x = x > 0.25f ? 0.5f - x : (x < -0.25f ? -0.5f - x : x);
	const float t = 4.0f * x;
	const float tt = t * t;
	return t * (1.5707963f + tt * (-0.64596410f + tt * (0.079692626f + tt * (-0.0046817541f + tt * 0.00016044118f))));
}

// e^(-1 / (seconds * rate)): what an envelope is multiplied by a frame to fall by e in that time
float decayOf(float seconds) {
	return pow2(-1.442695f / (seconds * kRate));
}

// A soft limit to +-1 that never passes it
inline float soft(float x) {
	x = x < -3.0f ? -3.0f : (x > 3.0f ? 3.0f : x);
	const float xx = x * x;
	return x * (27.0f + xx) / (27.0f + 9.0f * xx);
}

// What a step of two at an edge must be given so that it is band-limited, over the frame each side of it (a
// two-point polyBLEP). `t` is the phase past the edge, `dt` the phase a frame.
inline float edge(float t, float dt) {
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
// And for a corner, where the slope changes by one a frame (a two-point polyBLAMP), in frames
inline float corner(float t, float dt) {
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

// One frame of the tone at phase `ph`, a frame being `dt` of a cycle. Every wave starts a hit at 0 going up, but
// the square, which starts at its top.
inline float toneOf(uint8_t wave, float ph, float dt) {
	switch (wave) {
	case 0:
		return sinTurn(ph);
	case 1: {
		float q = ph + 0.25f;
		q -= q >= 1.0f ? 1.0f : 0.0f;
		float h = q + 0.5f;
		h -= h >= 1.0f ? 1.0f : 0.0f;
		return 4.0f * (q < 0.5f ? q : 1.0f - q) - 1.0f + 8.0f * dt * (corner(q, dt) - corner(h, dt));
	}
	case 2: {
		float q = ph + 0.5f;
		q -= q >= 1.0f ? 1.0f : 0.0f;
		return 2.0f * q - 1.0f - edge(q, dt);
	}
	default: {
		float h = ph + 0.5f;
		h -= h >= 1.0f ? 1.0f : 0.0f;
		return (ph < 0.5f ? 1.0f : -1.0f) + edge(ph, dt) - edge(h, dt);
	}
	}
}

// seconds of a time pot: `base` at 0, `octaves` doublings over the pot
float timeOf(int32_t pot, float base, float octaves) {
	return base * pow2(static_cast<float>(pot) * (octaves / 127.0f));
}

// The noise filter's frequency and the EQ's: from note 28, 104 semitones over the pot
float noteHz(int32_t pot) {
	const float hz = kNote0Hz * pow2((28.0f + static_cast<float>(pot) * (104.0f / 127.0f)) * (1.0f / 12.0f));
	return hz > 0.45f * kRate ? 0.45f * kRate : hz;
}

// tan(pi f / rate): the sine over the cosine of half that turn
float tanOf(float hz) {
	const float half = hz * (0.5f / kRate);
	return sinTurn(half) / sinTurn(half + 0.25f);
}
} // namespace

int32_t Drum::paramMax(int32_t id) {
	return (id >= 0 && id < kParamCount) ? kMax[id] : 0;
}

// pitch drop drop-time tone-decay noise-filter noise-decay mix drive | wave fine tone-attack filter-type Q
// noise-attack clap vibrato-rate vibrato-depth volume click | noise-slope eq-freq eq-gain noise-width
const Drum::Preset Drum::kPreset[Drum::kPresets] = {
    // the clip's eight: a sine falling 30 semitones onto 49 Hz, with a click of noise
    {"KICK", {31, 60, 64, 71, 88, 19, 43, 20, 0, 64, 0, 102, 14, 0, 0, 0, 0, 96, 0, 0, 64, 64, 0}},
    // a triangle at 185 Hz under band-to-high noise
    {"SNARE", {54, 18, 46, 62, 96, 65, 76, 38, 1, 64, 0, 92, 14, 0, 0, 0, 0, 69, 0, 0, 64, 64, 0}},
    // highpassed noise, short
    {"CLOSED HAT", {114, 0, 62, 28, 112, 42, 127, 13, 3, 94, 0, 127, 32, 0, 0, 0, 0, 35, 0, 0, 64, 64, 0}},
    // the same, longer, with a 2 ms attack
    {"OPEN HAT", {114, 0, 62, 28, 110, 73, 127, 13, 3, 94, 0, 127, 39, 32, 0, 0, 0, 33, 0, 0, 64, 64, 0}},
    // bandpassed noise in four bursts and a tail
    {"CLAP", {55, 48, 62, 28, 72, 70, 127, 44, 0, 109, 0, 64, 47, 0, 3, 0, 0, 48, 0, 0, 64, 64, 0}},
    // a sine falling onto 98 Hz
    {"TOM", {43, 18, 72, 68, 65, 31, 28, 25, 0, 64, 0, 38, 24, 0, 0, 0, 0, 67, 0, 0, 64, 64, 0}},
    // a saw falling 52 semitones
    {"ZAP", {45, 104, 65, 66, 101, 28, 8, 51, 2, 64, 0, 127, 19, 0, 0, 0, 0, 40, 0, 0, 64, 64, 0}},
    // a square shaken at 823 Hz: partials no string has
    {"METAL", {74, 0, 62, 70, 107, 56, 28, 25, 3, 63, 0, 64, 85, 0, 0, 112, 95, 33, 0, 0, 64, 64, 0}},
    // and eight of the same family: lower and longer, hardly a click
    {"DEEP KICK", {28, 48, 70, 86, 76, 12, 15, 13, 0, 53, 0, 32, 14, 0, 0, 0, 0, 96, 0, 0, 64, 64, 0}},
    // a fast fall, noise and drive
    {"HARD KICK", {33, 80, 48, 66, 94, 24, 38, 64, 0, 64, 0, 114, 19, 0, 0, 0, 0, 86, 0, 0, 64, 64, 0}},
    // higher and shorter
    {"TIGHT SNARE", {57, 14, 38, 52, 101, 54, 79, 44, 1, 64, 0, 108, 19, 0, 0, 0, 0, 67, 0, 0, 64, 64, 0}},
    // a short square and a tick of noise
    {"RIM", {80, 0, 62, 31, 91, 24, 44, 38, 3, 36, 0, 64, 56, 0, 0, 0, 0, 48, 0, 0, 64, 64, 0}},
    {"LOW TOM", {38, 16, 75, 74, 60, 31, 25, 25, 0, 51, 0, 38, 24, 0, 0, 0, 0, 72, 0, 0, 64, 64, 0}},
    // noise that swells for 12 ms
    {"SHAKER", {55, 48, 62, 28, 107, 50, 127, 6, 0, 109, 0, 114, 24, 73, 0, 0, 0, 29, 0, 0, 64, 64, 0}},
    // a square at 540 Hz shaken at half that
    {"COWBELL", {73, 0, 62, 66, 87, 40, 13, 32, 3, 6, 0, 64, 73, 0, 0, 93, 50, 35, 0, 0, 64, 64, 0}},
    // a sine an octave down in 4 ms
    {"BLIP", {81, 24, 25, 47, 82, 68, 0, 13, 0, 64, 0, 64, 19, 0, 0, 0, 0, 38, 0, 0, 64, 64, 0}},
    // HARD KICK with a click in front
    {"CLICK KICK", {33, 80, 48, 66, 94, 24, 38, 64, 0, 64, 0, 114, 19, 0, 0, 0, 0, 86, 100, 0, 64, 64, 0}},
    // a driven triangle that drops 62 semitones onto A3 (220 Hz) in a few ms, the snap, and bright noise after it
    {"SNAP SNARE", {57, 124, 44, 30, 92, 52, 78, 92, 1, 64, 0, 104, 12, 0, 0, 0, 0, 39, 30, 0, 64, 64, 0}},
};

bool Drum::loadPreset(int32_t index) {
	if (index < 0 || index >= kPresets) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, kPreset[index].pots[id]);
	}
	return true;
}

// A param of the record, played bare: any live control on it is gone
void Drum::setRecord(int32_t id, int32_t value) {
	const int32_t max = kMax[id];
	record_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	play_[id] = record_[id];
	for (int32_t control = 0; control < kControls; control++) {
		if (kLiveControls[control] == id) {
			controlSet_[control] = false;
		}
	}
}

void Drum::setParam(int32_t id, int32_t value) {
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
}

ControlInfo Drum::controlInfo(int32_t control) const {
	return isControl(control) ? ControlInfo{kControlNames[control], false, 0} : ControlInfo{"", false, 0};
}

int32_t Drum::patchPosition(int32_t control) const {
	return isControl(control) ? curve::notTheMarker(curve::linearPosition(record_[kLiveControls[control]], 0, 127)) : 0;
}

// Why a param changes nothing at the next hit, the first reason that holds, or nullptr
const char* Drum::idleWhy(int32_t id) const {
	switch (id) {
	case kPitch:
	case kDrop:
	case kDropTime:
	case kToneDecay:
	case kWave:
	case kFine:
	case kToneAttack:
	case kVibratoRate:
	case kVibratoDepth:
		if (play_[kMix] == 127) {
			return "MIX NOISE"; // no tone to shape
		}
		if (id == kDropTime && play_[kDrop] == 0) {
			return "NO DROP";
		}
		return (id == kVibratoRate && play_[kVibratoDepth] == 0) ? "NO DEPTH" : nullptr;
	case kNoiseFilter:
	case kNoiseDecay:
	case kFilterType:
	case kFilterQ:
	case kNoiseAttack:
	case kClap:
	case kNoiseSlope:
	case kNoiseWidth:
		return play_[kMix] == 0 ? "MIX TONE" : nullptr;
	case kEqFreq:
		return play_[kEqGain] == 64 ? "NO GAIN" : nullptr;
	default:
		return nullptr;
	}
}

bool Drum::controlIdle(int32_t control) const {
	return isControl(control) && idleWhy(kLiveControls[control]) != nullptr;
}

const char* Drum::controlIdleWhy(int32_t control) const {
	const char* const why = isControl(control) ? idleWhy(kLiveControls[control]) : nullptr;
	return why != nullptr ? why : "";
}

const char* Drum::settingPageName(int32_t page) const {
	return page == 0 ? "SHAPE" : (page == 1 ? "TRIM" : "");
}

SettingInfo Drum::settingInfo(int32_t page, int32_t slot) const {
	const int32_t id = settingParam(page, slot);
	if (id < 0) {
		return {"", 0, -1, false};
	}
	const bool stepped = id == kWave || id == kClap;
	return {kSettingNames[id - kWave], kMax[id] + 1, (id == kFine || id == kFilterType || id == kEqGain) ? 64 : -1, stepped};
}

int32_t Drum::setting(int32_t page, int32_t slot) const {
	const int32_t id = settingParam(page, slot);
	return id < 0 ? 0 : record_[id];
}

void Drum::setSetting(int32_t page, int32_t slot, int32_t value) {
	const int32_t id = settingParam(page, slot);
	if (id >= 0) {
		setParam(id, value);
	}
}

const char* Drum::settingIdle(int32_t page, int32_t slot) const {
	const int32_t id = settingParam(page, slot);
	return id < 0 ? nullptr : idleWhy(id);
}

void Drum::settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	const int32_t id = settingParam(page, slot);
	if (id < 0) {
		return;
	}
	const long pot = value < 0 ? 0 : (value > kMax[id] ? kMax[id] : value);
	// 2^(cents / 1200) times `times`, rounded
	const auto raised = [](int64_t times, long cents) {
		const auto one = static_cast<int64_t>(curve::milliHzOfCents(0));
		return static_cast<long>((times * static_cast<int64_t>(curve::milliHzOfCents(static_cast<int32_t>(cents))) + one / 2) / one);
	};
	switch (id) {
	case kWave: {
		constexpr const char* kWaves[4] = {"SINE", "TRI", "SAW", "SQUARE"};
		text::print(text, kWaves[pot]);
		break;
	}
	case kToneAttack:
	case kNoiseAttack: // 0.5 ms and eight octaves of it over the pot
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else if (const long hundredths = raised(50, pot * 9600 / 127); hundredths < 995) {
			text::print(text, "%ld.%ld ms", (hundredths + 5) / 100, (hundredths + 5) / 10 % 10);
		}
		else {
			text::print(text, "%ld ms", (hundredths + 50) / 100);
		}
		break;
	case kVibratoRate: // 0.99085 Hz and eleven octaves
		if (const long hundredths = (raised(99085, pot * 13200 / 127) + 500) / 1000; hundredths < 995) {
			text::print(text, "%ld.%ld Hz", (hundredths + 5) / 100, (hundredths + 5) / 10 % 10);
		}
		else {
			text::hz(text, (hundredths + 50) / 100);
		}
		break;
	case kVibratoDepth:
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else {
			text::print(text, "%ld.%ld st", pot / 10, pot % 10);
		}
		break;
	case kFilterType: { // as the hit mixes them: the pot over 63.5 is how far from lowpass, 1 the bandpass, 2 highpass
		if (pot == 0 || pot == 64 || pot == 127) {
			text::print(text, pot == 0 ? "LOW" : (pot == 64 ? "BAND" : "HIGH"));
			break;
		}
		const long part = pot < 64 ? (pot * 200 + 63) / 127 : ((2 * pot - 127) * 100 + 63) / 127;
		const long upper = part < 1 ? 1 : (part > 99 ? 99 : part);
		text::print(text, pot < 64 ? "LOW:%ld BAND:%ld" : "BAND:%ld HIGH:%ld", 100 - upper, upper);
		break;
	}
	case kFilterQ: { // 0.5 and four and a half octaves
		const long tenths = raised(5, pot * 5400 / 127);
		text::print(text, "%ld.%ld Q", tenths / 10, tenths % 10);
		break;
	}
	case kClap:
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else {
			text::print(text, pot == 1 ? "%ld BURST" : "%ld BURSTS", pot);
		}
		break;
	case kFine: {
		const long cents = (pot - 64) * 50 / 64;
		text::print(text, cents > 0 ? "+%ld ct" : "%ld ct", cents);
		break;
	}
	case kClick:
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else {
			text::print(text, "%ld %%", std::max(1L, (pot * 100L + 63) / 127));
		}
		break;
	case kNoiseSlope:
	case kNoiseWidth:
		if (pot == 0 || (pot == 127 && id == kNoiseSlope)) {
			text::print(text, id == kNoiseWidth ? "MONO" : (pot == 0 ? "CURVE" : "LINE"));
		}
		else {
			text::print(text, "%ld %%", std::max(1L, (pot * 100L + 63) / 127));
		}
		break;
	case kEqFreq: // as the noise filter's
		text::hz(text, static_cast<long>((curve::milliHzOfCents(2800 + static_cast<int32_t>(pot) * 10400 / 127) + 500) / 1000));
		break;
	case kEqGain: { // tenths of a dB up to 10, 63 steps each way; 0 is one below the lowest and plays as it
		const long steps = std::max(-63L, pot - 64);
		const long tenths = (std::labs(steps) * 150 + 31) / 63;
		if (steps == 0) {
			text::print(text, "0 dB");
		}
		else if (tenths < 100) {
			text::print(text, steps < 0 ? "-%ld.%ld dB" : "+%ld.%ld dB", tenths / 10, tenths % 10);
		}
		else { // a tenth more is wider than a column
			text::print(text, steps < 0 ? "-%ld dB" : "+%ld dB", (tenths + 5) / 10);
		}
		break;
	}
	default:
		text::print(text, "%ld", pot);
		break;
	}
}

void Drum::setControl(int32_t control, int32_t position) {
	if (!isControl(control)) {
		return;
	}
	controlSet_[control] = true;
	play_[kLiveControls[control]] = static_cast<uint8_t>(curve::linear(position, 0, 127));
}

void Drum::controlText(int32_t control, int32_t position, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	if (!isControl(control)) {
		return;
	}
	const int32_t pot = curve::linear(position, 0, 127);
	const auto timesTenth = [](int32_t tenthMs, int32_t cents) { // tenths of a ms times 2^(cents / 1200), in ms
		return static_cast<int32_t>((tenthMs * curve::milliHzOfCents(cents) / curve::milliHzOfCents(0) + 5) / 10);
	};
	switch (kLiveControls[control]) {
	case kPitch: // the pot is the note; the fine tuning is the record's
		text::hz(text, static_cast<long>(
		                   (curve::milliHzOfCents(pot * 100 + (play_[kFine] - 64) * 50 / 64) + 500) / 1000));
		break;
	case kDrop:
		text::print(text, "%ld.%ld st", pot / 2, (pot % 2) * 5L);
		break;
	case kDropTime: // 1 ms to 1 s
		text::ms(text, std::max(1, timesTenth(10, pot * 12000 / 127)));
		break;
	case kToneDecay:
	case kNoiseDecay: // 2 ms to 2.9 s
		text::ms(text, timesTenth(20, pot * 12600 / 127));
		break;
	case kNoiseFilter: // note 28 and 104 semitones over the pot
		text::hz(text, static_cast<long>((curve::milliHzOfCents(2800 + pot * 10400 / 127) + 500) / 1000));
		break;
	case kMix:
		if (pot == 0) {
			text::print(text, "TONE");
		}
		else if (pot == 127) {
			text::print(text, "NOISE");
		}
		else {
			text::print(text, "%ld %% N", (pot * 100L + 63) / 127);
		}
		break;
	default:
		text::print(text, "%ld %%", (pot * 100L + 63) / 127);
		break;
	}
}

Drum::Drum() {
	loadPreset(0);
}

// The noise's decay with a slope: (e^(-k t) - e^-k) / (1 - e^-k), t from 0 to 1 at its end. A large k is the plain
// exponential, k = 0 a straight line. It lasts as long as makes the area under it that of the exponential, so a turn
// moves the loudness by no more than 1.3 dB: the straight one is over after twice the decay's time. A frame multiplies
// the envelope by a factor a little nearer to 1 than the exponential's and takes off a constant.
void Drum::setSlope(float seconds, int32_t pot) {
	const float s = static_cast<float>(pot) * (1.0f / 127.0f);
	const float k = 3.0f * (1.0f - s) / s;
	const float ek = pow2(-1.442695f * k);
	// the area, and k / (e^k - 1); for a small k by their series, as the differences would lose all their digits
	const float area = k < 1.0f ? 0.5f - k * (0.083333333f - k * k * 0.0013888889f) : 1.0f / k - ek / (1.0f - ek);
	const float rest = k < 1.0f ? 1.0f - k * area : k * ek / (1.0f - ek);
	const float frame = area / (seconds * kRate); // a frame's part of the whole
	const float q = k * frame;
	noiseDown_ = pow2(-1.442695f * q);
	noiseFall_ = frame * rest * (1.0f - q * (0.5f - q * 0.16666667f));
}

// A hit: everything the params decide is worked out here, once, and the voice starts over.
void Drum::noteOn(int32_t note, int32_t velocity) {
	if (note < 0 || note > 127 || velocity < 1 || velocity > 127) {
		return;
	}
	const uint8_t* p = play_;
	const float v = static_cast<float>(velocity) * (1.0f / 127.0f);
	const float little = 0.85f + 0.15f * v; // what velocity does to the drop and the drive
	const float mix = static_cast<float>(p[kMix]) * (1.0f / 127.0f);

	// the tone
	wave_ = p[kWave];
	const float semis = static_cast<float>(p[kPitch]) + (static_cast<float>(p[kFine]) - 64.0f) * (0.5f / 64.0f)
	                    + static_cast<float>(note - 60);
	float landing = kNote0Hz * pow2(semis * (1.0f / 12.0f)) * (1.0f / kRate);
	landing_ = landing > 0.45f ? 0.45f : landing;
	drop_ = static_cast<float>(p[kDrop]) * 0.5f * little * (1.0f / 12.0f);
	const float dropTime = timeOf(p[kDropTime], 0.001f, 10.0f);
	dropFrame_ = decayOf(dropTime);
	dropChunk_ = pow2(-1.442695f * static_cast<float>(kChunk) / (dropTime * kRate));
	phase_ = 0.0f;
	inc_ = landing_ * pow2(drop_);
	inc_ = inc_ > 0.45f ? 0.45f : inc_;
	incStep_ = 0.0f;
	untilChunk_ = 0;
	toneRising_ = p[kToneAttack] != 0;
	toneEnv_ = toneRising_ ? 0.0f : 1.0f;
	toneUp_ = toneRising_ ? 1.0f / (timeOf(p[kToneAttack], 0.0005f, 8.0f) * kRate) : 1.0f;
	toneDown_ = decayOf(timeOf(p[kToneDecay], 0.002f, 10.5f));
	toneLevel_ = 1.0f - mix;
	vibrato_ = p[kVibratoDepth] != 0;
	vibPhase_ = 0.0f;
	vibInc_ = 0.99085f * pow2(static_cast<float>(p[kVibratoRate]) * (11.0f / 127.0f)) * (1.0f / kRate);
	vibDepth_ = static_cast<float>(p[kVibratoDepth]) * (0.1f / 12.0f);

	// the noise
	const float g = tanOf(noteHz(p[kNoiseFilter]));
	k_ = 1.0f / (0.5f * pow2(static_cast<float>(p[kFilterQ]) * (4.5f / 127.0f)));
	a1_ = 1.0f / (1.0f + g * (g + k_));
	a2_ = g * a1_;
	a3_ = g * a2_;
	ic1_ = 0.0f;
	ic2_ = 0.0f;
	float morph = static_cast<float>(p[kFilterType]) * (1.0f / 63.5f);
	morph = morph > 2.0f ? 2.0f : morph;
	low_ = morph < 1.0f ? 1.0f - morph : 0.0f;
	band_ = morph < 1.0f ? morph : 2.0f - morph;
	high_ = morph > 1.0f ? morph - 1.0f : 0.0f;
	noiseRising_ = p[kNoiseAttack] != 0;
	noiseEnv_ = noiseRising_ ? 0.0f : 1.0f;
	noiseUp_ = noiseRising_ ? 1.0f / (timeOf(p[kNoiseAttack], 0.0005f, 8.0f) * kRate) : 1.0f;
	noiseDown_ = decayOf(timeOf(p[kNoiseDecay], 0.002f, 10.5f));
	noiseFall_ = 0.0f;
	const bool noise = p[kMix] != 0;
	const bool slope = noise && p[kNoiseSlope] != 0;
	if (slope) {
		setSlope(timeOf(p[kNoiseDecay], 0.002f, 10.5f), p[kNoiseSlope]);
	}
	wide_ = noise && p[kNoiseWidth] != 0;
	if (wide_) { // left is the first noise and the second, right the first less the second
		const float eighth = static_cast<float>(p[kNoiseWidth]) * (0.125f / 127.0f);
		middle_ = sinTurn(0.25f + eighth);
		side_ = sinTurn(eighth);
		side1_ = 0.0f;
		side2_ = 0.0f;
	}
	burstDown_ = decayOf(kBurstTime);
	bursts_ = p[kClap];
	untilBurst_ = kBurstGap;
	noiseLevel_ = mix;

	// the click: louder and brighter with the pot, from 2.5 kHz to 6 kHz at the hit
	clickLeft_ = p[kClick] != 0 ? kClickFrames : 0;
	clickPhase_ = 0.0f;
	clickLevel_ = static_cast<float>(p[kClick]) * (1.0f / 127.0f);
	clickHigh_ = 2500.0f + 3500.0f * clickLevel_;

	// both
	driveIn_ = pow2(static_cast<float>(p[kDrive]) * (4.5f / 127.0f) * little);
	gain_ = static_cast<float>(p[kVolume]) * (1.0f / 96.0f) * v * std::sqrt(v) / soft(driveIn_) * kOutputScale;
	eq_ = p[kEqGain] != 64;
	if (eq_) { // a bell with a Q of 1; `up` is the root of its gain
		const float up = pow2(static_cast<float>(std::max(-63, p[kEqGain] - 64)) * (15.0f / 63.0f / 12.041200f));
		const float eqG = tanOf(noteHz(p[kEqFreq]));
		const float k = 1.0f / up;
		eq1_ = 1.0f / (1.0f + eqG * (eqG + k));
		eq2_ = eqG * eq1_;
		eq3_ = eqG * eq2_;
		eqBand_ = k * (up * up - 1.0f);
		std::memset(eqState_, 0, sizeof eqState_);
	}
	more_ = slope || wide_ || eq_;
	clickLevel_ *= soft(driveIn_); // what a full tone comes to before the make-up, so the click is as loud at any drive
	on_ = true;
}

// A choke: what sounds dies away within a few milliseconds, without a click
void Drum::choke() {
	if (on_) {
		const float quick = decayOf(0.003f);
		toneDown_ = std::min(toneDown_, quick);
		noiseDown_ = std::min(noiseDown_, quick);
		toneRising_ = false;
		noiseRising_ = false;
		bursts_ = 0;
	}
}

void Drum::allSoundOff() {
	on_ = false;
}

// The pitch for the next kChunk frames: where the fall is now, and a ramp to where it is by their end
void Drum::chunk() {
	untilChunk_ = kChunk;
	drop_ *= dropChunk_;
	float next = landing_ * pow2(drop_);
	next = next > 0.45f ? 0.45f : next;
	incStep_ = (next - inc_) * (1.0f / kChunk);
}

// Whether the peak still sounds of its own after the drum: a low one rings for some hundredths of a second
bool Drum::eqRings() const {
	float most = 0.0f;
	for (const auto& state : eqState_) {
		most = std::max({most, std::fabs(state[0]), std::fabs(state[1])});
	}
	return most > kSilent;
}

// A frame of the peak: the signal, and its band by the gain
inline float Drum::eq(float x, float* state) {
	const float v3 = x - state[1];
	const float v1 = eq1_ * state[0] + eq2_ * v3;
	const float v2 = state[1] + eq2_ * state[0] + eq3_ * v3;
	state[0] = 2.0f * v1 - state[0];
	state[1] = 2.0f * v2 - state[1];
	return x + eqBand_ * v1;
}

// Up to `frames` frames within one chunk; returns how many it rendered, fewer when the voice ended. A loop for each
// kind of sound, so that a hat does no tone's work and a kick's loop has no noise filter in it. More is a slope, a width
// or an EQ peak: a sound with none of them runs the loops without.
template <bool Tone, bool Noise, bool Vibrato, bool Click, bool More>
size_t Drum::run(int32_t* stereo, size_t frames) {
	for (size_t i = 0; i < frames; i++) {
		float x = 0.0f;
		float other = 0.0f; // what the left has more than the middle, and the right less
		if (Tone) {
			float dt = inc_;
			if (Vibrato) { // every frame: the fall, and the shake on top of it, in octaves
				dt = landing_ * pow2(drop_ + vibDepth_ * sinTurn(vibPhase_));
				dt = dt > 0.45f ? 0.45f : dt;
				drop_ *= dropFrame_;
				vibPhase_ += vibInc_;
				vibPhase_ -= vibPhase_ >= 1.0f ? 1.0f : 0.0f;
			}
			else {
				inc_ = dt + incStep_;
			}
			const float tone = toneOf(wave_, phase_, dt);
			phase_ += dt;
			phase_ -= phase_ >= 1.0f ? 1.0f : 0.0f;
			if (toneRising_) {
				toneEnv_ += toneUp_;
				if (toneEnv_ >= 1.0f) {
					toneEnv_ = 1.0f;
					toneRising_ = false;
				}
			}
			else {
				toneEnv_ *= toneDown_;
				if (More) { // or a driven tone would keep the EQ sounding, and the voice with it
					toneEnv_ = toneEnv_ < kSilent ? 0.0f : toneEnv_;
				}
			}
			x = toneLevel_ * tone * toneEnv_;
		}
		if (Noise) {
			seed_ = seed_ * 1664525u + 1013904223u;
			const float white = static_cast<float>(static_cast<int32_t>(seed_)) * (1.0f / 2147483648.0f);
			const float v3 = white - ic2_;
			const float v1 = a1_ * ic1_ + a2_ * v3;
			const float v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
			ic1_ = 2.0f * v1 - ic1_;
			ic2_ = 2.0f * v2 - ic2_;
			const float noise = low_ * v2 + band_ * v1 + high_ * (white - k_ * v1 - v2);
			if (bursts_ > 0) { // a clap's quick bursts: each a short decay, then the next starts at the top
				noiseEnv_ *= burstDown_;
				if (--untilBurst_ <= 0) {
					untilBurst_ = kBurstGap;
					bursts_--;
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
				noiseEnv_ *= noiseDown_;
				if (More) {
					noiseEnv_ -= noiseFall_;
					noiseEnv_ = noiseEnv_ < kSilent ? 0.0f : noiseEnv_; // it would go on below nothing
				}
			}
			if (More && wide_) {
				sideSeed_ = sideSeed_ * 1664525u + 1013904223u;
				const float white2 = static_cast<float>(static_cast<int32_t>(sideSeed_)) * (1.0f / 2147483648.0f);
				const float w3 = white2 - side2_;
				const float w1 = a1_ * side1_ + a2_ * w3;
				const float w2 = side2_ + a2_ * side1_ + a3_ * w3;
				side1_ = 2.0f * w1 - side1_;
				side2_ = 2.0f * w2 - side2_;
				const float level = noiseLevel_ * noiseEnv_;
				other = level * side_ * (low_ * w2 + band_ * w1 + high_ * (white2 - k_ * w1 - w2));
				x += level * middle_ * noise;
			}
			else {
				x += noiseLevel_ * noise * noiseEnv_;
			}
		}
		const bool wide = More && Noise && wide_;
		float y = soft((wide ? x + other : x) * driveIn_);
		float right = wide ? soft((x - other) * driveIn_) : 0.0f;
		if (Click) { // past the limit, which in a driven kick is full and would swallow it
			const float left = static_cast<float>(clickLeft_) * (1.0f / kClickFrames); // 1 at the hit, 0 at its end
			const float click = clickLevel_ * left * left * sinTurn(clickPhase_);
			y += click;
			right += click;
			clickPhase_ += (kClickLow + (clickHigh_ - kClickLow) * left * left) * (1.0f / kRate);
			clickPhase_ -= clickPhase_ >= 1.0f ? 1.0f : 0.0f;
			clickLeft_--;
		}
		if (More && eq_) {
			y = eq(y, eqState_[0]);
			right = wide ? eq(right, eqState_[1]) : 0.0f;
		}
		const auto sample = static_cast<int32_t>(y * gain_);
		stereo[2 * i] += sample;
		stereo[2 * i + 1] += wide ? static_cast<int32_t>(right * gain_) : sample;
		const bool toneOver = !Tone || (toneEnv_ < kSilent && !toneRising_);
		const bool noiseOver = !Noise || (noiseEnv_ < kSilent && !noiseRising_ && bursts_ == 0);
		if (toneOver && noiseOver && (!Click || clickLeft_ == 0) && !(More && eq_ && eqRings())) {
			on_ = false;
			return i + 1;
		}
	}
	return frames;
}

// The loop for this hit's parts
template <bool Click, bool More>
size_t Drum::runParts(int32_t* stereo, size_t frames) {
	const bool tone = toneLevel_ > 0.0f;
	const bool noise = noiseLevel_ > 0.0f;
	if (tone && noise) {
		return vibrato_ ? run<true, true, true, Click, More>(stereo, frames) : run<true, true, false, Click, More>(stereo, frames);
	}
	if (tone) {
		return vibrato_ ? run<true, false, true, Click, More>(stereo, frames) : run<true, false, false, Click, More>(stereo, frames);
	}
	return run<false, true, false, Click, More>(stereo, frames);
}

void Drum::renderAdd(int32_t* stereo, size_t frames) {
	size_t at = 0;
	while (on_ && at < frames) {
		if (untilChunk_ == 0) {
			chunk();
		}
		const size_t want = std::min(frames - at, static_cast<size_t>(untilChunk_));
		int32_t* to = stereo + 2 * at;
		// a click ends with a chunk, so a run never goes past its end
		const size_t done = clickLeft_ > 0 ? (more_ ? runParts<true, true>(to, want) : runParts<true, false>(to, want))
		                                   : (more_ ? runParts<false, true>(to, want) : runParts<false, false>(to, want));
		untilChunk_ -= static_cast<int32_t>(done);
		at += done;
	}
}

size_t Drum::save(std::span<uint8_t> record) const {
	// How many params hold all that isn't plain. EQ FREQ counts even without a gain, when it isn't heard: a value that was
	// set comes back after saving (../README.md, "Numbers for a host").
	int32_t used = kParamCount;
	while (used > kVersionParams[0] && record_[used - 1] == plainValue(used - 1)) {
		used--;
	}
	int32_t version = 1;
	while (kVersionParams[version - 1] < used) {
		version++;
	}
	const auto params = static_cast<size_t>(kVersionParams[version - 1]);
	if (record.size() < 5 + params) {
		return 0;
	}
	std::memcpy(record.data(), kMagic, 4);
	record[4] = static_cast<uint8_t>(version);
	std::memcpy(record.data() + 5, record_, params);
	return 5 + params;
}

bool Drum::load(std::span<const uint8_t> record) {
	if (record.size() < 5 || std::memcmp(record.data(), kMagic, 4) != 0 || record[4] < 1
	    || record[4] > std::size(kVersionParams)) {
		return false;
	}
	const int32_t params = kVersionParams[record[4] - 1];
	if (record.size() != 5 + static_cast<size_t>(params)) {
		return false;
	}
	for (int32_t id = 0; id < params; id++) {
		if (record[5 + static_cast<size_t>(id)] > kMax[id]) {
			return false;
		}
	}
	allSoundOff();
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, id < params ? record[5 + static_cast<size_t>(id)] : plainValue(id));
	}
	return true;
}

} // namespace hosted
