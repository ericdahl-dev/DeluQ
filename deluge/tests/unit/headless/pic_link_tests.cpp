// The PIC link (serial_ports.h) as the running firmware sees it: the module answers the PIC's start-up handshake,
// and a test peer plugged into a serial port item reaches the firmware's own reads and sends.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "drivers/pic/pic.h"
#include "serial_ports.h"
#include <array>
#include <cstdint>

// deluge.cpp's, which it declares only in extern.h.
extern uint32_t picFirmwareVersion;
extern bool picSaysOLEDPresent;

TEST_GROUP(PicLinkBoot){};

// deluge_main() asks the PIC for its firmware version (245) and reads, until 253, the PIC's 245, then a byte holding
// the version in its low 7 bits and whether an OLED is fitted in its top bit (deluge.cpp). The host's PIC is version
// 1, with an OLED: the firmware's display is its OLED.
TEST(PicLinkBoot, StartUpReadsTheVersionTheModuleAnswersWith) {
	bootOnce();
	CHECK_EQUAL(1u, picFirmwareVersion);
	CHECK(picSaysOLEDPresent);
}

// A test peer: a plug in a serial port item, standing for what's at the far end of the Deluge's serial port.
TEST_GROUP(PicLinkPeer){};

// The firmware's bytes for the PIC come out of the TX tap once flushed, and the TX buffer's space (which the firmware
// asks before it sends pad colors) is what the tap hasn't drained yet. SET_LED_ON is 188 + the LED's index (pic.h).
TEST(PicLinkPeer, SpaceInTheTxBufferIsWhatTheTapHasDrained) {
	serial_ports::Plug pic(serial_ports::Item::pic);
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
