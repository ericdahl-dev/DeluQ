/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hosted_slot.h"
#include "fm18p_hosted.h"
#include <new>

namespace hosted {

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
