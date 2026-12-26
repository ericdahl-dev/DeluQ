/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "m24_hosted.h"

#include "../control_curves.h"
#include "../control_text.h"
#include "m24/models/resources.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace hosted {
using m24::heardFor;
using m24::Model;
using m24::Voice;

namespace {
constexpr float kOutputScale = 33554432.0f; // 1.0 to the Sound's Q31, as DRUM has it
constexpr uint8_t kMagic[3] = {'M', '2', '4'};
constexpr uint8_t kRecordVersion = 1;
constexpr float kPlainVelocity = 100.0f / 127.0f; // where VEL TONE does nothing
constexpr float kBlockMs = 1000.0f * static_cast<float>(Voice::kBlock) / 44100.0f;

constexpr int16_t kMax[M24::kParamCount] = {63,  1000, 1000, 1000, 1000, 1000, 1000, 1000, 127,
                                            127, 100,  100,  7,    127,  127,  127,  255};

constexpr const char* kSettingNames[M24::kSettings] = {"ATTACK", "RELEASE", "DARKEN", "VEL TONE",
                                                       "VOICES", "GLIDE",   "FINE",   "LEVEL"};

bool isControl(int32_t control) {
	return control >= 0 && control < Engine::kControls;
}
bool isSetting(int32_t page, int32_t slot) {
	return page == 0 && slot >= 0 && slot < M24::kSettings;
}
constexpr bool isDrum(int32_t number) {
	return number >= 22 && number <= 24;
}

/// What brings each model's home to the same loudness (m24_tests.cpp measures it): a factor, by number
constexpr float kTrim[25] = {1.000f, 1.348f, 0.526f, 1.000f, 1.000f, 1.000f, 0.383f, 1.181f,
                             0.898f, 0.758f, 0.740f, 0.473f, 0.754f, 0.507f, 0.650f, 0.864f,
                             0.529f, 0.339f, 0.980f, 0.674f, 1.503f, 0.646f, 2.010f, 1.216f,
                             1.277f};

/// 2^x from multiplies and adds alone, so every build gives the same bits (as in ../drum)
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
/// ms of a time pot from 1 up: `base` doubled `octaves` times over the pot
float msOf(int32_t pot, float base, float octaves) {
	return base * pow2(static_cast<float>(pot - 1) * (octaves / 126.0f));
}
/// A model's home for a setting. The homes have two attacks: none, and 600 ms, which is pot 98.
int32_t settingHomeOf(const Model& model, int32_t id) {
	switch (id) {
	case M24::kAttack:
		return model.attackMs == 600 ? 98 : 0;
	case M24::kDarken:
		return model.number == 8 ? 0 : 50; // a game console has no gate
	case M24::kVelTone:
		return 20;
	case M24::kVoices:
		return M24::kMostVoices - 1;
	case M24::kFine:
		return 64;
	case M24::kLevel:
		return 96;
	default:
		return 0;
	}
}
} // namespace

int32_t M24::paramMax(int32_t id) {
	return (id >= 0 && id < kParamCount) ? kMax[id] : 0;
}

int32_t M24::positionOfNumber(int32_t number) {
	return curve::notTheMarker(curve::choicePosition(number, m24::kNumbers));
}
int32_t M24::numberAt(int32_t position) {
	const int32_t number = curve::choice(position, m24::kNumbers);
	return number == 0 ? 1 : number;
}

int32_t M24::own(int32_t id, int32_t number) const {
	const int32_t ours = record_[kModel];
	const Model& heard = heardFor(number);
	// With the record's own model its own values, but where another has to stand in for it
	if (number == ours && heard.number == number) {
		return record_[id];
	}
	switch (id) {
	case kModel:
		return ours;
	case kKnob2:
	case kKnob3:
	case kKnob4:
		return heard.home[id - kKnob2] * 10;
	case kEnv:
		return 500 + heard.env * 5;
	case kDecay:
		return heard.decay * 10;
	case kSustain:
		return heard.sustain * 10;
	case kSecond:
		return heard.second * 10;
	default:
		if (id >= kByHand || (record_[kByHand] & (1 << (id - kAttack))) != 0) {
			return record_[id];
		}
		return settingHomeOf(heard, id);
	}
}

// In the map's order. Where a model has more than one, the first is its home (m24_labels.h).
// name, model, encoders 2 to 8 (0..1000; ENV AMT 500 is none) | attack release darken vel-tone voices glide fine level
const M24::Preset M24::kPreset[M24::kPresets] = {
    {"RUBBER BASS", 1, {120, 360, 250, 775, 420, 0, 0}, {0, 0, 50, 20, 0, 57, 64, 89}},
    {"SOFT BRASS", 1, {700, 300, 250, 800, 650, 700, 0}, {63, 60, 40, 40, 7, 0, 64, 32}},
    {"SQUARE LEAD", 1, {650, 450, 500, 600, 600, 800, 0}, {0, 40, 30, 30, 0, 57, 64, 22}},
    {"WIDE DUO", 9, {570, 450, 250, 500, 550, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 96}},
    {"SYNC LEAD", 9, {500, 650, 500, 700, 550, 600, 500}, {0, 40, 30, 30, 0, 57, 64, 79}},
    {"FOLDED TIN", 10, {500, 320, 500, 775, 520, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 96}},
    {"BUZZ CLAV", 2, {350, 350, 300, 775, 500, 0, 0}, {0, 0, 50, 30, 7, 0, 64, 96}},
    {"WAVE WALK", 14, {280, 300, 400, 500, 620, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 98}},
    {"SLOW GLASS", 14, {100, 700, 200, 500, 750, 600, 0}, {85, 95, 40, 20, 7, 0, 64, 101}},
    {"SOFT KEYS", 13, {100, 250, 500, 500, 620, 0, 0}, {0, 0, 50, 30, 7, 0, 64, 96}},
    {"PIPES", 13, {50, 300, 400, 500, 600, 1000, 700}, {30, 40, 20, 0, 7, 0, 64, 79}},
    {"GLASS ORBIT", 6, {300, 450, 450, 500, 620, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 96}},
    {"TWO SINES", 11, {320, 250, 500, 775, 620, 0, 0}, {0, 0, 50, 30, 7, 0, 64, 96}},
    {"DEEP SUB", 11, {234, 400, 500, 725, 600, 600, 400}, {0, 30, 50, 20, 0, 57, 64, 112}},
    {"TUBE BELL", 11, {670, 220, 500, 700, 800, 0, 0}, {0, 0, 30, 40, 7, 0, 64, 70}},
    {"STRING SHEET", 7, {500, 680, 200, 500, 600, 1000, 0}, {98, 0, 50, 20, 7, 0, 64, 96}},
    {"OCTAVE STRINGS", 7, {30, 600, 350, 500, 600, 1000, 0}, {80, 80, 40, 20, 7, 0, 64, 52}},
    {"HOUSE STAB", 15, {410, 300, 150, 500, 620, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 98}},
    {"MAJOR ORGAN", 15, {950, 300, 300, 500, 600, 900, 300}, {0, 30, 20, 0, 7, 0, 64, 60}},
    {"ARCADE", 8, {410, 300, 500, 500, 420, 0, 380}, {0, 0, 0, 0, 7, 0, 64, 94}},
    {"THROAT", 12, {500, 500, 450, 500, 580, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 96}},
    {"SMALL CHOIR", 16, {100, 500, 100, 500, 600, 600, 0}, {0, 0, 50, 20, 7, 0, 64, 98}},
    {"NYLON", 20, {250, 450, 620, 500, 0, 0, 0}, {0, 0, 50, 40, 7, 0, 64, 96}},
    {"STEEL WIRE", 20, {350, 750, 800, 500, 0, 0, 0}, {0, 0, 50, 40, 7, 0, 64, 52}},
    {"SMALL BELL", 21, {300, 400, 550, 500, 0, 0, 0}, {0, 0, 50, 40, 7, 0, 64, 90}},
    {"WOOD BAR", 21, {120, 420, 380, 500, 0, 0, 0}, {0, 0, 50, 40, 7, 0, 64, 100}},
    {"SAW SWARM", 17, {450, 420, 800, 500, 600, 1000, 0}, {98, 0, 50, 20, 7, 0, 64, 95}},
    {"TUNED WIND", 18, {300, 850, 620, 500, 550, 0, 0}, {0, 0, 50, 20, 7, 0, 64, 96}},
    {"RAIN", 19, {400, 800, 300, 500, 600, 1000, 0}, {98, 0, 50, 20, 7, 0, 64, 97}},
    {"ROUND KICK", 22, {300, 500, 500, 500, 0, 0, 0}, {0, 0, 50, 20, 0, 0, 64, 96}},
    {"DRY SNARE", 23, {550, 450, 620, 500, 0, 0, 0}, {0, 0, 50, 20, 0, 0, 64, 96}},
    {"CLOSED HAT", 24, {200, 620, 300, 500, 0, 0, 0}, {0, 0, 50, 20, 0, 0, 64, 96}},
};

// ---- the controls ----

void M24::look(const int32_t* mapPosition) {
	shown_ = mapPosition != nullptr ? numberAt(*mapPosition) : 0;
}

ControlInfo M24::controlInfo(int32_t control) const {
	const Model& model = heardFor(shown());
	const bool drum = isDrum(model.number);
	switch (control) {
	case kModel:
		return {"MODEL", false, 0};
	case kKnob2: // the two that sound one way to the left and another to the right, and the filter's three
		return {model.knobs[0], model.number == 1 || model.number == 9 || model.number == 12 || model.number == 18, 0};
	case kKnob3:
		return {model.knobs[1], false, 0};
	case kKnob4:
		return {model.knobs[2], model.number == 11 || model.number == 19, 0};
	case kEnv:
		return {drum ? "PITCH" : "ENV AMT", true, 0};
	case kDecay:
		return {drum ? "" : "DECAY", false, 0};
	case kSustain:
		return {drum ? "" : "SUSTAIN", false, 0};
	case kSecond:
		return {model.knobs[3], false, 0};
	default:
		return {"", false, 0};
	}
}

int32_t M24::patchPosition(int32_t control) const {
	if (!isControl(control)) {
		return 0;
	}
	if (control == kModel) {
		return positionOfNumber(record_[kModel]);
	}
	return curve::notTheMarker(curve::linearPosition(own(control, shown()), 0, kMax[control]));
}

void M24::setControl(int32_t control, int32_t position) {
	if (isControl(control)) {
		live_[control] = control == kModel ? numberAt(position) : curve::linear(position, 0, kMax[control]);
		controlSet_[control] = true;
	}
}

void M24::releaseControl(int32_t control) {
	if (isControl(control)) {
		controlSet_[control] = false;
	}
}

const char* M24::controlIdleWhy(int32_t control) const {
	const int32_t number = heardFor(shown()).number;
	if (control >= kEnv && control <= kSustain && (number == 20 || number == 21)) {
		return "OWN ENV";
	}
	return control == kEnv && number == 8 ? "NO ENV" : "";
}

bool M24::controlIdle(int32_t control) const {
	return controlIdleWhy(control)[0] != 0;
}

PlaceInfo M24::placeInfo(int32_t control, int32_t place) const {
	const Model* const model = control == kModel ? m24::atPlace(place) : nullptr;
	return model != nullptr ? PlaceInfo{model->group, model->name, model->line} : PlaceInfo{"", "", ""};
}
int32_t M24::placeOf(int32_t control, int32_t position) const {
	return control == kModel ? m24::placeOf(heardFor(numberAt(position))) : 0;
}
int32_t M24::placePosition(int32_t control, int32_t place) const {
	const Model* const model = control == kModel ? m24::atPlace(place) : nullptr;
	return model != nullptr ? positionOfNumber(model->number) : 0;
}

namespace {
/// A time as a screen has it, from ms
void time(std::span<char> text, float ms) {
	if (ms < 9.95f) {
		const auto tenths = static_cast<long>(ms * 10.0f + 0.5f);
		text::print(text, "%ld.%ld ms", tenths / 10, tenths % 10);
	}
	else {
		text::ms(text, static_cast<int32_t>(ms + 0.5f));
	}
}
void percent(std::span<char> text, int32_t permille) {
	text::print(text, "%ld %%", (permille + 5L) / 10);
}
/// Tenths with a sign: "+7.0 ST"
void semitones(std::span<char> text, float value) {
	const auto tenths = std::lround(value * 10.0f);
	const long size = tenths < 0 ? -tenths : tenths;
	text::print(text, tenths < 0 ? "-%ld.%ld ST" : (tenths > 0 ? "+%ld.%ld ST" : "%ld.%ld ST"), size / 10, size % 10);
}
void whole(std::span<char> text, float value, const char* plus, const char* other) {
	const long rounded = std::lround(value);
	text::print(text, rounded > 0 ? plus : other, rounded);
}
void noteHz(std::span<char> text, float note) {
	const float hz = 440.0f * pow2((note - 69.0f) / 12.0f);
	if (hz < 9.95f) {
		const auto tenths = static_cast<long>(hz * 10.0f + 0.5f);
		text::print(text, "%ld.%ld Hz", tenths / 10, tenths % 10);
	}
	else {
		text::hz(text, static_cast<long>(hz + 0.5f));
	}
}
/// The nearest of a few names, evenly spread from 0 to 1
template <size_t N>
const char* nearest(const char* const (&names)[N], float x) {
	return names[std::min<size_t>(static_cast<size_t>(x * static_cast<float>(N - 1) + 0.5f), N - 1)];
}
void chord(std::span<char> text, float x) { // as the source's quantizer cuts it
	constexpr const char* kChords[11] = {"OCT", "5TH", "SUS4", "MIN", "MIN7", "MIN9", "MIN11", "6/9", "MAJ9", "MAJ7", "MAJ"};
	text::print(text, kChords[std::min(static_cast<int32_t>(x * 1.02f * 11.0f), 10)]);
}
void ratio(std::span<char> text, float x) { // the source's own table of steps
	const float at = x * 128.0f;
	const auto i = static_cast<int32_t>(at);
	const float* const table = ::m24::lut_fm_frequency_quantizer;
	const float semis = table[i] + (table[i + 1] - table[i]) * (at - static_cast<float>(i));
	const auto hundredths = std::lround(100.0f * pow2(semis / 12.0f));
	text::print(text, "%ld.%02ld X", hundredths / 100, hundredths % 100);
}

/// What the source takes for a knob, from 0..1000: two models use only a part of its range
float morphOfDust(int32_t value) {
	return value <= 500 ? static_cast<float>(value) * 0.001f : 0.5f + static_cast<float>(value - 500) * 0.0007f;
}

/// Knobs 2, 3 and 4 in the words of labels' readings (Dex f2h0bqs3)
void knobText(int32_t number, int32_t knob, int32_t value, std::span<char> text) {
	const float x = static_cast<float>(value) * 0.001f;
	switch (number * 10 + knob) {
	case 12: { // FILTER's resonance: 24 dB a side, 12 dB the other, none between
		const float off = std::fabs(x - 0.5f) - 0.125f;
		if (off <= 0.0f) {
			text::print(text, "OFF");
		}
		else {
			text::print(text, "RES:%ld SLOPE:%ld", std::max(1L, std::lround(off / 0.375f * 100.0f)), x < 0.5f ? 24L : 12L);
		}
		return;
	}
	case 13:
		whole(text, (x - 0.2f) * 120.0f, "+%ld ST", "%ld ST");
		return;
	case 14: {
		constexpr const char* kWaves[5] = {"SAW SUB", "SAW", "SQUARE", "PULSE", "SQR SUB"};
		text::print(text, nearest(kWaves, x));
		return;
	}
	case 92: { // DUO's interval, as the source squashes it toward its five
		constexpr float kIntervals[5] = {0.0f, 7.0f, 12.0f, 19.0f, 24.0f};
		const float off = std::clamp(2.05f * x - 1.025f, -1.0f, 1.0f);
		const float at = std::fabs(off) * 3.9999f;
		const auto i = static_cast<int32_t>(at);
		const auto squash = [](float y) { return y * y * (3.0f - 2.0f * y); };
		const float semis = kIntervals[i] + (kIntervals[i + 1] - kIntervals[i]) * squash(squash(at - static_cast<float>(i)));
		if (semis < 0.05f) {
			text::print(text, "UNISON");
		}
		else {
			semitones(text, off < 0.0f ? -semis : semis);
		}
		return;
	}
	case 93:
		if (value <= 500) {
			text::print(text, value < 400 ? "PULSE" : "SQUARE");
		}
		else {
			text::print(text, "SYNC %ld", std::max(1L, (value - 500L + 2) / 5));
		}
		return;
	case 94: {
		constexpr const char* kWaves[3] = {"TRI", "SAW", "NOTCH"};
		text::print(text, nearest(kWaves, x));
		return;
	}
	case 22:
	case 112:
		ratio(text, x);
		return;
	case 114:
		whole(text, x * 200.0f - 100.0f, "+%ld %%", "%ld %%");
		return;
	case 142: {
		constexpr const char* kBanks[8] = {"A", "B", "C", "D", "D STEP", "C STEP", "B STEP", "A STEP"};
		text::print(text, nearest(kBanks, x));
		return;
	}
	case 62: {
		const long tenths = 10 + std::lround(std::min(x * 1.05f, 1.0f) * 70.0f);
		text::print(text, "%ld.%ld", tenths / 10, tenths % 10);
		return;
	}
	case 72:
	case 152:
	case 82:
		chord(text, x);
		return;
	case 154:
		if (value < 500) {
			text::print(text, "ORGAN");
		}
		else {
			text::print(text, "WAVE %ld", std::max(1L, (value - 500L + 2) / 5));
		}
		return;
	case 83: {
		constexpr const char* kWays[4] = {"UP %ldOCT", "DN %ldOCT", "U/D %ldOCT", "RND %ldOCT"};
		const int32_t pattern = std::min(value * 12 / 1000, 11);
		text::print(text, kWays[pattern / 3], 1L << (pattern % 3));
		return;
	}
	case 122:
		whole(text, x * 48.0f - 24.0f, "+%ld ST", "%ld ST");
		return;
	case 123:
		noteHz(text, 24.0f + 84.0f * x);
		return;
	case 162: {
		constexpr const char* kVoices[3] = {"SOFT", "TOY", "ROBOT"};
		text::print(text, nearest(kVoices, x));
		return;
	}
	case 182: { // low through band to high, in parts of 100
		if (value == 0 || value == 500 || value == 1000) {
			text::print(text, value == 0 ? "LOW" : (value == 500 ? "BAND" : "HIGH"));
			return;
		}
		const long part = std::clamp((value % 500 + 2L) / 5, 1L, 99L);
		text::print(text, value < 500 ? "LOW:%ld BAND:%ld" : "BAND:%ld HIGH:%ld", 100 - part, part);
		return;
	}
	case 183:
		noteHz(text, x * 152.0f - 24.0f);
		return;
	case 194:
		if (value == 500) {
			text::print(text, "PLAIN");
		}
		else {
			text::print(text, value < 500 ? "SMEAR %ld" : "RING %ld", std::max(1L, (std::labs(value - 500L) + 2) / 5));
		}
		return;
	default:
		percent(text, value);
		return;
	}
}
} // namespace

void M24::controlText(int32_t control, int32_t position, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	if (!isControl(control)) {
		return;
	}
	if (control == kModel) { // the name of what is asked for, if there is one, though another has to be heard
		const int32_t number = numberAt(position);
		const Model* const model = m24::modelOf(number);
		if (model != nullptr) {
			text::print(text, model->name);
		}
		else {
			text::print(text, "NEW %ld", number);
		}
		return;
	}
	if (controlInfo(control).name[0] == 0) {
		return;
	}
	const int32_t number = heardFor(shown()).number;
	const int32_t value = curve::linear(position, 0, kMax[control]);
	switch (control) {
	case kKnob2:
	case kKnob3:
	case kKnob4:
		if (number == 16 && control == kKnob4 && playing(kKnob2, shown()) < 250) { // the soft voice's vowels
			constexpr const char* kVowels[5] = {"A", "E", "I", "O", "U"};
			text::print(text, nearest(kVowels, static_cast<float>(value) * 0.001f));
			return;
		}
		knobText(number, control + 1, value, text);
		break;
	case kEnv:
		if (isDrum(number)) {
			whole(text, static_cast<float>(value - 500) * 0.048f, "+%ld ST", "%ld ST");
		}
		else {
			whole(text, static_cast<float>(value - 500) * 0.2f, "+%ld %%", "%ld %%");
		}
		break;
	case kDecay: // to 30 dB down, with DARKEN in its middle
		if (controlIdle(control)) {
			text::print(text, "--");
		}
		else {
			time(text, 122.0f * pow2(static_cast<float>(value) * 0.006f));
		}
		break;
	case kSecond:
		if (value == 0) {
			text::print(text, "OFF");
			break;
		}
		[[fallthrough]];
	default:
		percent(text, value);
		break;
	}
}

// ---- the settings ----

SettingInfo M24::settingInfo(int32_t page, int32_t slot) const {
	if (!isSetting(page, slot)) {
		return {"", 0, -1, false};
	}
	const int32_t id = kAttack + slot;
	return {kSettingNames[slot], kMax[id] + 1, id == kFine ? 64 : -1, id == kVoices};
}

int32_t M24::setting(int32_t page, int32_t slot) const {
	return isSetting(page, slot) ? own(kAttack + slot, shown()) : 0;
}

int32_t M24::settingHome(int32_t page, int32_t slot, int32_t loaded) const {
	const int32_t id = kAttack + slot;
	const Model& heard = heardFor(shown());
	const bool records = shown() == record_[kModel] && heard.number == shown();
	if (!isSetting(page, slot) || records || (loadedByHand_ & (1 << slot)) != 0) {
		return loaded;
	}
	return settingHomeOf(heard, id);
}

void M24::setSetting(int32_t page, int32_t slot, int32_t value) {
	if (!isSetting(page, slot)) {
		return;
	}
	const int32_t id = kAttack + slot;
	value = std::clamp<int32_t>(value, 0, kMax[id]);
	const auto bit = static_cast<int16_t>(1 << slot);
	const bool home = value == settingHome(page, slot, loaded_[slot]) && (loadedByHand_ & bit) == 0;
	record_[id] = static_cast<int16_t>(home ? loaded_[slot] : value);
	record_[kByHand] = static_cast<int16_t>(home ? record_[kByHand] & ~bit : record_[kByHand] | bit);
}

const char* M24::settingIdle(int32_t page, int32_t slot) const {
	if (!isSetting(page, slot)) {
		return nullptr;
	}
	const int32_t id = kAttack + slot;
	if (id <= kDarken && Voice::ownEnvelope(heardFor(shown()).number)) {
		return "OWN ENV";
	}
	return (id == kGlide && own(kVoices, shown()) != 0) ? "1 VOICE" : nullptr; // what it needs: tied notes
}

void M24::settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	if (!isSetting(page, slot)) {
		return;
	}
	const int32_t id = kAttack + slot;
	value = std::clamp<int32_t>(value, 0, kMax[id]);
	switch (id) {
	case kAttack:
	case kGlide:
		if (value == 0) {
			text::print(text, "OFF");
		}
		else {
			time(text, msOf(value, 1.0f, 12.0f));
		}
		break;
	case kRelease:
		if (value == 0) {
			text::print(text, "DECAY");
		}
		else {
			time(text, msOf(value, 10.0f, 9.64f));
		}
		break;
	case kVoices:
		text::print(text, "%ld", value + 1);
		break;
	case kFine: {
		const long cents = (value - 64) * 50 / 64;
		text::print(text, cents > 0 ? "+%ld ct" : "%ld ct", cents);
		break;
	}
	case kLevel:
		text::print(text, "%ld", value);
		break;
	default:
		text::print(text, "%ld %%", value);
		break;
	}
}

// ---- the record ----

void M24::setRecord(const int32_t (&values)[kParamCount]) {
	for (int32_t id = 0; id < kParamCount; id++) {
		record_[id] = static_cast<int16_t>(values[id]);
	}
	for (int32_t slot = 0; slot < kSettings; slot++) {
		loaded_[slot] = record_[kAttack + slot];
	}
	loadedByHand_ = record_[kByHand];
	for (bool& set : controlSet_) {
		set = false;
	}
}

void M24::setParam(int32_t id, int32_t value) {
	if (id >= 0 && id < kParamCount) {
		record_[id] = static_cast<int16_t>(std::clamp<int32_t>(value, id == kModel ? 1 : 0, kMax[id]));
	}
}

bool M24::loadPreset(int32_t index) {
	if (index < 0 || index >= kPresets) {
		return false;
	}
	const Preset& preset = kPreset[index];
	int32_t values[kParamCount] = {};
	values[kModel] = preset.number;
	for (int32_t i = 0; i < 7; i++) {
		values[kKnob2 + i] = preset.controls[i];
	}
	for (int32_t i = 0; i < kSettings; i++) {
		values[kAttack + i] = preset.settings[i];
	}
	allSoundOff();
	setRecord(values);
	return true;
}

size_t M24::save(std::span<uint8_t> record) const {
	if (record.size() < kRecordBytes) {
		return 0;
	}
	std::memcpy(record.data(), kMagic, 3);
	record[3] = kRecordVersion;
	record[4] = static_cast<uint8_t>(record_[kModel]);
	size_t at = 5;
	for (int32_t id = kKnob2; id <= kSecond; id++) {
		record[at++] = static_cast<uint8_t>(record_[id] >> 8);
		record[at++] = static_cast<uint8_t>(record_[id] & 0xFF);
	}
	for (int32_t id = kAttack; id <= kByHand; id++) {
		record[at++] = static_cast<uint8_t>(record_[id]);
	}
	return at;
}

bool M24::load(std::span<const uint8_t> record) {
	if (record.size() != kRecordBytes || std::memcmp(record.data(), kMagic, 3) != 0 || record[3] != kRecordVersion) {
		return false;
	}
	int32_t values[kParamCount];
	values[kModel] = record[4];
	size_t at = 5;
	for (int32_t id = kKnob2; id <= kSecond; id++, at += 2) {
		values[id] = record[at] * 256 + record[at + 1];
	}
	for (int32_t id = kAttack; id <= kByHand; id++) {
		values[id] = record[at++];
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		if (values[id] > kMax[id] || (id == kModel && values[id] == 0)) {
			return false;
		}
	}
	allSoundOff();
	setRecord(values);
	return true;
}

// ---- the notes ----

M24::M24() {
	for (int32_t i = 0; i < kMostVoices; i++) {
		notes_[i].dice = 0x21u + static_cast<uint32_t>(i) * 0x9E3779B9u;
	}
	loadPreset(0);
}

float M24::pitchOf(int32_t key, int32_t number) const {
	switch (number) { // a drum's own pitch is at C3 (60), which a kit's row plays
	case 22:
		return static_cast<float>(key - 60 + 38);
	case 23:
		return static_cast<float>(key - 60 + 52);
	case 24:
		return static_cast<float>(key - 60 + 62);
	default:
		return static_cast<float>(key);
	}
}

void M24::strike(Note& note, int32_t key, int32_t velocity, bool tied) {
	const int32_t number = heardFor(chosen()).number;
	if (!tied) {
		// A chip's notes take their steps of the arpeggio in the order they are struck, so each starts at once
		if (note.on && (note.voice.number() != number || number == 8)) {
			fade(note);
		}
		if (note.voice.number() != number) {
			note.voice.become(number);
			note.fresh = true;
		}
		note.fresh = note.fresh || !note.on;
		if (!note.on) {
			note.rest = 0;
		}
		note.voice.trigger();
		note.velocity = static_cast<float>(velocity) * (1.0f / 127.0f);
		note.tone = note.velocity - kPlainVelocity;
	}
	note.key = key;
	note.target = pitchOf(key, note.voice.number());
	if (!tied || own(kGlide, chosen()) == 0) {
		note.pitch = note.target;
	}
	note.on = true;
	note.down = true;
	note.held = true;
	note.since = ++clock_;
	if (!tied && number == 8) {
		block(note);
	}
}

void M24::noteOn(int32_t key, int32_t velocity) {
	if (key < 0 || key > 127 || velocity < 1 || velocity > 127) {
		return;
	}
	const m24::FlushDenormals flushed;
	const int32_t voices = voiceLimit();
	if (voices == 1) {
		Note& note = notes_[0];
		const bool tied = keyCount_ > 0 && note.on && note.down && note.voice.number() == heardFor(chosen()).number
		                  && !Voice::ownEnvelope(note.voice.number());
		if (keyCount_ == static_cast<int32_t>(sizeof keys_)) {
			std::memmove(keys_, keys_ + 1, sizeof keys_ - 1);
			keyCount_--;
		}
		keys_[keyCount_++] = static_cast<uint8_t>(key);
		strike(note, key, velocity, tied);
		return;
	}
	Note* best = nullptr;
	for (int32_t i = 0; i < voices; i++) { // the same key again: the string that still rings
		if (notes_[i].on && notes_[i].key == key) {
			best = &notes_[i];
		}
	}
	const int32_t number = heardFor(chosen()).number;
	for (int32_t i = 0; best == nullptr && i < voices; i++) { // one at rest that is this model already
		best = !notes_[i].on && notes_[i].voice.number() == number ? &notes_[i] : nullptr;
	}
	for (int32_t i = 0; best == nullptr && i < voices; i++) {
		best = !notes_[i].on ? &notes_[i] : nullptr;
	}
	if (best == nullptr) { // all sound: the oldest that was let go, or the oldest
		best = &notes_[0];
		for (int32_t i = 1; i < voices; i++) {
			const bool better = notes_[i].held != best->held ? best->held : notes_[i].since < best->since;
			best = better ? &notes_[i] : best;
		}
		fade(*best);
		best->voice.become(number);
	}
	strike(*best, key, velocity, false);
}

void M24::release(Note& note) {
	note.down = false;
	note.held = pedal_;
}

void M24::noteOff(int32_t key) {
	const bool one = voiceLimit() == 1;
	if (one) {
		int32_t kept = 0;
		for (int32_t i = 0; i < keyCount_; i++) {
			if (keys_[i] != key) {
				keys_[kept++] = keys_[i];
			}
		}
		keyCount_ = kept;
		Note& note = notes_[0];
		if (note.on && note.down && note.key == key) {
			if (keyCount_ > 0 && !Voice::ownEnvelope(note.voice.number())) {
				strike(note, keys_[keyCount_ - 1], 0, true); // back to the key still down
			}
			else {
				release(note);
			}
		}
	}
	for (Note& note : notes_) { // more than one voice, or left from when there were
		if (note.on && note.down && note.key == key && (!one || &note != &notes_[0])) {
			release(note);
		}
	}
}

void M24::allNotesOff() {
	pedal_ = false;
	keyCount_ = 0;
	for (Note& note : notes_) {
		release(note);
	}
}

void M24::sustainPedal(bool down) {
	pedal_ = down;
	for (Note& note : notes_) {
		note.held = note.down || (note.held && down);
	}
}

void M24::pitchBend(int32_t bend) {
	bend_ = static_cast<float>(std::clamp<int32_t>(bend, -8192, 8191)) * (2.0f / 8192.0f);
}

void M24::allSoundOff() {
	for (Note& note : notes_) {
		note.on = false;
		note.down = false;
		note.held = false;
		note.rest = 0;
	}
	keyCount_ = 0;
	fadeRest_ = 0;
}

void M24::choke() {
	const m24::FlushDenormals flushed;
	for (Note& note : notes_) {
		if (note.on) {
			fade(note);
		}
	}
	keyCount_ = 0;
}

bool M24::sounding() const {
	if (fadeRest_ > 0) {
		return true;
	}
	for (const Note& note : notes_) {
		if (note.on) {
			return true;
		}
	}
	return false;
}

/// What the note would still play for 3 ms goes into the ring, ever quieter, and the note is over
void M24::fade(Note& note) {
	if (fadeRest_ == 0) {
		fadeAt_ = 0;
	}
	for (int32_t i = fadeRest_; i < kFade; i++) {
		fadeLeft_[(fadeAt_ + i) % kFade] = 0.0f;
		fadeRight_[(fadeAt_ + i) % kFade] = 0.0f;
	}
	fadeRest_ = kFade;
	for (int32_t i = 0; i < kFade && note.on; i++) {
		if (note.rest == 0) {
			block(note);
		}
		const float gain = static_cast<float>(kFade - i) * (1.0f / static_cast<float>(kFade + 1));
		const int32_t from = Voice::kBlock - note.rest--;
		fadeLeft_[(fadeAt_ + i) % kFade] += note.left[from] * gain;
		fadeRight_[(fadeAt_ + i) % kFade] += note.right[from] * gain;
	}
	note.on = false;
	note.down = false;
	note.held = false;
	note.rest = 0;
}

/// The note's next 12 frames, left and right
void M24::block(Note& note) {
	const int32_t heard = note.voice.number();
	// The number whose values it plays: the chosen one while this note is of it, else its own
	const int32_t number = heardFor(chosen()).number == heard ? chosen() : heard;
	const auto part = [this, number](int32_t id) { return static_cast<float>(playing(id, number)) * 0.001f; };
	const bool drum = isDrum(heard);

	if (note.pitch != note.target) {
		const int32_t glide = own(kGlide, number);
		const float step = glide == 0 ? 1.0f : 3.0f * kBlockMs / msOf(glide, 1.0f, 12.0f);
		note.pitch += (note.target - note.pitch) * std::min(step, 1.0f);
		if (std::fabs(note.target - note.pitch) < 0.002f) {
			note.pitch = note.target;
		}
	}
	m24::Playing playing;
	const int32_t env = this->playing(kEnv, number) - 500;
	playing.note = note.pitch + bend_ + static_cast<float>(own(kFine, number) - 64) * (0.5f / 64.0f);
	if (drum) {
		playing.note += static_cast<float>(std::lround(static_cast<float>(env) * 0.048f));
	}
	else if (heard != 8 && !Voice::ownEnvelope(heard)) {
		playing.env = static_cast<float>(env) * 0.002f;
	}
	playing.knobs[0] = part(kKnob2) * (heard == 16 ? 1.0f / 3.0f : 1.0f); // VOWELS: up to where its word banks were
	playing.knobs[1] = part(kKnob3) + note.tone * static_cast<float>(own(kVelTone, number)) * 0.01f;
	playing.knobs[2] = heard == 19 ? morphOfDust(this->playing(kKnob4, number)) : part(kKnob4);
	playing.decay = part(kDecay);
	playing.sustain = part(kSustain);
	const int32_t attack = own(kAttack, number);
	playing.attackMs = attack == 0 ? 0.0f : msOf(attack, 1.0f, 12.0f);
	const int32_t release = own(kRelease, number);
	playing.releaseMs = release == 0 ? -1.0f : msOf(release, 10.0f, 9.64f);
	playing.darken = static_cast<float>(own(kDarken, number)) * 0.01f;
	playing.held = note.held;

	float first[Voice::kBlock], second[Voice::kBlock];
	{
		const m24::Dice dice(note.dice);
		note.voice.render(playing, first, second, arpeggio_);
	}

	const float level = note.velocity * static_cast<float>(own(kLevel, number)) * (1.0f / 96.0f) * kTrim[heard];
	const float other = part(kSecond);
	// STRINGS' two outputs are its left and right; of the others the second is another sound, mixed in on both sides
	const bool stereo = heard == 7;
	const float wanted[4] = {stereo ? level : level * (1.0f - other), stereo ? 0.0f : level * other,
	                         stereo ? 0.0f : level * (1.0f - other), stereo ? level : level * other};
	if (note.fresh) {
		std::copy(wanted, wanted + 4, note.gains);
		note.offset[0] = 0.0f;
		note.offset[1] = 0.0f;
		note.fresh = false;
	}
	for (int32_t i = 0; i < Voice::kBlock; i++) {
		const float at = static_cast<float>(i + 1) * (1.0f / static_cast<float>(Voice::kBlock));
		float gains[4];
		for (int32_t g = 0; g < 4; g++) {
			gains[g] = note.gains[g] + (wanted[g] - note.gains[g]) * at;
		}
		const float left = first[i] * gains[0] + second[i] * gains[1];
		const float right = first[i] * gains[2] + second[i] * gains[3];
		// Several models' waves stand off the middle, PHASE's by a fifth of its size: the original's sockets take that out,
		// here a highpass at 5 Hz does
		note.left[i] = left - note.offset[0];
		note.right[i] = right - note.offset[1];
		note.offset[0] += note.left[i] * 0.000712f;
		note.offset[1] += note.right[i] * 0.000712f;
	}
	std::copy(wanted, wanted + 4, note.gains);
	note.rest = Voice::kBlock;
}

void M24::renderAdd(int32_t* stereo, size_t frames) {
	if (!sounding()) {
		return;
	}
	const m24::FlushDenormals flushed;
	constexpr size_t kChunk = 64;
	for (size_t done = 0; done < frames;) {
		const size_t n = std::min(frames - done, kChunk);
		float left[kChunk] = {}, right[kChunk] = {};
		for (Note& note : notes_) {
			for (size_t i = 0; i < n && note.on;) {
				if (note.rest == 0) {
					if (note.voice.over()) {
						note.on = false;
						break;
					}
					block(note);
				}
				const int32_t from = Voice::kBlock - note.rest;
				const auto take = std::min<int32_t>(note.rest, static_cast<int32_t>(n - i));
				for (int32_t k = 0; k < take; k++) {
					left[i + static_cast<size_t>(k)] += note.left[from + k];
					right[i + static_cast<size_t>(k)] += note.right[from + k];
				}
				note.rest -= take;
				i += static_cast<size_t>(take);
			}
		}
		for (size_t i = 0; i < n && fadeRest_ > 0; i++, fadeRest_--) {
			left[i] += fadeLeft_[fadeAt_];
			right[i] += fadeRight_[fadeAt_];
			fadeAt_ = (fadeAt_ + 1) % kFade;
		}
		int32_t* const to = stereo + 2 * done;
		for (size_t i = 0; i < n; i++) {
			to[2 * i] += static_cast<int32_t>(left[i] * kOutputScale);
			to[2 * i + 1] += static_cast<int32_t>(right[i] * kOutputScale);
		}
		done += n;
	}
}

} // namespace hosted
