// The PIC link (serial_ports.h) as the running firmware sees it: the module answers the PIC's start-up handshake,
// and a test peer plugged into a serial port item reaches the firmware's own reads and sends.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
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
