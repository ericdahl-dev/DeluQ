// The PIC link (serial_ports.h) as the running firmware sees it: the module answers the PIC's start-up handshake,
// and a test peer plugged into a serial port item reaches the firmware's own reads and sends.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "drivers/pic/pic.h"
extern "C" {
#include "RZA1/oled/oled_low_level.h"
#include "drivers/oled/oled.h"
}
#include "definitions.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "serial_ports.h"
#include "serial_test_peer.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <span>
#include <thread>

// deluge.cpp's, which it declares only in extern.h.
extern uint32_t picFirmwareVersion;
extern bool picSaysOLEDPresent;
// The buttons-and-pads task (deluge.cpp's registerTasks()).
void readButtonsAndPadsOnce();

TEST_GROUP(PicLinkBoot){};

// deluge_main() asks the PIC for its firmware version (245) and reads, until 253, the PIC's 245, then a byte holding
// the version in its low 7 bits and whether an OLED is fitted in its top bit (deluge.cpp). The host's PIC is version
// 1, with an OLED: the firmware's display is its OLED.
TEST(PicLinkBoot, StartUpReadsTheVersionTheModuleAnswersWith) {
	bootOnce();
	CHECK_EQUAL(1u, picFirmwareVersion);
	CHECK(picSaysOLEDPresent);
}

// The PIC chip's answer to REQUEST_FIRMWARE_VERSION (245) is waiting the moment the firmware flushes it, before any
// read: start-up checks so, because its read of the answer can wait forever if no answer comes.
TEST(PicLinkBoot, ThePicChipsAnswerWaitsAsSoonAsTheRequestIsFlushed) {
	PIC::requestFirmwareVersion();
	PIC::flush();
	CHECK_EQUAL(3u, serial_ports::picRepliesWaiting());
	std::array<uint8_t, 3> answer{};
	for (auto& byte : answer) {
		uartGetChar(UART_ITEM_PIC, reinterpret_cast<char*>(&byte)); // NOLINT
	}
	CHECK_EQUAL(245, answer[0]);
	CHECK_EQUAL(1 | 128, answer[1]);
	CHECK_EQUAL(253, answer[2]);
	CHECK_EQUAL(0u, serial_ports::picRepliesWaiting());
}

// On the host clock (host_time.h) the fast timer counts once start-up has set it up, so a read of the PIC with nothing
// to read gives up after its timeout, as on the Deluge: start-up's 0x8000 counts of the 33.33 MHz clock / 64 are 63 ms.
TEST(PicLinkBoot, AReadWithNothingToReadGivesUpAfterItsTimeout) {
	bootOnce();
	timespec start{};
	clock_gettime(CLOCK_MONOTONIC, &start);
	auto const response = PIC::read(0x8000);
	timespec end{};
	clock_gettime(CLOCK_MONOTONIC, &end);
	CHECK(response == PIC::Response::NONE);
	double const ms = (end.tv_sec - start.tv_sec) * 1e3 + (end.tv_nsec - start.tv_nsec) * 1e-6;
	CHECK(ms > 50 && ms < 200);
}

// A test peer: a plug in a serial port item, standing for what's at the far end of the Deluge's serial port.
TEST_GROUP(PicLinkPeer){};

// The firmware's bytes for the PIC come out of the TX tap once flushed, and the TX buffer's space (which the firmware
// asks before it sends pad colors) is what the tap hasn't drained yet. SET_LED_ON is 188 + the LED's index (pic.h).
TEST(PicLinkPeer, SpaceInTheTxBufferIsWhatTheTapHasDrained) {
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE, uartGetTxBufferSpace(UART_ITEM_PIC));
	PIC::setLEDOn(3);
	PIC::setLEDOn(4);
	PIC::setLEDOn(5);
	PIC::flush();
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE - 3, uartGetTxBufferSpace(UART_ITEM_PIC));

	std::array<uint8_t, 2> two{};
	auto moved = pic.exchange({}, two);
	CHECK_EQUAL(2u, moved.drained);
	CHECK_EQUAL(188 + 3, two[0]);
	CHECK_EQUAL(188 + 4, two[1]);
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE - 1, uartGetTxBufferSpace(UART_ITEM_PIC));

	std::array<uint8_t, 8> rest{};
	moved = pic.exchange({}, rest);
	CHECK_EQUAL(1u, moved.drained);
	CHECK_EQUAL(188 + 5, rest[0]);
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE, uartGetTxBufferSpace(UART_ITEM_PIC));
}

// A byte queued on the RX side is what the PIC sends for a pad or button (deluge.cpp readButtonsAndPadsUnqueued()):
// the button's own byte for a press (hid/button.h), NEXT_PAD_OFF (252) and the byte for a release. The firmware's
// buttons-and-pads task reads one byte a run.
TEST(PicLinkPeer, BytesQueuedForTheFirmwareReachItsButtonsAndPadsTask) {
	using namespace deluge::hid::button;
	bootOnce();
	serial_ports::Plug pic(serial_ports::Item::pic);
	CHECK_EQUAL(1u, serial_test_peer::press(pic, SHIFT));
	readButtonsAndPadsOnce();
	CHECK(Buttons::isButtonPressed(SHIFT));

	CHECK_EQUAL(2u, serial_test_peer::release(pic, SHIFT));
	readButtonsAndPadsOnce();
	readButtonsAndPadsOnce();
	CHECK_FALSE(Buttons::isButtonPressed(SHIFT));
}

// The firmware puts back the byte it just read when it can't act on it yet, e.g. a press during the card routine
// (deluge.cpp readButtonsAndPadsUnqueued(): uartPutCharBack()), and reads it again next.
TEST(PicLinkPeer, ABytePutBackIsReadAgainBeforeTheNext) {
	serial_ports::Plug pic(serial_ports::Item::pic);
	pic.exchange(std::array<uint8_t, 2>{10, 20}, {});
	char byte = 0;
	CHECK_EQUAL(1, uartGetChar(UART_ITEM_PIC, &byte));
	CHECK_EQUAL(10, byte);
	uartPutCharBack(UART_ITEM_PIC);
	CHECK_EQUAL(1, uartGetChar(UART_ITEM_PIC, &byte));
	CHECK_EQUAL(10, byte);
	CHECK_EQUAL(1, uartGetChar(UART_ITEM_PIC, &byte));
	CHECK_EQUAL(20, byte);
	CHECK_EQUAL(0, uartGetChar(UART_ITEM_PIC, &byte));
}

// The MIDI port is a serial port item too: what the firmware buffers for it (bufferMIDIUart(), as
// MidiEngine::sendSerialMidi() does) comes out of its TX tap once flushed, and what arrives is read with its timing
// (MidiEngine::checkIncomingSerialMidi()).
TEST(PicLinkPeer, TheMidiPortHasItsOwnTapAndQueue) {
	serial_ports::Plug midi(serial_ports::Item::midi);
	serial_test_peer::drainAll(midi, UART_ITEM_MIDI);
	std::array<uint8_t, 8> sent{};
	bufferMIDIUart(0x90);
	bufferMIDIUart(60);
	bufferMIDIUart(100);
	uartFlushIfNotSending(UART_ITEM_MIDI);
	auto moved = midi.exchange(std::array<uint8_t, 1>{0xF8}, sent);
	CHECK_EQUAL(3u, moved.drained);
	CHECK_EQUAL(0x90, sent[0]);
	CHECK_EQUAL(60, sent[1]);
	CHECK_EQUAL(100, sent[2]);

	char byte = 0;
	CHECK(uartGetCharWithTiming(TIMING_CAPTURE_ITEM_MIDI, &byte) != nullptr);
	CHECK_EQUAL(0xF8, (uint8_t)byte);
	CHECK(uartGetCharWithTiming(TIMING_CAPTURE_ITEM_MIDI, &byte) == nullptr);
}

// A far end that doesn't drain never holds the firmware up: once the firmware has sent more than its TX buffer holds,
// the oldest bytes are written over and counted lost, and what's drained is the newest, a buffer less one byte (the
// firmware's formula can't tell a full buffer from an empty one). SET_LED_OFF is 152 + the LED's index (pic.h).
TEST(PicLinkPeer, BytesWrittenOverBeforeTheyAreDrainedAreCountedLost) {
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	std::array<uint8_t, PIC_TX_BUFFER_SIZE> sent{};
	for (int i = 0; i < 1100; i++) {
		PIC::setLEDOff(i % 36);
		if (i % 100 == 99) {
			PIC::flush();
		}
	}
	auto moved = pic.exchange({}, sent);
	CHECK_EQUAL(1100u - (PIC_TX_BUFFER_SIZE - 1), moved.lost);
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE - 1u, moved.drained);
	CHECK_EQUAL(152 + (1100 - 1023) % 36, sent[0]);
	CHECK_EQUAL(152 + 1099 % 36, sent[1022]);
}

// Not every firmware write asks for space first, and it may write over flushed bytes before flushing again. Those
// bytes are counted lost too, never drained as whatever was written over them: here 1000 bytes flushed, then 500 more
// written, which reuse the ring's first 477 slots (and the next one may be mid-write).
TEST(PicLinkPeer, FlushedBytesWrittenOverBeforeTheNextFlushAreCountedLost) {
	serial_ports::Plug midi(serial_ports::Item::midi);
	serial_test_peer::drainAll(midi, UART_ITEM_MIDI);
	for (int i = 0; i < 1000; i++) {
		bufferMIDIUart(1);
	}
	uartFlushIfNotSending(UART_ITEM_MIDI);
	for (int i = 0; i < 500; i++) {
		bufferMIDIUart(2);
	}
	std::array<uint8_t, MIDI_TX_BUFFER_SIZE> sent{};
	auto moved = midi.exchange({}, sent);
	CHECK_EQUAL(1500u - (MIDI_TX_BUFFER_SIZE - 1), moved.lost);
	CHECK_EQUAL(1000u - moved.lost, moved.drained);
	CHECK(std::all_of(sent.begin(), sent.begin() + moved.drained, [](uint8_t b) { return b == 1; }));
	serial_test_peer::drainAll(midi, UART_ITEM_MIDI);
}

// The TX tap counts bytes since start-up in 32 bits, so the count wraps in a long run (2^31 bytes is under 8 days of
// MIDI at 31250 baud, 3125 bytes a second). A far end that keeps up loses nothing as the count passes 2^31 and 2^32.
TEST(PicLinkPeer, AFarEndThatKeepsUpLosesNothingAsTheByteCountPasses2To31And2To32) {
	for (uint32_t const start : {0x80000000u - 600, 0u - 600}) {
		serial_ports::startPositionsAt(serial_ports::Item::midi, start);
		serial_ports::Plug midi(serial_ports::Item::midi);
		for (int round = 0; round < 4; round++) {
			for (int i = 0; i < 300; i++) {
				bufferMIDIUart(static_cast<uint8_t>(round * 300 + i));
			}
			uartFlushIfNotSending(UART_ITEM_MIDI);
			std::array<uint8_t, 512> sent{};
			auto moved = midi.exchange({}, sent);
			CHECK_EQUAL(0u, moved.lost);
			CHECK_EQUAL(300u, moved.drained);
			CHECK_EQUAL(static_cast<uint8_t>(round * 300), sent[0]);
			CHECK_EQUAL(static_cast<uint8_t>(round * 300 + 299), sent[299]);
			CHECK_EQUAL(MIDI_TX_BUFFER_SIZE, uartGetTxBufferSpace(UART_ITEM_MIDI));
		}
	}
}

// The OLED's frames (128x48, 768 bytes as the firmware queues them, enqueueOLEDFrame()) are taken from the PIC's
// plug, the latest since the last take. Each is copied as it's queued, so the firmware's frame queue stays empty and it
// never starts the OLED's select and deselect over the PIC link (oled.cpp sendMainImage(): a frame is queued only when
// the queue is empty and the bus free; oledWaitingForMessage is OLED_MESSAGE_NONE when no acknowledgement is awaited).
TEST(PicLinkPeer, TheLatestOledFrameIsTakenFromThePicsPlug) {
	serial_ports::Plug pic(serial_ports::Item::pic);
	std::array<uint8_t, 768> frame{};
	while (pic.takeFrame(frame)) {
	}
	std::array<uint8_t, 768> first{};
	std::array<uint8_t, 768> second{};
	first[0] = 1;
	second[767] = 2;
	enqueueOLEDFrame(first.data());
	oledRoutine();
	enqueueOLEDFrame(second.data());
	oledRoutine();
	CHECK_EQUAL(oledFrameQueueWritePos, oledFrameQueueReadPos);
	CHECK_FALSE(spiBusCurrentlySending);
	CHECK_EQUAL(OLED_MESSAGE_NONE, oledWaitingForMessage);

	CHECK(pic.takeFrame(frame));
	CHECK(frame == second);
	CHECK_FALSE(pic.takeFrame(frame));
}

// Bytes a plug queued but the firmware hadn't read yet go with the plug: nothing connected sends nothing.
TEST(PicLinkPeer, BytesQueuedButUnreadAreGoneOnceUnplugged) {
	{
		serial_ports::Plug pic(serial_ports::Item::pic);
		CHECK_EQUAL(1u, serial_test_peer::press(pic, 10));
	}
	char byte = 0;
	uint8_t const read = uartGetChar(UART_ITEM_PIC, &byte);
	CHECK_EQUAL(0, read);
}

// Unplugged, the item is back to nothing connected: what the firmware writes is gone at once, flushed or not, so its
// TX buffer always has all its space, as with nothing on the Deluge's serial port.
TEST(PicLinkPeer, UnpluggingLeavesNothingConnected) {
	{
		serial_ports::Plug pic(serial_ports::Item::pic);
		PIC::setLEDOn(1);
		CHECK_EQUAL(PIC_TX_BUFFER_SIZE - 1, uartGetTxBufferSpace(UART_ITEM_PIC));
	}
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE, uartGetTxBufferSpace(UART_ITEM_PIC));
	PIC::setLEDOn(2);
	CHECK_EQUAL(PIC_TX_BUFFER_SIZE, uartGetTxBufferSpace(UART_ITEM_PIC));
}

// The firmware's side and a plug's side on two threads at once, as the surface adapter runs them: each side's bytes
// arrive whole and in order.
TEST_GROUP(PicLinkThreads){};

// Bytes a plug queues from its own thread reach the firmware's reads in order, none twice, none missed.
TEST(PicLinkThreads, BytesQueuedFromAnotherThreadAreReadInOrder) {
	constexpr uint32_t kBytes = 200'000;
	serial_ports::Plug midi(serial_ports::Item::midi);
	std::thread farEnd([&midi] {
		for (uint32_t sent = 0; sent < kBytes;) {
			std::array<uint8_t, 64> chunk{};
			size_t const n = std::min<size_t>(chunk.size(), kBytes - sent);
			for (size_t i = 0; i < n; i++) {
				chunk[i] = static_cast<uint8_t>(sent + i);
			}
			sent += midi.exchange(std::span(chunk).first(n), {}).queued;
		}
	});
	uint32_t read = 0;
	uint32_t outOfOrder = 0;
	while (read < kBytes) {
		char byte = 0;
		if (uartGetChar(UART_ITEM_MIDI, &byte) != 0) {
			outOfOrder += static_cast<uint8_t>(byte) != static_cast<uint8_t>(read) ? 1 : 0;
			read++;
		}
	}
	farEnd.join();
	CHECK_EQUAL(0u, outOfOrder);
	char byte = 0;
	uint8_t const more = uartGetChar(UART_ITEM_MIDI, &byte);
	CHECK_EQUAL(0, more);
}

// The firmware writes and flushes, asking for space first as it does for pad colors, while a plug drains on its own
// thread: every byte is drained once, in order, and none is lost.
TEST(PicLinkThreads, BytesDrainedOnAnotherThreadAreWholeAndInOrder) {
	constexpr uint32_t kBytes = 500'000;
	serial_ports::Plug midi(serial_ports::Item::midi);
	serial_test_peer::drainAll(midi, UART_ITEM_MIDI);
	std::atomic<bool> done{false};
	uint32_t drained = 0;
	uint32_t lost = 0;
	uint32_t outOfOrder = 0;
	std::thread farEnd([&] {
		std::array<uint8_t, 97> chunk{};
		while (true) {
			bool const last = done.load(std::memory_order_acquire);
			auto const moved = midi.exchange({}, chunk);
			lost += moved.lost;
			for (size_t i = 0; i < moved.drained; i++) {
				outOfOrder += chunk[i] != static_cast<uint8_t>(drained + lost + i) ? 1 : 0;
			}
			drained += moved.drained;
			if (last && moved.drained == 0) {
				return;
			}
		}
	});
	for (uint32_t sent = 0; sent < kBytes;) {
		uint32_t const n = std::min<uint32_t>(37, kBytes - sent);
		if (uartGetTxBufferSpace(UART_ITEM_MIDI) > static_cast<int32_t>(n)) {
			for (uint32_t i = 0; i < n; i++) {
				bufferMIDIUart(static_cast<uint8_t>(sent + i));
			}
			uartFlushIfNotSending(UART_ITEM_MIDI);
			sent += n;
		}
	}
	done.store(true, std::memory_order_release);
	farEnd.join();
	CHECK_EQUAL(0u, lost);
	CHECK_EQUAL(kBytes, drained + lost);
	CHECK_EQUAL(0u, outOfOrder);
}

// OLED frames the firmware queues while the PIC's plug takes them on its own thread: each frame taken is one the
// firmware queued, whole (never half of one and half of another), and newer than the last one taken.
TEST(PicLinkThreads, OledFramesTakenOnAnotherThreadAreWholeAndNewer) {
	constexpr uint32_t kFrames = 20'000;
	serial_ports::Plug pic(serial_ports::Item::pic);
	std::atomic<bool> done{false};
	uint32_t taken = 0;
	uint32_t torn = 0;
	uint32_t older = 0;
	std::thread farEnd([&] {
		std::array<uint8_t, 768> frame{};
		uint32_t lastNumber = 0;
		while (true) {
			bool const last = done.load(std::memory_order_acquire);
			if (pic.takeFrame(frame)) {
				// A frame's number is in its first 4 bytes; every other byte is the number's low byte.
				uint32_t number = 0;
				std::memcpy(&number, frame.data(), sizeof number);
				torn += std::all_of(frame.begin() + 4, frame.end(),
				                    [number](uint8_t b) { return b == static_cast<uint8_t>(number); })
				            ? 0
				            : 1;
				older += number <= lastNumber ? 1 : 0;
				lastNumber = number;
				taken++;
			}
			else if (last) {
				return;
			}
		}
	});
	std::array<uint8_t, 768> frame{};
	for (uint32_t number = 1; number <= kFrames; number++) {
		std::memcpy(frame.data(), &number, sizeof number);
		std::fill(frame.begin() + 4, frame.end(), static_cast<uint8_t>(number));
		enqueueOLEDFrame(frame.data());
	}
	done.store(true, std::memory_order_release);
	farEnd.join();
	CHECK(taken > 0);
	CHECK_EQUAL(0u, torn);
	CHECK_EQUAL(0u, older);
}
