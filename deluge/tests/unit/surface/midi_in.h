// The Push 2's MIDI in, as bytes: a parser that turns the raw byte stream read from the Push 2's port (split anywhere
// across reads) into the messages the surface link takes, three-byte channel messages and whole sysex messages. Pure,
// no I/O. Used from one thread.
#pragma once
#include "surface_core.h"
#include <cstdint>
#include <span>
#include <vector>

namespace surface {

/// Where parsed messages go.
class MidiInSink {
public:
	virtual ~MidiInSink() = default;
	/// A channel message. One with a single data byte (program change, channel pressure) has data2 0.
	virtual void message(MidiMessage message) = 0;
	/// A whole sysex message, F0 to F7.
	virtual void sysex(std::span<uint8_t const> message) = 0;
	/// A system real-time byte (F8 clock to FF), as it comes, even from inside another message. None by default: the
	/// Push 2 sends none the surface wants. USB MIDI in (Dex v6gzc943) takes a keyboard's clock and transport here.
	virtual void realTime(uint8_t /*byte*/) {}
	/// A system common message (F1 MTC quarter frame, F2 song position pointer, F3 song select, F6 tune request), its
	/// missing data bytes 0. None by default.
	virtual void systemCommon(uint8_t /*status*/, uint8_t /*data1*/, uint8_t /*data2*/) {}
};

class MidiInParser {
public:
	MidiInParser() { sysex_.reserve(kMaxSysex); }

	/// The longest sysex message kept, F0 and F7 included; a longer one is dropped whole. The Push 2's longest reply
	/// is the identity reply, 23 bytes (Push 2 doc, Device Inquiry).
	static constexpr size_t kMaxSysex = 256;

	/// The next bytes read, in order.
	void feed(std::span<uint8_t const> bytes, MidiInSink& sink);

	/// Sysex messages dropped: too long, or cut off by a status byte before their F7.
	uint64_t sysexDropped() const { return sysexDropped_; }

private:
	std::vector<uint8_t> sysex_; ///< The sysex message being read, from its F0
	bool inSysex_ = false;
	bool sysexTooLong_ = false;  ///< Whether it has run past kMaxSysex
	uint8_t status_ = 0;     ///< The channel or system common message being read
	uint8_t data_[2]{};      ///< Its data bytes so far
	int dataCount_ = 0;
	uint64_t sysexDropped_ = 0;
};

} // namespace surface
