// USB MIDI in's stream for one port (usb_midi_in.h, Dex v6gzc943): raw bytes as a Midihub port gives them, USB-MIDI
// event packets out, as the engine's checkIncomingUsbMidi() reads them from a hosted device's receiveData, and the
// notes held on the port, released when it goes. Pure: no thread, no port, no engine.
//
// Source for the expected packets: Universal Serial Bus Device Class Definition for MIDI Devices 1.0, section 4,
// table 4-1 (Code Index Number): 0x2 two-byte system common, 0x3 three-byte system common, 0x4 sysex starts or
// continues, 0x5 single byte system common or sysex ends with one byte, 0x6 sysex ends with two, 0x7 with three,
// 0x8-0xE the channel message of that high nibble, 0xF single byte (real time). Cable number 0 in the high nibble.
#include "CppUTest/TestHarness.h"
#include "usb_midi_in.h"
#include <type_traits>
#include <vector>

using usb_midi::InStream;
// A port plugged in is a stream made afresh, on the engine's thread as it plays: nothing in one is on the heap.
static_assert(std::is_trivially_copyable_v<surface::MidiInParser>);

namespace {
using Bytes = std::vector<uint8_t>;

/// Everything the stream has, as packets, in batches as the engine would take them (64 bytes each).
Bytes takeAll(InStream& stream) {
	Bytes all;
	uint8_t batch[64];
	for (size_t n; (n = stream.take(batch)) > 0;) {
		all.insert(all.end(), batch, batch + n);
	}
	return all;
}
} // namespace

TEST_GROUP(UsbMidiIn){};

TEST(UsbMidiIn, ANoteOnAndOffAreOnePacketEach) {
	InStream stream;
	Bytes const read{0x90, 0x3C, 0x64, 0x80, 0x3C, 0x40};
	stream.feed(read);
	CHECK((takeAll(stream) == Bytes{0x09, 0x90, 0x3C, 0x64, 0x08, 0x80, 0x3C, 0x40}));
}

// Running status and a note on at velocity 0 go to the engine as note ons; the engine takes velocity 0 as a note off.
TEST(UsbMidiIn, RunningStatusIsSpelledOutInEachPacket) {
	InStream stream;
	Bytes const read{0x91, 0x3C, 0x64, 0x3C, 0x00};
	stream.feed(read);
	CHECK((takeAll(stream) == Bytes{0x09, 0x91, 0x3C, 0x64, 0x09, 0x91, 0x3C, 0x00}));
}

TEST(UsbMidiIn, ProgramChangeAndPitchBendCarryTheirOwnLengths) {
	InStream stream;
	Bytes const read{0xC2, 0x05, 0xE0, 0x00, 0x40};
	stream.feed(read);
	CHECK((takeAll(stream) == Bytes{0x0C, 0xC2, 0x05, 0x00, 0x0E, 0xE0, 0x00, 0x40}));
}

// The engine reads statusType 0xF and "channel" = the low nibble: 8 clock, A start, B continue, C stop, 2 SPP.
TEST(UsbMidiIn, ClockTransportAndSongPositionAreSystemPackets) {
	InStream stream;
	Bytes const read{0xF2, 0x10, 0x00, 0xFA, 0xF8, 0xFC};
	stream.feed(read);
	CHECK((takeAll(stream) == Bytes{0x03, 0xF2, 0x10, 0x00, 0x0F, 0xFA, 0x00, 0x00, 0x0F, 0xF8, 0x00, 0x00, 0x0F, 0xFC,
	                                0x00, 0x00}));
}

// A clock in the middle of a note on comes out first, and the note whole after it.
TEST(UsbMidiIn, AClockInsideANoteOnComesOutAheadOfIt) {
	InStream stream;
	Bytes const read{0x90, 0x3C, 0xF8, 0x64};
	stream.feed(read);
	CHECK((takeAll(stream) == Bytes{0x0F, 0xF8, 0x00, 0x00, 0x09, 0x90, 0x3C, 0x64}));
}

// Each delivery stamps its clocks with one time (timeLastBRDY), so a batch ends after a clock.
TEST(UsbMidiIn, ABatchEndsAfterAClock) {
	InStream stream;
	Bytes const read{0xF8, 0xF8, 0xF8};
	stream.feed(read);
	uint8_t batch[64];
	LONGS_EQUAL(4, stream.take(batch));
	LONGS_EQUAL(4, stream.take(batch));
	LONGS_EQUAL(4, stream.take(batch));
	LONGS_EQUAL(0, stream.take(batch));
}

// A batch is at most 16 packets (64 bytes, the engine's receive size); the rest waits, in order.
TEST(UsbMidiIn, MoreThanSixteenPacketsWaitForTheNextBatch) {
	InStream stream;
	Bytes read;
	for (uint8_t note = 0; note < 20; note++) {
		read.insert(read.end(), {0x90, note, 0x64});
	}
	stream.feed(read);
	uint8_t batch[64];
	LONGS_EQUAL(64, stream.take(batch));
	LONGS_EQUAL(15, batch[62]); // the 16th packet's note: 15
	LONGS_EQUAL(16, stream.take(batch));
	LONGS_EQUAL(16, batch[2]);
}

// Sysex F0 7E 7F 06 01 F7 (identity request, 6 bytes): 0x4 with three, then 0x7 with the last three.
TEST(UsbMidiIn, SysexIsCutIntoStartAndEndPackets) {
	InStream stream;
	Bytes const read{0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
	stream.feed(read);
	CHECK((takeAll(stream) == Bytes{0x04, 0xF0, 0x7E, 0x7F, 0x07, 0x06, 0x01, 0xF7}));
}

TEST(UsbMidiIn, ASysexEndingOnOneOrTwoBytesUsesTheShortEndPackets) {
	InStream stream;
	Bytes const four{0xF0, 0x01, 0x02, 0xF7};
	stream.feed(four);
	CHECK((takeAll(stream) == Bytes{0x04, 0xF0, 0x01, 0x02, 0x05, 0xF7, 0x00, 0x00}));
	Bytes const five{0xF0, 0x01, 0x02, 0x03, 0xF7};
	stream.feed(five);
	CHECK((takeAll(stream) == Bytes{0x04, 0xF0, 0x01, 0x02, 0x06, 0x03, 0xF7, 0x00}));
}

// The port goes with two keys and the pedal down on channel 1, and one key on channel 2 already let go: a note-off for
// each key still down (velocity 64, the engine's default lift), and the pedal up, once.
TEST(UsbMidiIn, ThePortGoingReleasesEachHeldNoteAndThePedalOnce) {
	InStream stream;
	Bytes const read{0x90, 0x3C, 0x64, 0x90, 0x40, 0x50, 0xB0, 0x40, 0x7F, 0x91, 0x30, 0x64, 0x81, 0x30, 0x00};
	stream.feed(read);
	takeAll(stream);
	CHECK(stream.held(0, 0x3C));
	CHECK_FALSE(stream.held(1, 0x30));
	stream.releaseHeld();
	CHECK((takeAll(stream) == Bytes{0x08, 0x80, 0x3C, 0x40, 0x08, 0x80, 0x40, 0x40, 0x0B, 0xB0, 0x40, 0x00}));
	stream.releaseHeld();
	CHECK(takeAll(stream).empty());
}

TEST(UsbMidiIn, NothingHeldNothingReleased) {
	InStream stream;
	Bytes const read{0x90, 0x3C, 0x64, 0x90, 0x3C, 0x00, 0xB0, 0x40, 0x7F, 0xB0, 0x40, 0x00};
	stream.feed(read);
	takeAll(stream);
	stream.releaseHeld();
	CHECK(takeAll(stream).empty());
}

// All notes off (CC123) from the keyboard lets its channel's notes go: nothing to release for them later.
TEST(UsbMidiIn, AllNotesOffFromTheKeyboardForgetsTheChannelsNotes) {
	InStream stream;
	Bytes const read{0x90, 0x3C, 0x64, 0xB0, 0x7B, 0x00};
	stream.feed(read);
	takeAll(stream);
	stream.releaseHeld();
	CHECK(takeAll(stream).empty());
}

// A sysex's packets all come out at its F7, up to 86 of them from one byte: with the stream nearly full, room() stays
// 0 (never wraps round to a huge number), nothing is dropped, and the release of what is held still fits.
TEST(UsbMidiIn, ALongSysexEndingInANearlyFullStreamDropsNothing) {
	InStream stream;
	Bytes const keys{0x90, 0x3C, 0x64, 0x91, 0x40, 0x64};
	stream.feed(keys);
	Bytes sysex{0xF0};
	sysex.resize(255, 0x11); // the longest kept, F7 included: 256
	stream.feed(sysex);      // waits in the parser for its F7: no packet yet
	while (stream.room() > 1) {
		Bytes const clock(stream.room() - 1, 0xF8); // clocks pass through a sysex, a packet each
		stream.feed(clock);
	}
	Bytes const end{0xF7};
	stream.feed(end);
	LONGS_EQUAL(0, stream.room());
	LONGS_EQUAL(0, stream.dropped());
	stream.releaseHeld();
	LONGS_EQUAL(0, stream.dropped());
}
