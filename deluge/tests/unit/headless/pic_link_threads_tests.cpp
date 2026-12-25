// The PIC link (serial_ports.h) on two threads at once: the firmware's side (its reads, sends and OLED frames, through
// its own C functions) and a plug's, as the surface adapter runs them. Needs only the serial ports module, not the
// firmware: HeadlessTests runs it, and so does ThreadTests (../../threads), under ThreadSanitizer.
#include "CppUTest/TestHarness.h"
extern "C" {
#include "RZA1/cpu_specific.h" // the host's: no uncached mirror, for bufferMIDIUart()
#include "RZA1/oled/oled_low_level.h"
#include "RZA1/uart/sio_char.h"
#include "drivers/oled/oled.h"
}
#include "definitions.h"
#include "serial_ports.h"
#include "serial_test_peer.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <span>
#include <thread>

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

// What the firmware's thread is told comes next is what it then reads, while another thread queues more.
TEST(PicLinkThreads, WhatComesNextIsWhatIsRead) {
	constexpr int kPairs = 50'000;
	serial_ports::Plug pic(serial_ports::Item::pic);
	std::thread farEnd([&pic] {
		for (int i = 0; i < kPairs; i++) {
			uint8_t const pad = uint8_t(i % 144);
			std::array<uint8_t, 3> const pressAndRelease{pad, 252, pad};
			for (size_t sent = 0; sent < pressAndRelease.size();) {
				sent += pic.exchange(std::span(pressAndRelease).subspan(sent), {}).queued;
			}
		}
	});
	int wrong = 0;
	for (int events = 0; events < 2 * kPairs;) {
		auto const next = serial_ports::picNext();
		if (next == serial_ports::PicEvent::none) {
			continue;
		}
		uint32_t const before = serial_ports::picTaken().count;
		char byte = 0;
		while (serial_ports::picTaken().count == before) {
			uartGetChar(UART_ITEM_PIC, &byte);
		}
		wrong += serial_ports::picTaken().last != next ? 1 : 0;
		events++;
	}
	farEnd.join();
	CHECK_EQUAL(0, wrong);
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
