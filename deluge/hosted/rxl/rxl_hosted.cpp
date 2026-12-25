/* SPDX-License-Identifier: GPL-3.0-only */
// Copyright (C) 2012-2026 Erica Synths: the voices of the LXR-02 firmware (LICENSE and NOTICE.md in this folder).
// Modified for DeluQ, 2026-12-25: rewritten in C++ as one hosted engine, PIN.md says from what and what was changed.
#include "rxl_hosted.h"

#include "../control_curves.h"
#include "../control_text.h"

#include <algorithm>
#include <cstring>

namespace hosted {
namespace {
constexpr float kRate = 44100.0f;
constexpr float kOutputScale = 33554432.0f; // 1.0 to the Sound's Q31, as DRUM has it
constexpr uint8_t kMagic[3] = {'R', 'X', 'L'};
constexpr uint8_t kRecordVersion = 1;
constexpr float kNote0Hz = 8.1757989f;
constexpr float kBlockSeconds = static_cast<float>(Rxl::kBlock) / kRate;
constexpr float kTop = 0.499f * kRate; // no oscillator goes past this
constexpr int32_t kRows = 7;           // a table an octave: to 440 Hz, to 880, and on up
constexpr int32_t kTableSize = 1024;
constexpr int32_t kClickFrames = 2205; // 50 ms

constexpr uint8_t kMax[Rxl::kParamCount] = {127, 127, 127, 127, 127, 127, 127, 127, 127, 3,   4,   4,   4,
                                            1,   127, 127, 127, 6,   127, 127, 4,   127, 7,   127, 127, 127};

// The settings' pages: a param for each slot, or -1
constexpr int32_t kSettingParams[3][Engine::kSettingsAPage] = {
    {Rxl::kDrive, Rxl::kType, Rxl::kWave, Rxl::kWave2, Rxl::kWave3, Rxl::kMixed, Rxl::kAttack, Rxl::kSlope},
    {Rxl::kSweepSlope, Rxl::kFilterType, Rxl::kResonance, Rxl::kFilterDrive, Rxl::kClickType, Rxl::kClickPitch,
     Rxl::kRepeat, Rxl::kRepeatTime},
    {Rxl::kFine, -1, -1, -1, -1, -1, -1, Rxl::kLevel},
};
// from kDrive on, in the params' order
constexpr const char* kSettingNames[Rxl::kParamCount - Rxl::kDrive] = {
    "DRIVE",   "TYPE",    "WAVE",    "WAVE 2",   "WAVE 3",   "FM/MIX", "ATTACK",   "SLOPE", "SWP SLOP",
    "FLT TYPE", "FLT RES", "FLT DRV", "CLK TYPE", "CLK PIT", "REPEAT", "REP TIME", "FINE",  "LEVEL"};
int32_t settingParam(int32_t page, int32_t slot) {
	return (page >= 0 && page < 3 && slot >= 0 && slot < Engine::kSettingsAPage) ? kSettingParams[page][slot] : -1;
}
bool isControl(int32_t control) { // the live controls are the first eight params, in order
	return control >= 0 && control < Engine::kControls;
}
constexpr bool isMetal(int32_t type) {
	return type >= Rxl::kCymbal;
}

// 2^x and the sine from multiplies and adds alone, so every build gives the same bits (as in ../drum)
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
// The sine of a turn from -0.5 to 0.5
inline float sinTurn(float turn) {
	const float x = turn > 0.25f ? 0.5f - turn : (turn < -0.25f ? -0.5f - turn : turn);
	const float t = 4.0f * x;
	const float tt = t * t;
	return t * (1.5707963f + tt * (-0.64596410f + tt * (0.079692626f + tt * (-0.0046817541f + tt * 0.00016044118f))));
}
// The sine wave at a phase: as the firmware's table has it, at its lowest at 0 and rising through 0 a quarter on
inline float sineAt(uint32_t phase) {
	return sinTurn(static_cast<float>(static_cast<int32_t>(phase - 0x40000000u)) * (1.0f / 4294967296.0f));
}
inline float absolute(float x) {
	return x < 0.0f ? -x : x;
}
inline float clip1(float x) {
	return x < -1.0f ? -1.0f : (x > 1.0f ? 1.0f : x);
}
// seconds of a time pot: `base` at 0, `octaves` doublings over the pot
float timeOf(int32_t pot, float base, float octaves) {
	return base * pow2(static_cast<float>(pot) * (octaves / 127.0f));
}
float noteHz(float note) {
	return std::min(kNote0Hz * pow2(note * (1.0f / 12.0f)), kTop);
}

// An envelope's straight line bent: `bend` over -1 falls fast and trails, 0 is straight, over 0 holds
inline float bent(float v, float bend) {
	return (1.0f + bend) * v / (1.0f + bend * v);
}
float bendOf(int32_t pot) {
	const float amount = static_cast<float>(pot - 64) * (0.98f / 64.0f);
	return 2.0f * amount / (1.0f - amount);
}

// The firmware's shapers
inline float softClip(float in) {
	const float a = 0.25f * in * in;
	return in * ((a + 105.0f) * a + 945.0f) / ((15.0f * a + 420.0f) * a + 945.0f);
}
inline float tanhLike(float v) {
	return v < -1.95f ? -1.0f : (v > 1.95f ? 1.0f : 4.15f * v / (4.29f + v * v));
}
float tanLike(float x) {
	const float xx = x * x;
	return (xx - 15.0f) * x / (6.0f * xx - 15.0f);
}
inline float nextNoise(uint32_t& seed) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return static_cast<float>(static_cast<int16_t>(seed & 0xFFFFu)) * (1.0f / 32768.0f);
}
} // namespace

// The three waves that need tables, each an octave a table with the harmonics that fit it, tapered so that the edges
// don't ring; and three short sounds for the click. All computed here: the firmware's own click samples are not used.
struct Rxl::Waves {
	int16_t wave[3][kRows][kTableSize + 1]; // triangle, saw, square
	float click[3][kClickFrames];           // tick, knock, stick

	Waves() {
		float sine[kTableSize];
		for (int32_t i = 0; i < kTableSize; i++) {
			sine[i] = sinTurn(static_cast<float>(i < kTableSize / 2 ? i : i - kTableSize) * (1.0f / kTableSize));
		}
		for (int32_t row = 0; row < kRows; row++) {
			const int32_t harmonics = 84 >> row; // to 22 kHz from 262 Hz, an octave up each row
			for (int32_t which = 0; which < 3; which++) {
				float sum[kTableSize] = {};
				// where the taper reaches nothing: the saw's at its last harmonic, the other two's a little on
				const float end = static_cast<float>(harmonics) * (which == 1 ? 1.0f : 1.12f);
				for (int32_t h = 1; h <= harmonics; h += which == 1 ? 1 : 2) {
					const float c = sinTurn(0.25f - 0.25f * std::min(1.0f, static_cast<float>(h - 1) / end));
					const float level = c * c / static_cast<float>(which == 0 ? h * h : h);
					for (int32_t i = 0; i < kTableSize; i++) { // the triangle is a sum of cosines, lowest at 0
						sum[i] += level * sine[(h * i + (which == 0 ? 3 * kTableSize / 4 : 0)) & (kTableSize - 1)];
					}
				}
				float top = 0.0f;
				for (float v : sum) {
					top = std::max(top, absolute(v));
				}
				for (int32_t i = 0; i <= kTableSize; i++) {
					const float v = sum[i & (kTableSize - 1)] / top * 32767.0f;
					wave[which][row][i] = static_cast<int16_t>(v + (v < 0.0f ? -0.5f : 0.5f));
				}
			}
		}
		uint32_t seed = 0x1234567u;
		float low = 0.0f;
		const auto ring = [](int32_t i, float hz) {
			const float turns = static_cast<float>(i) * (hz / kRate);
			return sinTurn(turns - static_cast<float>(static_cast<int32_t>(turns + 0.5f)));
		};
		const auto fall = [](int32_t i, float seconds) {
			return pow2(-1.442695f * static_cast<float>(i) / (seconds * kRate));
		};
		for (int32_t i = 0; i < kClickFrames; i++) {
			const float n = nextNoise(seed);
			low += 0.5f * (n - low);
			click[0][i] = 0.9f * (n - 0.5f * low) * fall(i, 0.0011f);
			click[1][i] = 0.6f * ring(i, 830.0f) * fall(i, 0.006f) + 0.35f * ring(i, 2170.0f) * fall(i, 0.003f);
			click[2][i] = (0.5f * ring(i, 1720.0f) + 0.3f * ring(i, 4130.0f)) * fall(i, 0.0035f)
			              + 0.3f * n * fall(i, 0.0012f);
		}
	}
};

int32_t Rxl::paramMax(int32_t id) {
	return (id >= 0 && id < kParamCount) ? kMax[id] : 0;
}

// pitch sweep sweep-time decay cutoff color amount click | drive type wave wave2 wave3 mixed attack slope |
// sweep-slope filter-type resonance filter-drive click-type click-pitch repeat repeat-time | fine level
const Rxl::Preset Rxl::kPreset[Rxl::kPresets] = {
    // the clip's ten: a sine falling onto 46 Hz, with a tick
    {"KICK", {30, 46, 79, 76, 122, 55, 0, 127, 38, 0, 0, 0, 0, 0, 0, 57, 10, 5, 0, 46, 2, 40, 0, 37, 52, 71}},
    // a triangle an octave down in 50 ms, under peaked noise
    {"SNARE", {53, 22, 53, 67, 86, 127, 79, 64, 38, 1, 1, 0, 0, 0, 0, 24, 12, 4, 38, 53, 4, 64, 0, 37, 107, 60}},
    // a square bent by two squares, highpassed
    {"CLOSED HAT", {103, 86, 110, 44, 111, 70, 52, 15, 0, 3, 3, 3, 3, 0, 0, 25, 12, 1, 33, 64, 2, 86, 0, 37, 60, 44}},
    {"OPEN HAT", {103, 86, 110, 80, 112, 70, 53, 15, 0, 3, 3, 3, 3, 0, 0, 35, 12, 1, 32, 64, 2, 86, 0, 37, 60, 32}},
    // a sine bent by a sine a fifth and a bit up
    {"FM TOM", {42, 22, 93, 76, 106, 50, 108, 25, 19, 0, 0, 0, 0, 0, 0, 41, 36, 0, 0, 51, 3, 64, 0, 37, 52, 60}},
    // two squares side by side
    {"COWBELL", {73, 0, 53, 72, 76, 80, 64, 0, 44, 0, 3, 3, 0, 1, 0, 13, 12, 2, 44, 57, 0, 64, 0, 37, 75, 48}},
    {"WOOD", {82, 8, 41, 41, 101, 90, 70, 57, 0, 0, 0, 0, 0, 0, 0, 18, 12, 6, 0, 38, 3, 76, 0, 37, 82, 69}},
    {"RIM", {93, 0, 53, 31, 49, 70, 51, 95, 38, 0, 1, 0, 0, 1, 0, 25, 12, 1, 0, 64, 4, 70, 0, 37, 13, 63}},
    // a sine bent by two squares, long
    {"RIDE", {112, 80, 98, 102, 98, 64, 38, 38, 0, 2, 0, 3, 3, 0, 0, 17, 12, 1, 13, 51, 4, 91, 0, 37, 45, 23}},
    // a saw falling 57 semitones
    {"ZAP", {42, 114, 84, 66, 102, 62, 32, 0, 25, 0, 2, 0, 0, 0, 0, 51, 15, 0, 64, 51, 0, 64, 0, 37, 123, 35}},
    // and six more: a low sine that holds, hardly a click
    {"SUB KICK", {28, 32, 84, 82, 110, 55, 0, 30, 22, 0, 0, 0, 0, 0, 0, 74, 8, 5, 0, 44, 1, 64, 0, 37, 64, 72}},
    // driven, with the pitch's own snap
    {"HARD SNARE", {57, 34, 48, 62, 90, 127, 72, 80, 76, 1, 3, 0, 0, 0, 0, 30, 10, 4, 50, 70, 0, 50, 0, 37, 64, 42}},
    // noise and a square bending a square, long
    {"CRASH", {100, 118, 91, 108, 92, 80, 44, 60, 10, 2, 3, 4, 3, 0, 0, 20, 12, 1, 10, 56, 2, 60, 0, 37, 64, 26}},
    // two sines at a bell's ratio
    {"BELL", {84, 0, 122, 96, 110, 101, 74, 10, 0, 0, 0, 0, 0, 0, 0, 14, 40, 6, 0, 40, 4, 90, 0, 37, 64, 40}},
    // four quick hats and a tail
    {"ROLL", {105, 91, 112, 52, 112, 60, 60, 20, 0, 3, 3, 3, 3, 0, 0, 24, 12, 1, 28, 60, 2, 96, 3, 60, 64, 44}},
    // deep FM that comes down with the pitch
    {"GROWL", {40, 70, 90, 74, 100, 57, 122, 40, 40, 0, 0, 2, 0, 0, 0, 50, 30, 0, 40, 60, 1, 64, 0, 37, 64, 44}},
};

bool Rxl::loadPreset(int32_t index) {
	if (index < 0 || index >= kPresets) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, kPreset[index].pots[id]);
	}
	return true;
}

// A param of the record, played bare: a live control on it is gone
void Rxl::setRecord(int32_t id, int32_t value) {
	const int32_t max = kMax[id];
	record_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	play_[id] = record_[id];
	if (isControl(id)) {
		controlSet_[id] = false;
	}
}

void Rxl::setParam(int32_t id, int32_t value) {
	if (id < 0 || id >= kParamCount) {
		return;
	}
	const int32_t max = kMax[id];
	record_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	if (!isControl(id) || !controlSet_[id]) { // else the live control goes on playing its own value
		play_[id] = record_[id];
	}
}

ControlInfo Rxl::controlInfo(int32_t control) const {
	constexpr const char* kNames[4][kControls] = {
	    {"PITCH", "SWEEP", "SWP TIME", "DECAY", "FILTER", "FM PITCH", "FM", "CLICK"},
	    {"PITCH", "SWEEP", "SWP TIME", "DECAY", "FILTER", "PITCH 2", "MIX", "CLICK"},
	    {"PITCH", "SWEEP", "SWP TIME", "DECAY", "FILTER", "N PITCH", "MIX", "CLICK"},
	    {"PITCH", "PITCH 2", "PITCH 3", "DECAY", "FILTER", "FM 3", "FM 2", "CLICK"},
	};
	if (!isControl(control)) {
		return {"", false, 0};
	}
	const int32_t type = play_[kType];
	const int32_t names = isMetal(type) ? 3 : (type == kSnare ? 2 : (play_[kMixed] != 0 ? 1 : 0));
	return {kNames[names][control], false, 0};
}

int32_t Rxl::patchPosition(int32_t control) const {
	return isControl(control) ? curve::notTheMarker(curve::linearPosition(record_[control], 0, 127)) : 0;
}

void Rxl::setControl(int32_t control, int32_t position) {
	if (isControl(control)) {
		controlSet_[control] = true;
		play_[control] = static_cast<uint8_t>(curve::linear(position, 0, 127));
	}
}

// Why a param changes nothing at the next hit, the first reason that holds, or nullptr
const char* Rxl::idleWhy(int32_t id) const {
	const uint8_t* p = play_;
	const int32_t type = p[kType];
	const bool metal = isMetal(type);
	const bool mixed = type == kTone && p[kMixed] != 0;
	const bool fm = type == kTone && !mixed && p[kAmount] != 0 && p[kWave] != kNoise;
	// the main oscillator silent, in a mix
	const char* const noMain = p[kAmount] != 127 ? nullptr : (type == kSnare ? "MIX NOISE" : (mixed ? "MIX 2" : nullptr));
	const char* const noNoise = (type == kSnare && p[kAmount] == 0) ? "MIX TONE" : nullptr;
	switch (id) {
	case kPitch:
	case kWave:
		return noMain;
	case kSweep: // in a CYMBAL or a HAT the second oscillator's pitch
		return metal ? idleWhy(kWave2) : noMain;
	case kSweepTime:
	case kSweepSlope:
		if (metal) {
			return id == kSweepSlope ? "NO SWEEP" : idleWhy(kWave3);
		}
		if (noMain != nullptr) {
			return noMain;
		}
		return (p[kSweep] == 0 && !fm) ? "NO SWEEP" : nullptr; // FM fades with the sweep
	case kColor:
		if (type == kSnare) {
			return noNoise;
		}
		return metal ? (p[kWave] == kNoise ? "NOISE" : nullptr) : idleWhy(kWave2);
	case kAmount:
		return (type != kSnare && !mixed && p[kWave] == kNoise) ? "NOISE" : nullptr;
	case kWave2:
		if (type == kSnare) {
			return "SNARE";
		}
		if (!mixed && p[kWave] == kNoise) {
			return "NOISE"; // noise can't be bent
		}
		return p[kAmount] == 0 ? (mixed ? "MIX 1" : (metal ? "NO FM 2" : "NO FM")) : nullptr;
	case kWave3:
		if (!metal) {
			return "2 WAVES";
		}
		return p[kWave] == kNoise ? "NOISE" : (p[kColor] == 0 ? "NO FM 3" : nullptr);
	case kMixed:
		return type != kTone ? "TONE ONLY" : (p[kAmount] == 0 ? "NO FM" : nullptr);
	case kAttack:
		return p[kRepeat] != 0 ? "REPEAT" : nullptr;
	case kCutoff:
	case kResonance:
	case kFilterDrive:
		return noNoise != nullptr ? noNoise : (p[kFilterType] == kFilterOff ? "FLT OFF" : nullptr);
	case kFilterType:
		return noNoise;
	case kClick: // SNAP and STEP are done to the main oscillator
		return p[kClickType] <= kStep ? noMain : nullptr;
	case kClickType:
		return p[kClick] == 0 ? "NO CLICK" : nullptr;
	case kClickPitch:
		return p[kClick] == 0 ? "NO CLICK" : (p[kClickType] == kStep ? "STEP" : (p[kClickType] == kSnap ? noMain : nullptr));
	case kRepeatTime:
		return p[kRepeat] == 0 ? "NO REPEAT" : nullptr;
	default:
		return nullptr;
	}
}

bool Rxl::controlIdle(int32_t control) const {
	return isControl(control) && idleWhy(control) != nullptr;
}

const char* Rxl::controlIdleWhy(int32_t control) const {
	const char* const why = isControl(control) ? idleWhy(control) : nullptr;
	return why != nullptr ? why : "";
}

const char* Rxl::settingPageName(int32_t page) const {
	constexpr const char* kNames[3] = {"VOICE", "COLOR", "TRIM"};
	return (page >= 0 && page < 3) ? kNames[page] : "";
}

SettingInfo Rxl::settingInfo(int32_t page, int32_t slot) const {
	const int32_t id = settingParam(page, slot);
	if (id < 0) {
		return {"", 0, -1, false};
	}
	const bool centered = id == kFine || id == kSlope || id == kSweepSlope || id == kClickPitch;
	return {kSettingNames[id - kDrive], kMax[id] + 1, centered ? 64 : -1, kMax[id] < 127};
}

int32_t Rxl::setting(int32_t page, int32_t slot) const {
	const int32_t id = settingParam(page, slot);
	return id < 0 ? 0 : record_[id];
}

void Rxl::setSetting(int32_t page, int32_t slot, int32_t value) {
	const int32_t id = settingParam(page, slot);
	if (id >= 0) {
		setParam(id, value);
	}
}

const char* Rxl::settingIdle(int32_t page, int32_t slot) const {
	const int32_t id = settingParam(page, slot);
	return id < 0 ? nullptr : idleWhy(id);
}

namespace {
// `times` times 2^(cents / 1200), rounded, in whole numbers
long raised(int64_t times, long cents) {
	const auto one = static_cast<int64_t>(curve::milliHzOfCents(0));
	return static_cast<long>((times * static_cast<int64_t>(curve::milliHzOfCents(static_cast<int32_t>(cents))) + one / 2) / one);
}
// a time pot in hundredths of a ms, as a screen has it
void time(std::span<char> text, long hundredths) {
	if (hundredths < 995) {
		text::print(text, "%ld.%ld ms", (hundredths + 5) / 100, (hundredths + 5) / 10 % 10);
	}
	else {
		text::ms(text, static_cast<int32_t>((hundredths + 50) / 100));
	}
}
long percent(long pot) {
	return (pot * 100 + 63) / 127;
}
} // namespace

void Rxl::settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	const int32_t id = settingParam(page, slot);
	if (id < 0) {
		return;
	}
	const long pot = value < 0 ? 0 : (value > kMax[id] ? kMax[id] : value);
	constexpr const char* kTypeNames[kTypes] = {"TONE", "SNARE", "CYMBAL", "HAT"};
	constexpr const char* kWaveNames[kWaves] = {"SINE", "TRI", "SAW", "SQUARE", "NOISE"};
	constexpr const char* kFilterNames[kFilters] = {"LOW", "HIGH", "BAND", "NOTCH", "PEAK", "LOW 2", "OFF"};
	constexpr const char* kClickNames[kClicks] = {"SNAP", "STEP", "TICK", "KNOCK", "STICK"};
	switch (id) {
	case kType:
		text::print(text, kTypeNames[pot]);
		break;
	case kWave:
	case kWave2:
	case kWave3:
		text::print(text, kWaveNames[pot]);
		break;
	case kMixed:
		text::print(text, pot == 0 ? "FM" : "MIX");
		break;
	case kFilterType:
		text::print(text, kFilterNames[pot]);
		break;
	case kClickType:
		text::print(text, kClickNames[pot]);
		break;
	case kAttack:
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else {
			time(text, raised(100, pot * 9600 / 127));
		}
		break;
	case kRepeatTime:
		time(text, raised(300, pot * 7200 / 127));
		break;
	case kRepeat:
		if (pot == 0) {
			text::print(text, "OFF");
		}
		else {
			text::print(text, "%ld", pot);
		}
		break;
	case kSlope:
	case kSweepSlope:
	case kClickPitch: { // as far from the center; the click's in semitones, three eighths of one a step
		const long off = pot - 64;
		if (id == kClickPitch) {
			const long tenths = (off < 0 ? -off : off) * 15 / 4;
			text::print(text, off == 0 ? "0 st" : (off < 0 ? "-%ld.%ld st" : "+%ld.%ld st"), tenths / 10, tenths % 10);
		}
		else {
			text::print(text, off > 0 ? "+%ld" : "%ld", off);
		}
		break;
	}
	case kFine: {
		const long cents = (pot - 64) * 50 / 64;
		text::print(text, cents > 0 ? "+%ld ct" : "%ld ct", cents);
		break;
	}
	case kLevel:
		text::print(text, "%ld", pot);
		break;
	default: // the drives and the resonance
		text::print(text, "%ld %%", percent(pot));
		break;
	}
}

void Rxl::controlText(int32_t control, int32_t position, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	if (!isControl(control)) {
		return;
	}
	const int32_t pot = curve::linear(position, 0, 127);
	const int32_t type = play_[kType];
	const bool metal = isMetal(type);
	const auto hz = [&text](int32_t cents) {
		text::hz(text, static_cast<long>((curve::milliHzOfCents(cents) + 500) / 1000));
	};
	const int32_t fine = (play_[kFine] - 64) * 50 / 64;
	if (control == kPitch || (metal && (control == kSweep || control == kSweepTime)) || (type == kTone && control == kColor)) {
		hz(pot * 100 + fine);
		return;
	}
	switch (control) {
	case kSweep: { // the hit starts at 1 + 32 (pot / 127)^2 times the pitch: in semitones
		const int64_t wanted = static_cast<int64_t>(curve::milliHzOfCents(0)) * (16129 + 32 * pot * pot) / 16129;
		int32_t cents = 0;
		while (static_cast<int64_t>(curve::milliHzOfCents(cents)) < wanted) {
			cents += 5;
		}
		text::print(text, "%ld.%ld st", cents / 100, cents / 10 % 10);
		break;
	}
	case kSweepTime:
		time(text, raised(500, pot * 9600 / 127));
		break;
	case kDecay:
		time(text, raised(1000, pot * 10800 / 127));
		break;
	case kCutoff:
		hz(2800 + pot * 10400 / 127);
		break;
	case kColor:
		if (type == kSnare) {
			hz(900 + pot * 100);
			break;
		}
		text::print(text, "%ld %%", percent(pot));
		break;
	case kAmount:
		if (type == kSnare && (pot == 0 || pot == 127)) {
			text::print(text, pot == 0 ? "TONE" : "NOISE");
			break;
		}
		text::print(text, type == kSnare ? "%ld %% N" : "%ld %%", percent(pot));
		break;
	default:
		text::print(text, "%ld %%", percent(pot));
		break;
	}
}

Rxl::Rxl() {
	static const Waves waves; // made with the first RXL, which is never in the audio routine (Slot::set)
	waves_ = &waves;
	third_.seed = 0x7654321u;
	second_.seed = 0x1234567u;
	main_.seed = 0x2468ACEu;
	loadPreset(0);
}

void Rxl::Oscillator::tune(float hz) {
	hz = hz > kTop ? kTop : hz;
	inc = static_cast<uint32_t>(static_cast<int32_t>(hz * (2147483648.0f / kRate))) << 1;
	int32_t at = 0;
	for (float top = 440.0f; hz >= top && at < kRows - 1; top *= 2.0f) {
		at++;
	}
	row = static_cast<uint8_t>(at);
}

// Starts a wave at a part of its first quarter: at 1 a sine and a triangle are at 0 and rising
void Rxl::Oscillator::start(uint8_t newWave, float part) {
	wave = newWave;
	phase = wave == kNoise ? 0u : static_cast<uint32_t>(static_cast<int32_t>((wave == kSine ? 1072693248.0f : 1069547520.0f) * part));
}

// A hit: everything the params decide is worked out here, once, and the voice starts over.
void Rxl::noteOn(int32_t note, int32_t velocity) {
	if (note < 0 || note > 127 || velocity < 1 || velocity > 127) {
		return;
	}
	const uint8_t* p = play_;
	const auto part = [p](int32_t id) { return static_cast<float>(p[id]) * (1.0f / 127.0f); };
	type_ = p[kType];
	mixed_ = p[kMixed] != 0;
	const bool metal = isMetal(type_);
	const float moved = static_cast<float>(note - 60) + (static_cast<float>(p[kFine]) - 64.0f) * (0.5f / 64.0f);
	const auto pitch = [p, moved](int32_t id) { return noteHz(static_cast<float>(p[id]) + moved); };

	// the click
	click_ = p[kClickType];
	clickLevel_ = part(kClick);
	clickAt_ = 0.0f;
	clickStep_ = pow2(static_cast<float>(p[kClickPitch] - 64) * (1.0f / 32.0f));
	snap_ = click_ == kSnap ? 1.0f : 0.0f;
	snapStep_ = 0.2f * clickStep_;

	// the oscillators
	hz_ = pitch(kPitch);
	main_.start(p[kWave], click_ == kStep ? 1.0f - clickLevel_ : 1.0f);
	amount_ = part(kAmount);
	amount3_ = 0.0f;
	sweep_ = 0.0f;
	if (metal) {
		second_.start(p[kWave2], 0.0f);
		second_.tune(pitch(kSweep));
		third_.start(p[kWave3], 0.0f);
		third_.tune(pitch(kSweepTime));
		amount3_ = part(kColor);
	}
	else {
		sweep_ = 32.0f * part(kSweep) * part(kSweep);
		sweepStep_ = kBlockSeconds / timeOf(p[kSweepTime], 0.005f, 8.0f);
		sweepBend_ = bendOf(p[kSweepSlope]);
		if (type_ == kSnare) { // the key does not move the noise
			second_.start(kNoise, 0.0f);
			second_.tune(noteHz(9.0f + static_cast<float>(p[kColor])));
		}
		else {
			second_.start(p[kWave2], 1.0f);
			second_.tune(pitch(kColor));
		}
	}
	sweepEnv_ = 1.0f;

	// the envelope
	repeats_ = p[kRepeat];
	stage_ = repeats_ > 0 ? Stage::REPEAT : Stage::ATTACK;
	env_ = repeats_ > 0 ? 1.0f : 0.0f;
	attackStep_ = p[kAttack] == 0 ? 1.0f : std::min(1.0f, kBlockSeconds / timeOf(p[kAttack], 0.001f, 8.0f));
	repeatStep_ = kBlockSeconds / timeOf(p[kRepeatTime], 0.003f, 6.0f);
	decayStep_ = kBlockSeconds / timeOf(p[kDecay], 0.01f, 9.0f);
	slope_ = bendOf(p[kSlope]);
	riseSlope_ = bendOf(128 - std::max<int32_t>(p[kSlope], 1));
	gainEnd_ = 0.0f;
	at_ = 0;

	// the filter
	const uint8_t filterType = p[kFilterType];
	filter_ = filterType;
	const float f = std::min(noteHz(28.0f + static_cast<float>(p[kCutoff]) * (104.0f / 127.0f)) * (1.0f / kRate), 0.45f);
	const float reso = part(kResonance);
	const float r = std::max(1.0f - reso, 0.02f);
	const float drive = part(kFilterDrive);
	filterIn_ = 0.4f + 6.0f * drive * drive;
	g_ = tanLike(3.14159265f * f);
	r2_ = 2.0f * r;
	g0_ = 1.0f / (1.0f + g_ * r2_);
	f1_ = g_ * g_ * g0_;
	over_ = 1.0f / (f1_ + 1.0f);
	cleanF_ = 2.21f * f;
	cleanQ_ = (1.0f - r) * 1.4f + (1.0f - r) / (1.0f - std::min(cleanF_, 0.99f));
	s1_ = 0.0f;
	s2_ = 0.0f;
	a_ = 0.0f;
	b_ = 0.0f;

	// out
	velocity_ = static_cast<float>(velocity) * (1.0f / 127.0f);
	const float d = std::max(0.0f, part(kDrive) - 0.0078125f);
	driveK_ = 2.0f * d / (1.0f - d);
	level_ = static_cast<float>(p[kLevel]) * (1.0f / 96.0f) * kOutputScale;
	on_ = true;
}

// A choke: what sounds is gone within 12 ms, on a ramp
void Rxl::choke() {
	if (on_ && stage_ != Stage::OVER) {
		stage_ = Stage::DECAY;
		decayStep_ = std::max(decayStep_, kBlockSeconds / 0.012f);
	}
}

void Rxl::allSoundOff() {
	on_ = false;
}

// The envelope's next step, bent
float Rxl::envelope() {
	switch (stage_) {
	case Stage::REPEAT:
		env_ -= repeatStep_;
		if (env_ <= 0.0f) {
			env_ = 1.0f;
			if (--repeats_ <= 0) {
				stage_ = Stage::DECAY;
			}
		}
		return bent(env_, slope_);
	case Stage::ATTACK:
		env_ += attackStep_;
		if (env_ >= 1.0f) {
			env_ = 1.0f;
			stage_ = Stage::DECAY;
		}
		return bent(env_, riseSlope_);
	case Stage::DECAY:
		env_ -= decayStep_;
		if (env_ > 0.0f) {
			return bent(env_, slope_);
		}
		env_ = 0.0f;
		stage_ = Stage::OVER;
		return 0.0f;
	default:
		return 0.0f;
	}
}

// What the next kBlock frames do: the sweep's and the snap's pitch, FM's fade, and the level's ramp
void Rxl::block() {
	if (stage_ == Stage::OVER) {
		on_ = false;
		return;
	}
	float times = 1.0f;
	bend_ = amount_;
	if (!isMetal(type_)) {
		const float e = sweepEnv_ > 0.0f ? bent(sweepEnv_, sweepBend_) : 0.0f;
		sweepEnv_ -= sweepEnv_ > 0.0f ? sweepStep_ : 0.0f;
		times += e * sweep_;
		bend_ = amount_ * amount_ * e;
	}
	if (snap_ > 0.0f) {
		times += 24.0f * snap_ * snap_ * clickLevel_;
		snap_ -= snapStep_;
	}
	main_.tune(hz_ * times);

	const Stage was = stage_;
	float from = gainEnd_;
	const float to = envelope();
	if ((was == Stage::ATTACK && attackStep_ >= 1.0f) || (was == Stage::REPEAT && to > from)) {
		from = to; // a hit is not smoothed
	}
	gain_ = from;
	gainEnd_ = to;
	gainStep_ = (to - from) * (1.0f / static_cast<float>(kBlock - 1));
}

void Rxl::oscillate(Oscillator& o, float* out, int32_t frames) const {
	if (o.wave == kNoise) {
		for (int32_t i = 0; i < frames; i++) {
			const uint32_t before = o.phase;
			o.phase += o.inc;
			if (o.phase < before) {
				o.held = nextNoise(o.seed);
			}
			out[i] = o.held;
		}
		return;
	}
	uint32_t phase = o.phase;
	if (o.wave == kSine) {
		for (int32_t i = 0; i < frames; i++, phase += o.inc) {
			out[i] = sineAt(phase);
		}
	}
	else {
		const int16_t* const table = waves_->wave[o.wave - kTriangle][o.row];
		for (int32_t i = 0; i < frames; i++, phase += o.inc) {
			const int16_t* const at = table + (phase >> 22);
			const float a = static_cast<float>(at[0]);
			const float rest = static_cast<float>(static_cast<int32_t>(phase & 0x3FFFFFu)) * (1.0f / 4194304.0f);
			out[i] = (a + rest * (static_cast<float>(at[1]) - a)) * (1.0f / 32767.0f);
		}
	}
	o.phase = phase;
}

// The oscillator with its phase pushed on by `by`, -1 to 1: a turn at 1 for a sine, four for the others. Only the
// positive half pushes. In the firmware that is what the ARM's float-to-unsigned conversion does to the rest; here it
// is on purpose, so that every machine makes the sound the hardware does.
void Rxl::oscillateBent(Oscillator& o, const float* by, float* out, int32_t frames) const {
	uint32_t phase = o.phase;
	const auto pushed = [](float x) { return static_cast<uint32_t>(static_cast<int32_t>((x > 0.0f ? x : 0.0f) * 1073741824.0f)); };
	if (o.wave == kSine) {
		for (int32_t i = 0; i < frames; i++, phase += o.inc) {
			out[i] = sineAt(phase + (pushed(by[i]) << 2));
		}
	}
	else {
		const int16_t* const table = waves_->wave[o.wave - kTriangle][o.row];
		for (int32_t i = 0; i < frames; i++, phase += o.inc) {
			const uint32_t q = phase + (pushed(by[i]) << 4);
			const int16_t* const at = table + (q >> 22);
			const float a = static_cast<float>(at[0]);
			const float rest = static_cast<float>(static_cast<int32_t>(q & 0x3FFFFFu)) * (1.0f / 4194304.0f);
			out[i] = (a + rest * (static_cast<float>(at[1]) - a)) * (1.0f / 32767.0f);
		}
	}
	o.phase = phase;
}

// The firmware's state-variable filter: a trapezoidal one whose first integrator is softly limited. The firmware solves
// for the lowpass with the integrator as it was before the limit, and at a high cutoff with much resonance runs away
// to a value that is no number; here the limited one is used throughout, which can't.
template <int32_t Kind>
void Rxl::stateVariable(float* x, int32_t frames) {
	const float g = g_, r2 = r2_, g0 = g0_, f1 = f1_, over = over_, in = filterIn_;
	const float gg0 = g * g0;
	float s1 = s1_, s2 = s2_;
	for (int32_t i = 0; i < frames; i++) {
		const float v = softClip(x[i] * in);
		const float held = softClip(s1);
		const float low = (f1 * v + s2 + gg0 * held) * over;
		const float rest = v - low;
		const float band = (held + g * rest) * g0;
		s1 = held + 2.0f * g * (rest - r2 * band);
		s2 += 2.0f * g * band;
		const float high = rest - r2 * band;
		if constexpr (Kind == kLow) {
			x[i] = tanhLike(low);
		}
		else if constexpr (Kind == kHigh) {
			x[i] = clip1(high);
		}
		else if constexpr (Kind == kBand) {
			x[i] = clip1(band);
		}
		else if constexpr (Kind == kNotch) {
			x[i] = clip1(v - r2 * band);
		}
		else {
			x[i] = clip1(low - high);
		}
	}
	s1_ = s1;
	s2_ = s2;
}

void Rxl::filter(float* x, int32_t frames) {
	switch (filter_) {
	case kLow:
		stateVariable<kLow>(x, frames);
		break;
	case kHigh:
		stateVariable<kHigh>(x, frames);
		break;
	case kBand:
		stateVariable<kBand>(x, frames);
		break;
	case kNotch:
		stateVariable<kNotch>(x, frames);
		break;
	case kPeak:
		stateVariable<kPeak>(x, frames);
		break;
	case kLowClean: // the firmware's plainer lowpass, which lets a kick's attack through whole
		for (int32_t i = 0; i < frames; i++) {
			a_ = clip1(a_ + cleanF_ * (softClip(x[i] * filterIn_) - a_ + cleanQ_ * (a_ - b_)));
			b_ = clip1(b_ + cleanF_ * (a_ - b_));
			x[i] = b_;
		}
		break;
	default:
		break;
	}
}

void Rxl::addClick(float* x, int32_t frames) {
	if (click_ < kTick || clickLevel_ == 0.0f) {
		return;
	}
	const float* const sound = waves_->click[click_ - kTick];
	for (int32_t i = 0; i < frames && clickAt_ < static_cast<float>(kClickFrames - 1); i++) {
		x[i] += clickLevel_ * sound[static_cast<int32_t>(clickAt_)];
		clickAt_ += clickStep_;
	}
}

void Rxl::renderAdd(int32_t* stereo, size_t frames) {
	size_t done = 0;
	while (on_ && done < frames) {
		if (at_ == 0) {
			block();
			if (!on_) {
				return;
			}
		}
		const auto n = static_cast<int32_t>(std::min(frames - done, static_cast<size_t>(kBlock - at_)));
		float x[kBlock];
		float other[kBlock];
		if (type_ == kTone) {
			if (mixed_) {
				oscillate(main_, x, n);
				oscillate(second_, other, n);
				for (int32_t i = 0; i < n; i++) {
					x[i] = (1.0f - amount_) * x[i] + amount_ * other[i];
				}
			}
			else if (bend_ > 0.0f && main_.wave != kNoise) {
				oscillate(second_, other, n);
				for (int32_t i = 0; i < n; i++) {
					other[i] *= bend_;
				}
				oscillateBent(main_, other, x, n);
			}
			else {
				oscillate(main_, x, n);
			}
			addClick(x, n);
			filter(x, n);
		}
		else if (type_ == kSnare) {
			oscillate(second_, x, n);
			for (int32_t i = 0; i < n; i++) {
				x[i] *= 0.9f;
			}
			filter(x, n);
			oscillate(main_, other, n);
			for (int32_t i = 0; i < n; i++) {
				x[i] = amount_ * x[i] + (1.0f - amount_) * other[i];
			}
			addClick(x, n);
		}
		else {
			if (main_.wave != kNoise) {
				float third[kBlock];
				oscillate(second_, other, n);
				oscillate(third_, third, n);
				for (int32_t i = 0; i < n; i++) {
					other[i] = clip1(amount_ * other[i] + amount3_ * third[i]);
				}
				oscillateBent(main_, other, x, n);
			}
			else {
				oscillate(main_, x, n);
			}
			if (type_ == kHat) { // the firmware's hat goes into its filter at half the cymbal's level
				for (int32_t i = 0; i < n; i++) {
					x[i] *= 0.5f;
				}
			}
			filter(x, n);
			addClick(x, n);
		}
		int32_t* const to = stereo + 2 * done;
		for (int32_t i = 0; i < n; i++) {
			const float gain = gain_ + gainStep_ * static_cast<float>(at_ + i);
			const float v = clip1(clip1(x[i]) * gain * velocity_);
			const auto sample = static_cast<int32_t>((1.0f + driveK_) * v / (1.0f + driveK_ * absolute(v)) * level_);
			to[2 * i] += sample;
			to[2 * i + 1] += sample;
		}
		at_ = (at_ + n) % kBlock;
		done += static_cast<size_t>(n);
	}
}

size_t Rxl::save(std::span<uint8_t> record) const {
	if (record.size() < kRecordBytes) {
		return 0;
	}
	std::memcpy(record.data(), kMagic, 3);
	record[3] = kRecordVersion;
	std::memcpy(record.data() + 4, record_, kParamCount);
	return kRecordBytes;
}

bool Rxl::load(std::span<const uint8_t> record) {
	if (record.size() != kRecordBytes || std::memcmp(record.data(), kMagic, 3) != 0 || record[3] != kRecordVersion) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		if (record[4 + static_cast<size_t>(id)] > kMax[id]) {
			return false;
		}
	}
	allSoundOff();
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, record[4 + static_cast<size_t>(id)]);
	}
	return true;
}

} // namespace hosted
