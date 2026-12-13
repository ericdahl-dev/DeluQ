// The Push 2's MIDI in as bytes (midi_in.h): raw bytes as a read gives them in, messages out.
//
// Sources for the expected values: the MIDI 1.0 Detailed Specification (status and data bytes, running status, system
// real-time and exclusive messages), and the Push 2 doc (as surface_tests.cpp cites it) for what the Push 2 sends.
#include "CppUTest/TestHarness.h"
#include "midi_in.h"
#include <vector>

using surface::MidiInParser;
using surface::MidiMessage;

namespace {
using Bytes = std::vector<uint8_t>;
using Messages = std::vector<MidiMessage>;

/// What the parser gave, in order.
struct Recorded : surface::MidiInSink {
	Messages messages;
	std::vector<Bytes> sysexes;
	void message(MidiMessage m) override { messages.push_back(m); }
	void sysex(std::span<uint8_t const> m) override { sysexes.emplace_back(m.begin(), m.end()); }
};
} // namespace

TEST_GROUP(MidiIn){};

// Push 2 doc, Pads: a press of pad 55 at velocity 100 is 90 37 64.
TEST(MidiIn, ANoteOnInOneReadIsOneMessage) {
	MidiInParser parser;
	Recorded out;
	Bytes const read{0x90, 0x37, 0x64};
	parser.feed(read, out);
	CHECK((out.messages == Messages{{0x90, 55, 100}}));
}

// MIDI 1.0, System Real Time Messages: F8 (clock) to FF may come between any two bytes, even inside a message, and
// change nothing about it. A read may end anywhere: the message is put together across reads.
TEST(MidiIn, RealTimeBytesInsideAMessageSplitAcrossReadsAreSkipped) {
	MidiInParser parser;
	Recorded out;
	Bytes const first{0x90, 0xF8};
	Bytes const second{0x37, 0xFE, 0x64};
	parser.feed(first, out);
	parser.feed(second, out);
	CHECK((out.messages == Messages{{0x90, 55, 100}}));
}

// Push 2 doc, Aftertouch: by default the Push 2 sends channel pressure, D0 and one value byte (MIDI 1.0: program change,
// Cn, has one data byte too). It is a message of its own, with data2 0, and the note on after it is read whole.
TEST(MidiIn, ChannelPressureHasOneDataByte) {
	MidiInParser parser;
	Recorded out;
	Bytes const read{0xD0, 0x40, 0x90, 0x37, 0x64};
	parser.feed(read, out);
	CHECK((out.messages == Messages{{0xD0, 0x40, 0}, {0x90, 55, 100}}));
}

// Push 2 doc, Device Inquiry: its example identity reply, 23 bytes, F0 to F7, here split across two reads. It comes out
// whole, once, and as no channel message.
TEST(MidiIn, ASysexMessageSplitAcrossReadsComesOutWhole) {
	MidiInParser parser;
	Recorded out;
	Bytes const reply{0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x21, 0x1D, 0x67, 0x32, 0x02, 0x00,
	                  0x01, 0x00, 0x2F, 0x00, 0x73, 0x4D, 0x1F, 0x08, 0x00, 0x01, 0xF7};
	parser.feed(std::span(reply).first(9), out);
	parser.feed(std::span(reply).subspan(9), out);
	CHECK((out.sysexes == std::vector<Bytes>{reply}));
	CHECK(out.messages.empty());
}

// A sysex message one byte longer than the parser keeps is dropped whole and counted; what comes after it is read.
TEST(MidiIn, ASysexMessageTooLongIsDroppedAndCounted) {
	MidiInParser parser;
	Recorded out;
	Bytes tooLong(MidiInParser::kMaxSysex + 1, 0x11);
	tooLong.front() = 0xF0;
	tooLong.back() = 0xF7;
	Bytes const after{0x90, 0x37, 0x64};
	parser.feed(tooLong, out);
	parser.feed(after, out);
	CHECK(out.sysexes.empty());
	CHECK_EQUAL(1u, parser.sysexDropped());
	CHECK((out.messages == Messages{{0x90, 55, 100}}));
}

// MIDI 1.0, System Exclusive: any status byte but real time ends a sysex message. One ended that way, with no F7, is
// cut off: dropped and counted, and the status byte starts its own message.
TEST(MidiIn, AStatusByteCutsASysexMessageOff) {
	MidiInParser parser;
	Recorded out;
	Bytes const read{0xF0, 0x00, 0x21, 0x90, 0x37, 0x64};
	parser.feed(read, out);
	CHECK(out.sysexes.empty());
	CHECK_EQUAL(1u, parser.sysexDropped());
	CHECK((out.messages == Messages{{0x90, 55, 100}}));
}

// Bytes that make no channel message are skipped: data bytes before any status (a read that starts mid-message), system
// common messages (MIDI 1.0: F2 song position and its two data bytes, F6 tune request) and an F7 with no sysex open.
// They end running status, and the note on after them is read.
TEST(MidiIn, DataWithNoStatusSystemCommonAndAStrayEndOfSysexAreSkipped) {
	MidiInParser parser;
	Recorded out;
	Bytes const read{0x37, 0x64, 0xF2, 0x01, 0x02, 0xF7, 0xF6, 0x40, 0x90, 0x37, 0x64};
	parser.feed(read, out);
	CHECK((out.messages == Messages{{0x90, 55, 100}}));
	CHECK(out.sysexes.empty());
}

// An F0 while a sysex message is open starts a new one: the open one, cut off with no F7, is dropped and counted, and
// the new one comes out whole.
TEST(MidiIn, AnF0InsideASysexMessageCutsItOffAndStartsANewOne) {
	MidiInParser parser;
	Recorded out;
	Bytes const read{0xF0, 0x00, 0x21, 0xF0, 0x7E, 0x01, 0xF7};
	parser.feed(read, out);
	CHECK((out.sysexes == std::vector<Bytes>{{0xF0, 0x7E, 0x01, 0xF7}}));
	CHECK_EQUAL(1u, parser.sysexDropped());
}
