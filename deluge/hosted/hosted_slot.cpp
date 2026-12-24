/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hosted_slot.h"
#include "bass303/open303_hosted.h"
#include "fm18p_hosted.h"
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

const char* Slot::savedName() const {
	const EngineInfo* info = engine_ != nullptr ? infoOf(kind_) : nullptr;
	return info != nullptr ? info->savedName : "";
}

bool Slot::readTag(const char* name, const char* value) {
	if (name != nullptr && std::strcmp(name, "hostedEngine") == 0) {
		set(kindOfSavedName(value));
	}
	else if (name != nullptr && std::strcmp(name, "hostedRecord") == 0) {
		loadRecordText(value);
	}
	return engine_ != nullptr;
}

void Slot::set(Kind kind) {
	if (kind == kind_ && (engine_ != nullptr || kind == Kind::NONE)) {
		return;
	}
	if (InAudioRoutine::now() || rendering_) { // the trap: no making or freeing here
		refused_++;
		return;
	}
	delete engine_;
	engine_ = nullptr;
	kind_ = kind;
	switch (kind) {
	case Kind::NONE:
		break;
	case Kind::FM1_8P:
		engine_ = new (std::nothrow) Fm18p();
		break;
	case Kind::BASS_303:
		engine_ = new (std::nothrow) Open303();
		break;
	}
	if (engine_ == nullptr) {
		kind_ = Kind::NONE; // no memory: an empty slot, a plain sound
	}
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
	return n != 0 && engine_->load(std::span<const uint8_t>(record, n));
}

} // namespace hosted
