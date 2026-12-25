#include "midi_in.h"

namespace surface {

void MidiInParser::feed(std::span<uint8_t const> bytes, MidiInSink& sink) {
	for (uint8_t const byte : bytes) {
		if (byte >= 0xF8) {
			sink.realTime(byte); // System real time: between any two bytes, part of no message
			continue;
		}
		if (byte == 0xF0) {
			if (inSysex_) {
				sysexDropped_++; // Cut off by the next one before its F7
			}
			sysex_[0] = byte;
			sysexSize_ = 1;
			inSysex_ = true;
			sysexTooLong_ = false;
			status_ = 0;
			continue;
		}
		if (byte == 0xF7 && inSysex_) {
			inSysex_ = false;
			if (sysexTooLong_ || sysexSize_ == kMaxSysex) {
				sysexDropped_++;
				continue;
			}
			sysex_[sysexSize_++] = byte;
			sink.sysex(std::span(sysex_).first(sysexSize_));
			continue;
		}
		if (inSysex_ && (byte & 0x80)) {
			inSysex_ = false; // Cut off by a status byte before its F7
			sysexDropped_++;
		}
		if (inSysex_) {
			if (sysexSize_ < kMaxSysex) {
				sysex_[sysexSize_++] = byte;
			}
			else {
				sysexTooLong_ = true;
			}
			continue;
		}
		if (byte & 0x80) {
			// System common (F1-F7) ends running status: once it is read whole, data bytes with no status are skipped.
			status_ = byte == 0xF4 || byte == 0xF5 || byte == 0xF7 ? 0 : byte; // F4, F5 undefined; F7 a stray end
			dataCount_ = 0;
			if (status_ == 0xF6) { // tune request: no data bytes
				sink.systemCommon(status_, 0, 0);
				status_ = 0;
			}
			continue;
		}
		if (status_ == 0) {
			continue;
		}
		data_[dataCount_++] = byte;
		uint8_t const type = status_ & 0xF0;
		// Program change, channel pressure, MTC quarter frame and song select: one data byte
		int const length = type == 0xC0 || type == 0xD0 || status_ == 0xF1 || status_ == 0xF3 ? 1 : 2;
		if (dataCount_ == length) {
			uint8_t const data2 = length == 2 ? data_[1] : uint8_t(0);
			if (status_ >= 0xF0) {
				sink.systemCommon(status_, data_[0], data2);
				status_ = 0; // no running status for system common
			}
			else {
				sink.message({status_, data_[0], data2});
			}
			dataCount_ = 0;
		}
	}
}

} // namespace surface
