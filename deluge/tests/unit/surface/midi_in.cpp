#include "midi_in.h"

namespace surface {

void MidiInParser::feed(std::span<uint8_t const> bytes, MidiInSink& sink) {
	for (uint8_t const byte : bytes) {
		if (byte >= 0xF8) {
			continue; // System real time: between any two bytes, part of no message
		}
		if (byte == 0xF0) {
			if (inSysex_) {
				sysexDropped_++; // Cut off by the next one before its F7
			}
			sysex_.assign(1, byte);
			inSysex_ = true;
			sysexTooLong_ = false;
			status_ = 0;
			continue;
		}
		if (byte == 0xF7 && inSysex_) {
			inSysex_ = false;
			if (sysexTooLong_ || sysex_.size() == kMaxSysex) {
				sysexDropped_++;
				continue;
			}
			sysex_.push_back(byte);
			sink.sysex(sysex_);
			continue;
		}
		if (inSysex_ && (byte & 0x80)) {
			inSysex_ = false; // Cut off by a status byte before its F7
			sysexDropped_++;
		}
		if (inSysex_) {
			if (sysex_.size() < kMaxSysex) {
				sysex_.push_back(byte);
			}
			else {
				sysexTooLong_ = true;
			}
			continue;
		}
		if (byte & 0x80) {
			status_ = byte < 0xF0 ? byte : 0; // System common (F1-F7) ends running status; its data bytes are skipped
			dataCount_ = 0;
			continue;
		}
		if (status_ == 0) {
			continue;
		}
		data_[dataCount_++] = byte;
		uint8_t const type = status_ & 0xF0;
		int const length = type == 0xC0 || type == 0xD0 ? 1 : 2; // Program change and channel pressure: one data byte
		if (dataCount_ == length) {
			sink.message({status_, data_[0], length == 2 ? data_[1] : uint8_t(0)});
			dataCount_ = 0;
		}
	}
}

} // namespace surface
