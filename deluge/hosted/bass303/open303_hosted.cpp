/* SPDX-License-Identifier: GPL-3.0-only */
#include "open303_hosted.h"

#include "../control_curves.h"
#include "../control_text.h"

#include <cmath>
#include <cstring>

namespace hosted {
namespace {
// The port's float to the Sound's Q31: 1.0 is 2^25, which is where FM1-8P puts its int16 full scale (kOutputShift
// 10). A plain note at the default Volume peaks near 0.5, so near 2^24: -6 dB of FM1-8P's full scale, where its
// chords peak (-6.5 dBFS in its clip, taken to be the engine's own int16). Accents go over that, as they should;
// the worst case, full resonance with an accent (5.4, bass303_tests.cpp), stays 21 dB under the Q31's limit.
// By arithmetic, not by ear or by a bounce.
constexpr float kOutputScale = 33554432.0f;
constexpr uint8_t kMagic[4] = {'O', '3', '0', '3'};
constexpr uint8_t kRecordVersion = 1;
} // namespace

int32_t Open303::paramMax(int32_t id) {
	const x0x_param_t* p = bass303_param(id);
	return p != nullptr ? p->max : 0;
}

//                                  cutoff reso env decay accent wave tune vol drive type slide accent decay
const Open303::Preset Open303::kPreset[Open303::kPresets] = {
    {"SAW LINE", {64, 80, 80, 45, 90, 0, 64, 96, 0, 1, 21, 7}},      // a classic saw line: what a new sound is
    {"ACID", {50, 100, 95, 40, 105, 0, 64, 96, 0, 1, 21, 7}},        // more resonance and envelope: it squeals
    {"SQUELCH", {25, 105, 115, 110, 90, 0, 64, 96, 0, 1, 40, 40}},   // closed, a long sweep a note: for slow lines
    {"SQUARE BASS", {45, 60, 70, 30, 110, 1, 64, 96, 0, 1, 21, 7}},  // the square, short and hollow
    {"DRIVEN", {70, 118, 100, 60, 115, 0, 64, 106, 80, 2, 30, 20}},  // high resonance into the RAT drive
};

bool Open303::loadPreset(int32_t index) {
	if (index < 0 || index >= kPresets) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		setRecord(id, kPreset[index].pots[id]);
	}
	return true;
}

// A pot of the record, played bare: any live control on it is gone
void Open303::setRecord(int32_t id, int32_t value) {
	bass303_set(&voice_, id, value);
	record_[id] = static_cast<uint8_t>(bass303_get(&voice_, id));
	for (int32_t control = 0; control < kControls; control++) {
		if (kLiveControls[control] == id) {
			controlSet_[control] = false;
		}
	}
}

void Open303::setParam(int32_t id, int32_t value) {
	if (id < 0 || id >= kParamCount) {
		return;
	}
	const int32_t max = paramMax(id);
	record_[id] = static_cast<uint8_t>(value < 0 ? 0 : (value > max ? max : value));
	for (int32_t control = 0; control < kControls; control++) {
		if (kLiveControls[control] == id && controlSet_[control]) {
			return; // the live control goes on playing its own value
		}
	}
	bass303_set(&voice_, id, record_[id]);
}

namespace {
constexpr const char* kControlNames[Engine::kControls] = {"CUTOFF", "RES",   "ENV MOD", "DECAY",
                                                          "ACCENT", "DRIVE", "SLIDE",   "WAVE"};
bool isControl(int32_t control) {
	return control >= 0 && control < Engine::kControls;
}
} // namespace

ControlInfo Open303::controlInfo(int32_t control) const {
	if (!isControl(control)) {
		return {"", false, 0};
	}
	const int32_t id = kLiveControls[control];
	return {kControlNames[control], false, static_cast<uint8_t>(id == kWave ? paramMax(id) + 1 : 0)};
}

int32_t Open303::patchPosition(int32_t control) const {
	if (!isControl(control)) {
		return 0;
	}
	const int32_t id = kLiveControls[control];
	return curve::notTheMarker(id == kWave ? curve::choicePosition(record_[id], paramMax(id) + 1)
	                                       : curve::linearPosition(record_[id], 0, paramMax(id)));
}

namespace {
int32_t potAt(int32_t id, int32_t position) {
	const int32_t max = Open303::paramMax(id);
	return id == Open303::kWave ? curve::choice(position, max + 1) : curve::linear(position, 0, max);
}
} // namespace

void Open303::setControl(int32_t control, int32_t position) {
	if (!isControl(control)) {
		return;
	}
	const int32_t id = kLiveControls[control];
	const int32_t pot = potAt(id, position);
	controlSet_[control] = true;
	if (bass303_get(&voice_, id) != pot) {
		bass303_set(&voice_, id, pot);
	}
}

void Open303::controlText(int32_t control, int32_t position, std::span<char> text) const {
	if (!text.empty()) {
		text[0] = 0;
	}
	if (!isControl(control)) {
		return;
	}
	const int32_t id = kLiveControls[control];
	const int32_t pot = potAt(id, position);
	switch (id) {
	case kCutoff: // 314 Hz times 2^(2.93 n): 6317 cents above note 0, and 3517 cents over the pot
		text::hz(text, static_cast<long>((curve::milliHzOfCents(6317 + pot * 3517 / 127) + 500) / 1000));
		break;
	case kDecay: // 200 ms times 2^(3.32 n): 3986 cents over the pot
		text::ms(text, static_cast<int32_t>(200 * curve::milliHzOfCents(pot * 3986 / 127) / curve::milliHzOfCents(0)));
		break;
	case kSlideTime: // 2 to 360 ms
		text::ms(text, 2 + (358 * pot + 63) / 127);
		break;
	case kWave:
		text::print(text, pot == 0 ? "SAW" : "SQUARE");
		break;
	case kDrive:
		if (pot == 0) {
			text::print(text, "OFF");
			break;
		}
		[[fallthrough]];
	default:
		text::print(text, "%ld %%", (pot * 100L + 63) / 127);
		break;
	}
}

Open303::Open303() {
	bass303_init(&voice_);
	loadPreset(0);
}

void Open303::noteOn(int32_t note, int32_t velocity) {
	if (note < 0 || note > 127 || velocity < 1 || velocity > 127) {
		return;
	}
	if (heldCount_ == kHeldMax) {
		std::memmove(held_, held_ + 1, kHeldMax - 1);
		heldCount_--;
	}
	const bool slide = heldCount_ > 0 && voice_.gate != 0;
	held_[heldCount_++] = static_cast<int8_t>(note);
	accent_ = velocity >= kAccentVelocity;
	bass303_note_on(&voice_, note, accent_ ? 1 : 0, slide ? 1 : 0);
	voice_.osc_freq *= bendRatio_; // the port set the plain pitch
	if (!slide) {
		voice_.slew_y *= bendRatio_;
	}
}

void Open303::noteOff(int32_t note) {
	for (int32_t i = heldCount_ - 1; i >= 0; i--) {
		if (held_[i] == note) {
			std::memmove(held_ + i, held_ + i + 1, static_cast<size_t>(heldCount_ - 1 - i));
			heldCount_--;
			break;
		}
	}
	if (heldCount_ == 0) {
		bass303_note_off(&voice_);
	}
	else if (voice_.gate != 0) {
		bass303_note_on(&voice_, held_[heldCount_ - 1], accent_ ? 1 : 0, 1); // back to the note still held
		voice_.osc_freq *= bendRatio_;
	}
}

void Open303::pitchBend(int32_t bend) {
	bend = bend < -8192 ? -8192 : (bend > 8191 ? 8191 : bend);
	const float ratio = std::exp2(static_cast<float>(bend) / (8192.0f * 6.0f)); // 2 semitones at the ends
	const float step = ratio / bendRatio_;
	voice_.osc_freq *= step;
	voice_.slew_y *= step;
	bendRatio_ = ratio;
}

void Open303::allNotesOff() {
	heldCount_ = 0;
	bass303_all_off(&voice_);
}

void Open303::allSoundOff() {
	uint8_t pots[kParamCount];
	std::memcpy(pots, voice_.pot, kParamCount);
	bass303_init(&voice_); // the only way the port has to cut a tail
	voice_.osc_freq *= bendRatio_;
	voice_.slew_y *= bendRatio_;
	for (int32_t id = 0; id < kParamCount; id++) {
		bass303_set(&voice_, id, pots[id]);
	}
	heldCount_ = 0;
	at_ = kChunk;
	live_ = false;
}

void Open303::renderAdd(int32_t* stereo, size_t frames) {
	if (!sounding()) {
		return; // the voice stands still, as it is, until a note
	}
	for (size_t i = 0; i < frames; i++) {
		if (at_ == kChunk) {
			bass303_render(&voice_, chunk_, kChunk);
			at_ = 0;
			live_ = voice_.idle == 0 && (voice_.gate != 0 || voice_.quiet == 0);
			if (!live_) {
				at_ = kChunk; // under -120 dB: nothing more comes out
				return;
			}
		}
		const auto out = static_cast<int32_t>(chunk_[at_++] * kOutputScale);
		stereo[2 * i] += out;
		stereo[2 * i + 1] += out;
	}
}

size_t Open303::save(std::span<uint8_t> record) const {
	if (record.size() < kRecordBytes) {
		return 0;
	}
	std::memcpy(record.data(), kMagic, 4);
	record[4] = kRecordVersion;
	std::memcpy(record.data() + 5, record_, kParamCount);
	return kRecordBytes;
}

bool Open303::load(std::span<const uint8_t> record) {
	if (record.size() != kRecordBytes || std::memcmp(record.data(), kMagic, 4) != 0 || record[4] != kRecordVersion) {
		return false;
	}
	for (int32_t id = 0; id < kParamCount; id++) {
		if (record[5 + static_cast<size_t>(id)] > paramMax(id)) {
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
