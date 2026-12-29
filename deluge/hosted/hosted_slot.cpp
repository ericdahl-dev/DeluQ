/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hosted_slot.h"
#include "bass303/open303_hosted.h"
#include "fm18p_hosted.h"
#include "drum/drum_hosted.h"
#include "m24/m24_hosted.h"
#include "mini/mini_hosted.h"
#include "rxl/rxl_hosted.h"
#include <cstdlib>
#include <cstring>
#include <new>

namespace hosted {

Kind kindOfSavedName(const char* savedName) {
	for (const EngineInfo& engine : kEngines) {
		if (savedName != nullptr && std::strcmp(engine.savedName, savedName) == 0) {
			return engine.kind;
		}
	}
	return Kind::NONE;
}

const EngineInfo* infoOf(Kind kind) {
	for (const EngineInfo& engine : kEngines) {
		if (engine.kind == kind) {
			return &engine;
		}
	}
	return nullptr;
}

namespace {
constexpr size_t kMaxKeptText = 64 * 1024; // more than that is not a record: dropped
} // namespace

char* Slot::copyOf(const char* text) {
	const size_t length = std::strlen(text);
	if (length > kMaxKeptText) {
		return nullptr;
	}
	char* copy = lack_ != Lack::TEXTS ? new (std::nothrow) char[length + 1] : nullptr;
	if (copy != nullptr) {
		std::memcpy(copy, text, length + 1);
	}
	else {
		outOfMemory_ = true;
	}
	return copy;
}

Slot::~Slot() {
	set(Kind::NONE);
	delete engine_; // had the trap refused it: a Sound that goes takes its engine with it
	dropKept();
}

void Slot::dropKept() {
	delete[] keptName_;
	delete[] keptRecord_;
	keptName_ = nullptr;
	keptRecord_ = nullptr;
	keptSoundRevision_ = -1;
	keptVoices_ = -1;
	keptStale_ = false;
	outOfMemory_ = false;
}

const char* Slot::savedName() const {
	if (engine_ != nullptr) {
		const EngineInfo* info = infoOf(kind_);
		return info != nullptr ? info->savedName : "";
	}
	return keptName_ != nullptr ? keptName_ : "";
}

void Slot::loadOrKeep(const char* text, char* owned) {
	delete[] keptRecord_;
	keptRecord_ = nullptr;
	if (loadRecordText(text)) {
		delete[] owned;
		return;
	}
	unread_++;
	keptRecord_ = owned != nullptr ? owned : copyOf(text);
}

void Slot::forgetApplied() {
	for (int32_t& position : applied_) {
		position = kUnset;
	}
}

void Slot::applyControls(std::span<const int32_t, Engine::kControls> positions) {
	if (engine_ == nullptr) {
		return;
	}
	for (int32_t control = 0; control < Engine::kControls; control++) {
		const int32_t position = positions[control];
		if (position == applied_[control]) {
			continue;
		}
		applied_[control] = position;
		if (position == kUnset) {
			engine_->releaseControl(control);
		}
		else {
			engine_->setControl(control, position);
		}
	}
}

const char* Slot::savedRecord(std::span<char> scratch) const {
	if (engine_ != nullptr && keptRecord_ != nullptr && !keptStale_) {
		return keptRecord_; // the record this engine could not read, as the file had it
	}
	if (engine_ != nullptr) {
		return recordText(scratch) != 0 ? scratch.data() : nullptr;
	}
	return keptName_ != nullptr ? keptRecord_ : nullptr;
}

int32_t Slot::savedSoundRevision() const {
	return engine_ != nullptr ? static_cast<int32_t>(engine_->soundRevision()) : keptSoundRevision_;
}

int32_t Slot::savedVoices() const {
	return engine_ != nullptr ? static_cast<int32_t>(engine_->voiceLimit()) : keptVoices_;
}

bool Slot::readTag(const char* name, const char* value) {
	if (name == nullptr || value == nullptr) {
		return engine_ != nullptr;
	}
	if (InAudioRoutine::now() || rendering_) { // the trap: a file isn't read here
		refused_++;
		return engine_ != nullptr;
	}
	if (std::strcmp(name, "hostedEngine") == 0) {
		char* record = keptRecord_; // a record that came before its engine's name
		keptRecord_ = nullptr;
		const Kind kind = kindOfSavedName(value);
		set(kind);
		if (engine_ != nullptr) {
			if (record != nullptr) {
				loadOrKeep(record, record);
			}
		}
		else {
			keptRecord_ = record;
			if (kind != Kind::NONE) {
				outOfMemory_ = true;
			}
			else if (value[0] != 0) {
				keptName_ = copyOf(value);
			}
		}
	}
	else if (std::strcmp(name, "hostedRecord") == 0) {
		if (engine_ != nullptr) {
			loadOrKeep(value, nullptr);
		}
		else {
			delete[] keptRecord_;
			keptRecord_ = copyOf(value);
		}
	}
	else if (engine_ == nullptr && std::strcmp(name, "hostedSoundRevision") == 0) {
		keptSoundRevision_ = static_cast<int32_t>(std::strtol(value, nullptr, 10));
	}
	else if (engine_ == nullptr && std::strcmp(name, "hostedVoices") == 0) {
		keptVoices_ = static_cast<int32_t>(std::strtol(value, nullptr, 10));
	}
	return engine_ != nullptr;
}

void Slot::set(Kind kind) {
	const bool nothingKept = keptName_ == nullptr && keptRecord_ == nullptr;
	if (kind == kind_ && (engine_ != nullptr || kind == Kind::NONE) && nothingKept) {
		return;
	}
	if (InAudioRoutine::now() || rendering_) { // the trap: no making or freeing here
		refused_++;
		return;
	}
	dropKept(); // a sound chosen here: what a file said of an engine this build lacks goes
	if (kind == kind_ && (engine_ != nullptr || kind == Kind::NONE)) {
		return;
	}
	delete engine_;
	engine_ = nullptr;
	kind_ = kind;
	switch (lack_ == Lack::ENGINES ? Kind::NONE : kind) {
	case Kind::NONE:
		break;
	case Kind::FM1_8P:
		engine_ = new (std::nothrow) Fm18p();
		break;
	case Kind::BASS_303:
		engine_ = new (std::nothrow) Open303();
		break;
	case Kind::MINI:
		engine_ = new (std::nothrow) Mini();
		break;
	case Kind::DRUM:
		engine_ = new (std::nothrow) Drum();
		break;
	case Kind::RXL:
		engine_ = new (std::nothrow) Rxl();
		break;
	case Kind::M24:
		engine_ = new (std::nothrow) M24();
		break;
	}
	if (engine_ == nullptr) {
		kind_ = Kind::NONE; // no memory: an empty slot, a plain sound
	}
	forgetApplied();
	settingsLoaded();
}

void Slot::adoptForTest(Engine* made) {
	set(Kind::NONE);
	delete engine_;
	engine_ = made;
	forgetApplied();
	settingsLoaded();
}

void Slot::settingsLoaded() {
	for (int32_t page = 0; page < Engine::kSettingPages; page++) {
		for (int32_t slot = 0; slot < Engine::kSettingsAPage; slot++) {
			loaded_[page][slot] = isSetting(page, slot) ? static_cast<int16_t>(engine_->setting(page, slot)) : 0;
		}
	}
}

bool Slot::setSetting(int32_t page, int32_t slot, int32_t value) {
	if (!isSetting(page, slot) || engine_->settingInfo(page, slot).name[0] == 0) {
		return false;
	}
	const int32_t before = engine_->setting(page, slot);
	engine_->setSetting(page, slot, value);
	if (engine_->setting(page, slot) == before) {
		return false;
	}
	controlsEdited();
	return true;
}

size_t Slot::recordText(std::span<char> text) const {
	uint8_t record[512];
	if (engine_ == nullptr || engine_->maxRecordBytes() > sizeof record) {
		return 0;
	}
	size_t n = engine_->save(record);
	return n == 0 ? 0 : recordToHex(std::span<const uint8_t>(record, n), text);
}

bool Slot::loadRecordText(const char* text) {
	uint8_t record[512];
	if (engine_ == nullptr || text == nullptr) {
		return false;
	}
	size_t n = hexToRecord(text, record);
	if (n == 0 || !engine_->load(std::span<const uint8_t>(record, n))) {
		return false;
	}
	forgetApplied(); // a new record: the engine plays it bare until the controls are applied again
	settingsLoaded();
	return true;
}

} // namespace hosted
