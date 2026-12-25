/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fm18p_hosted.h"
#include "control_curves.h"
#include "control_text.h"
#include "fm18p_factory_tones.h" // generated (CMakeLists.txt)
#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" {
#include "fm1-8p/engine/chorus_state.h"
}

namespace hosted {

namespace {
constexpr uint32_t kSampleRate = 44100;
constexpr size_t kChunk = 64; // frames rendered at a time, on the stack: 512 bytes

} // namespace

Fm18p::Fm18p() {
	fm_engine_init(&engine_, kSampleRate, kVoices);
	for (uint16_t id = 0; id < FM_PARAM_COUNT; id++) {
		record_[id] = fm_engine_get_param(&engine_, id);
	}
	for (int32_t control = 0; control < kControls; control++) {
		live_[control] = 0;
		liveSet_[control] = false;
	}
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
	if (id < 0 || id >= FM_PARAM_COUNT) {
		return;
	}
	// Into the engine to be clamped as it clamps, and kept as the record's value; then the live controls again,
	// which lie on top of it
	fm_engine_set_param(&engine_, static_cast<uint16_t>(id), value);
	record_[id] = fm_engine_get_param(&engine_, static_cast<uint16_t>(id));
	for (int32_t control = 0; control < kControls; control++) {
		if (liveSet_[control]) {
			setControl(control, live_[control]);
		}
	}
}

int32_t Fm18p::param(int32_t id) const {
	return (id >= 0 && id < FM_PARAM_COUNT) ? record_[id] : 0;
}

int32_t Fm18p::playing(int32_t id) const {
	return (id >= 0 && id < FM_PARAM_COUNT) ? fm_engine_get_param(&engine_, static_cast<uint16_t>(id)) : 0;
}

void Fm18p::play(uint16_t id, int32_t value) {
	if (fm_engine_get_param(&engine_, id) != value) {
		fm_engine_set_param(&engine_, id, value);
	}
}

namespace {
struct Range {
	int32_t min;
	int32_t max;
};
Range rangeOf(uint16_t id) {
	const fm_param_info* info = fm_param_info_get(id);
	return info != nullptr ? Range{info->min, info->max} : Range{0, 0};
}
using curve::notTheMarker;
using text::print;
} // namespace

ControlInfo Fm18p::controlInfo(int32_t control) const {
	switch (control) {
	case kCutoff:
		return {"CUTOFF", false, 0};
	case kResonance:
		return {"RES", false, 0};
	case kEnvAmount:
		return {"ENV AMT", true, 0};
	case kAttack:
		return {"ATTACK", false, 0};
	case kDecay:
		return {"DECAY", false, 0};
	case kRelease:
		return {"RELEASE", false, 0};
	case kOscMix:
		return {"OSC MIX", true, 0};
	case kChorus:
		return {"CHORUS", false, FM_CHORUS_MODE_COUNT};
	default:
		return {"", false, 0};
	}
}

int32_t Fm18p::patchPosition(int32_t control) const {
	const auto linear = [&](uint16_t id) {
		return curve::linearPosition(record_[id], rangeOf(id).min, rangeOf(id).max);
	};
	switch (control) {
	case kCutoff:
		return notTheMarker(linear(FM_PARAM_FILTER_CUTOFF_CENTS));
	case kResonance:
		return notTheMarker(linear(FM_PARAM_FILTER_RESONANCE));
	case kEnvAmount:
		return notTheMarker(linear(FM_PARAM_FILTER_ENV_AMOUNT_CENTS));
	case kAttack:
		return notTheMarker(curve::tablePosition(record_[FM_PARAM_AMP_ATTACK_MS], curve::kAttackMs));
	case kDecay:
		return notTheMarker(curve::tablePosition(record_[FM_PARAM_AMP_DECAY_MS], curve::kDecayMs));
	case kRelease:
		return notTheMarker(curve::tablePosition(record_[FM_PARAM_AMP_RELEASE_MS], curve::kDecayMs));
	case kOscMix:
		return notTheMarker(curve::balancePosition({record_[FM_PARAM_OSC1_LEVEL], record_[FM_PARAM_OSC2_LEVEL]}));
	case kChorus:
		return notTheMarker(curve::choicePosition(record_[FM_PARAM_CHORUS_MODE], FM_CHORUS_MODE_COUNT));
	default:
		return 0;
	}
}

bool Fm18p::controlIdle(int32_t control) const {
	switch (control) {
	case kAttack:
	case kDecay:
	case kRelease: // With the amp as a gate (VCA MODE GATE) the loudness envelope's times shape nothing
		return record_[FM_PARAM_AMP_GATE] != 0;
	case kOscMix: // Both oscillators at 0: nothing to fade between
		return std::max(record_[FM_PARAM_OSC1_LEVEL], record_[FM_PARAM_OSC2_LEVEL]) <= 0;
	default:
		return false;
	}
}

void Fm18p::setControl(int32_t control, int32_t position) {
	if (control < 0 || control >= kControls) {
		return;
	}
	live_[control] = position;
	liveSet_[control] = true;
	const auto linear = [&](uint16_t id) { play(id, curve::linear(position, rangeOf(id).min, rangeOf(id).max)); };
	switch (control) {
	case kCutoff:
		linear(FM_PARAM_FILTER_CUTOFF_CENTS);
		break;
	case kResonance:
		linear(FM_PARAM_FILTER_RESONANCE);
		break;
	case kEnvAmount:
		linear(FM_PARAM_FILTER_ENV_AMOUNT_CENTS);
		break;
	case kAttack:
		play(FM_PARAM_AMP_ATTACK_MS, curve::table(position, curve::kAttackMs));
		break;
	case kDecay:
		play(FM_PARAM_AMP_DECAY_MS, curve::table(position, curve::kDecayMs));
		break;
	case kRelease:
		play(FM_PARAM_AMP_RELEASE_MS, curve::table(position, curve::kDecayMs));
		break;
	case kOscMix: {
		// The louder of the record's two levels stays the level of whichever oscillator is up; with both at
		// nothing there is nothing to fade between
		const int32_t loud = std::max(record_[FM_PARAM_OSC1_LEVEL], record_[FM_PARAM_OSC2_LEVEL]);
		const curve::Pair levels = curve::balance(position, loud);
		play(FM_PARAM_OSC1_LEVEL, levels.first);
		play(FM_PARAM_OSC2_LEVEL, levels.second);
		break;
	}
	case kChorus:
		play(FM_PARAM_CHORUS_MODE, curve::choice(position, FM_CHORUS_MODE_COUNT));
		break;
	default:
		break;
	}
}

void Fm18p::controlText(int32_t control, int32_t position, std::span<char> text) const {
	const auto linear = [&](uint16_t id) { return curve::linear(position, rangeOf(id).min, rangeOf(id).max); };
	// With the amp as a gate (VCA MODE GATE) the loudness envelope's times shape nothing
	const bool gate = record_[FM_PARAM_AMP_GATE] != 0;
	switch (control) {
	case kCutoff: {
		const int32_t cents = linear(FM_PARAM_FILTER_CUTOFF_CENTS);
		const long hz = static_cast<long>((curve::milliHzOfCents(cents) + 500) / 1000);
		if (cents >= rangeOf(FM_PARAM_FILTER_CUTOFF_CENTS).max) {
			print(text, "OPEN");
		}
		else {
			text::hz(text, hz);
		}
		break;
	}
	case kResonance:
		print(text, "%ld %%", (linear(FM_PARAM_FILTER_RESONANCE) + 5) / 10);
		break;
	case kEnvAmount: {
		const int32_t cents = linear(FM_PARAM_FILTER_ENV_AMOUNT_CENTS);
		const int32_t top = rangeOf(FM_PARAM_FILTER_ENV_AMOUNT_CENTS).max;
		const long percent = (static_cast<long>(cents < 0 ? -cents : cents) * 100 + top / 2) / top;
		print(text, cents < 0 && percent != 0 ? "-%ld %%" : (percent != 0 ? "+%ld %%" : "0 %%"), percent);
		break;
	}
	case kAttack:
		gate ? print(text, "GATE") : text::ms(text, curve::table(position, curve::kAttackMs));
		break;
	case kDecay:
	case kRelease:
		gate ? print(text, "GATE") : text::ms(text, curve::table(position, curve::kDecayMs));
		break;
	case kOscMix: {
		const int32_t loud = std::max(record_[FM_PARAM_OSC1_LEVEL], record_[FM_PARAM_OSC2_LEVEL]);
		const curve::Pair levels = curve::balance(position, loud);
		if (loud <= 0) {
			print(text, "--");
		}
		else {
			print(text, "1:%ld 2:%ld", (levels.first + 5) / 10, (levels.second + 5) / 10);
		}
		break;
	}
	case kChorus: {
		static constexpr const char* kModes[] = {"OFF", "I", "II", "FAST"};
		const int32_t mode = curve::choice(position, FM_CHORUS_MODE_COUNT);
		print(text, mode >= 0 && mode < 4 ? kModes[mode] : "?");
		break;
	}
	default:
		print(text, "");
		break;
	}
}

void Fm18p::renderAdd(int32_t* stereo, size_t frames) {
	// The engine's own mix, Q8.24 before its soft clip (fm_engine_render_add, fm1_8p.h): int16 full scale is
	// FM_RENDER_ADD_FULL_SCALE there, and here 2^(15 + kOutputShift), hence the shift. A call adds at most
	// FM_RENDER_ADD_MAX, 17 times full scale, so the shifted chunk fits 31 bits.
	int32_t chunk[2 * kChunk];
	while (frames != 0) {
		size_t n = frames < kChunk ? frames : kChunk;
		const bool idleBefore = fm_engine_active_voices(&engine_) == 0;
		std::memset(chunk, 0, 2 * n * sizeof chunk[0]);
		fm_engine_render_add(&engine_, chunk, static_cast<uint32_t>(n));
		if (rang_) {
			// Voices ended: from FM_RENDER_ADD_TAIL frames on, everything the engine adds is exactly 0 (fm1_8p.h). A
			// block that began with a voice sounding does not count, so the tail is never cut short by the part of
			// that block the voice was still in.
			idleFrames_ = idleBefore ? idleFrames_ + static_cast<uint32_t>(n) : 0;
			if (idleFrames_ >= FM_RENDER_ADD_TAIL && fm_engine_active_voices(&engine_) == 0) {
				rang_ = false;
			}
		}
		for (size_t i = 0; i < 2 * n; i++) {
			stereo[i] += chunk[i] * (1 << kMixShift);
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
		patch.v[id] = record_[id]; // the record's, not what a live control plays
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
		record_[id] = fm_engine_get_param(&engine_, id);
	}
	fm_engine_patch_loaded(&engine_);
	for (bool& set : liveSet_) {
		set = false; // a new record: every control plays its value until set again
	}
	std::memcpy(savedName_, patch.name, sizeof savedName_);
	savedName_[STORE_NAME_LEN] = 0;
	sanitizeName(savedName_, name_, "FM1-8P");
	return true;
}

} // namespace hosted
