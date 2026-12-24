/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fm18p_hosted.h"
#include "fm18p_factory_tones.h" // generated (CMakeLists.txt)
#include <cstring>

namespace hosted {

namespace {
constexpr uint32_t kSampleRate = 44100;
constexpr size_t kChunk = 64; // frames rendered at a time, on the stack: 256 bytes

int32_t hexDigit(char c) {
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	return -1;
}
} // namespace

size_t recordToHex(std::span<const uint8_t> record, std::span<char> text) {
	if (text.size() < 2 * record.size() + 1) {
		return 0;
	}
	static const char digits[] = "0123456789abcdef";
	size_t n = 0;
	for (uint8_t byte : record) {
		text[n++] = digits[byte >> 4];
		text[n++] = digits[byte & 15];
	}
	text[n] = 0;
	return n;
}

size_t hexToRecord(const char* text, std::span<uint8_t> record) {
	size_t n = 0;
	for (; text[0] != 0; text += 2) {
		int32_t high = hexDigit(text[0]);
		int32_t low = high < 0 ? -1 : hexDigit(text[1]);
		if (low < 0 || n == record.size()) {
			return 0;
		}
		record[n++] = static_cast<uint8_t>(high * 16 + low);
	}
	return n;
}

void sanitizeName(const char* from, std::span<char> to, const char* fallback) {
	if (to.empty()) {
		return;
	}
	while (*from == ' ') {
		from++;
	}
	size_t n = 0;
	for (; *from != 0 && n + 1 < to.size(); from++) {
		char c = *from;
		bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-'
		            || c == '_';
		to[n++] = safe ? c : '_';
	}
	while (n > 0 && to[n - 1] == ' ') {
		n--;
	}
	to[n] = 0;
	if (n == 0) {
		std::strncpy(to.data(), fallback, to.size() - 1);
		to[to.size() - 1] = 0;
	}
}

Fm18p::Fm18p() {
	fm_engine_init(&engine_, kSampleRate, kVoices);
	savedName_[0] = 0;
	sanitizeName("", name_, "FM1-8P");
	for (int32_t i = 0; i < kFactoryTones; i++) {
		uint8_t record[PATCH_REC_BYTES];
		store_patch patch;
		size_t n = hexToRecord(fm18p_factory_tones[i], record);
		if (n != 0 && store_decode(record, n, &patch) == 0 && std::strcmp(patch.name, kFirstTone) == 0) {
			loadFactoryTone(i);
			break;
		}
	}
}

const char* Fm18p::factoryToneHex(int32_t index) {
	return (index >= 0 && index < kFactoryTones) ? fm18p_factory_tones[index] : nullptr;
}

bool Fm18p::loadFactoryTone(int32_t index) {
	const char* hex = factoryToneHex(index);
	uint8_t record[PATCH_REC_BYTES];
	size_t n = hex ? hexToRecord(hex, record) : 0;
	return n != 0 && load(std::span<const uint8_t>(record, n));
}

void Fm18p::noteOn(int32_t note, int32_t velocity) {
	if (note >= 0 && note <= 127 && velocity >= 1 && velocity <= 127) {
		fm_engine_note_on(&engine_, static_cast<uint8_t>(note), static_cast<uint8_t>(velocity));
		rang_ = true;
		zeroRun_ = 0;
		idleFrames_ = 0;
	}
}

void Fm18p::noteOff(int32_t note) {
	if (note >= 0 && note <= 127) {
		fm_engine_note_off(&engine_, static_cast<uint8_t>(note));
	}
}

void Fm18p::allNotesOff() {
	fm_engine_controller(&engine_, 123, 0);
}

void Fm18p::allSoundOff() {
	fm_engine_controller(&engine_, 120, 0);
	rang_ = false; // cut: no tail is owed
}

void Fm18p::sustainPedal(bool down) {
	fm_engine_controller(&engine_, 64, down ? 127 : 0);
}

void Fm18p::pitchBend(int32_t bend) {
	bend = bend < -8192 ? -8192 : (bend > 8191 ? 8191 : bend);
	fm_engine_pitch_bend(&engine_, static_cast<uint16_t>(bend + 8192));
}

void Fm18p::setParam(int32_t id, int32_t value) {
	if (id >= 0 && id < FM_PARAM_COUNT) {
		fm_engine_set_param(&engine_, static_cast<uint16_t>(id), value);
	}
}

int32_t Fm18p::param(int32_t id) const {
	return (id >= 0 && id < FM_PARAM_COUNT) ? fm_engine_get_param(&engine_, static_cast<uint16_t>(id)) : 0;
}

void Fm18p::renderAdd(int32_t* stereo, size_t frames) {
	int16_t chunk[2 * kChunk];
	while (frames != 0) {
		size_t n = frames < kChunk ? frames : kChunk;
		fm_engine_render(&engine_, chunk, static_cast<uint32_t>(n));
		if (rang_) {
			for (size_t f = 0; f < n; f++) {
				zeroRun_ = (chunk[2 * f] == 0 && chunk[2 * f + 1] == 0) ? zeroRun_ + 1 : 0;
			}
			if (fm_engine_active_voices(&engine_) == 0) {
				idleFrames_ += static_cast<uint32_t>(n);
				if (zeroRun_ >= kQuietFrames || idleFrames_ >= kTailCapFrames) {
					rang_ = false;
				}
			}
			else {
				idleFrames_ = 0;
			}
		}
		for (size_t i = 0; i < 2 * n; i++) {
			// |chunk| <= 32767, so the product fits in 31 bits.
			stereo[i] += static_cast<int32_t>(chunk[i]) * (1 << kOutputShift);
		}
		stereo += 2 * n;
		frames -= n;
	}
}

bool Fm18p::sounding() const {
	return rang_ || fm_engine_active_voices(&engine_) != 0;
}

size_t Fm18p::save(std::span<uint8_t> record) const {
	if (record.size() < PATCH_REC_BYTES) {
		return 0;
	}
	store_patch patch;
	std::memcpy(patch.name, savedName_, sizeof patch.name);
	for (uint16_t id = 0; id < FM_PARAM_COUNT; id++) {
		patch.v[id] = fm_engine_get_param(&engine_, id);
	}
	return store_encode(&patch, record.data());
}

bool Fm18p::load(std::span<const uint8_t> record) {
	store_patch patch;
	if (record.empty() || store_decode(record.data(), static_cast<uint32_t>(record.size()), &patch) != 0) {
		return false;
	}
	// A patch load, as fm1-8p asks: all notes off, the params, then fm_engine_patch_loaded.
	fm_engine_controller(&engine_, 123, 0);
	for (uint16_t id = 0; id < FM_PARAM_COUNT; id++) {
		fm_engine_set_param(&engine_, id, patch.v[id]);
	}
	fm_engine_patch_loaded(&engine_);
	std::memcpy(savedName_, patch.name, sizeof savedName_);
	savedName_[STORE_NAME_LEN] = 0;
	sanitizeName(savedName_, name_, "FM1-8P");
	return true;
}

} // namespace hosted
