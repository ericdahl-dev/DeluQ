/* SPDX-License-Identifier: GPL-3.0-only */
#include "open303_hosted.h"

#include <cstring>

namespace hosted {
namespace {
// The port's float to the Sound's Q31. Its default Volume peaks near 0.5, but full resonance with an accent reaches
// 5.4 (bass303_tests.cpp), so 1.0 is 2^26: that worst case stays 15 dB under full scale.
constexpr float kOutputScale = 67108864.0f;
constexpr uint8_t kMagic[4] = {'O', '3', '0', '3'};
constexpr uint8_t kRecordVersion = 1;
} // namespace

int32_t Open303::paramMax(int32_t id) {
	const x0x_param_t* p = bass303_param(id);
	return p != nullptr ? p->max : 0;
}

Open303::Open303() {
	bass303_init(&voice_);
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
	}
}

void Open303::allNotesOff() {
	heldCount_ = 0;
	bass303_all_off(&voice_);
}

void Open303::allSoundOff() {
	uint8_t pots[kParamCount];
	std::memcpy(pots, voice_.pot, kParamCount);
	bass303_init(&voice_); // the only way the port has to cut a tail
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
	std::memcpy(record.data() + 5, voice_.pot, kParamCount);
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
		bass303_set(&voice_, id, record[5 + static_cast<size_t>(id)]);
	}
	return true;
}

} // namespace hosted
