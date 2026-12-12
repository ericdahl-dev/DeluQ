// The SD card below its file system, headless (DELUGE_HOST_MAIN_LOOP): the disk access FatFs calls (RZA1/diskio.c),
// the card's asynchronous reads (RZA1/sdhi) and the card's timer. FatFs itself is built.
#include "unbuilt.h"

extern "C" {
#include "RZA1/sdhi/inc/sd_async.h"
#include "diskio.h"
#include "ff.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// Declared by the firmware where it calls it (audio_file_manager.cpp).
DRESULT disk_read_without_streaming_first(BYTE pdrv, BYTE* buff, DWORD sector, UINT count);

// No card is in.
DSTATUS disk_initialize(BYTE /*pdrv*/) {
	return STA_NOINIT | STA_NODISK;
}
DSTATUS disk_status(BYTE /*pdrv*/) {
	return STA_NOINIT | STA_NODISK;
}
DRESULT disk_read(BYTE /*pdrv*/, BYTE* /*buff*/, LBA_t /*sector*/, UINT /*count*/) {
	return RES_NOTRDY;
}
DRESULT disk_read_without_streaming_first(BYTE /*pdrv*/, BYTE* /*buff*/, DWORD /*sector*/, UINT /*count*/) {
	return RES_NOTRDY;
}
DRESULT disk_write(BYTE /*pdrv*/, const BYTE* /*buff*/, LBA_t /*sector*/, UINT /*count*/) {
	return RES_NOTRDY;
}
DRESULT disk_ioctl(BYTE /*pdrv*/, BYTE /*cmd*/, void* /*buff*/) {
	return RES_NOTRDY;
}
DWORD get_fattime(void) {
	unbuiltFirmware();
}
// The card's interrupt-driven reads of sample clusters: set up, and nothing to read with no card in.
void sd_async_init(int /*sd_port*/, SdAsyncNextFn /*next*/, SdAsyncDoneFn /*done*/) {
}
void sd_async_kick(void) {
}
void sd_async_check_timeout(void) {
}
void sd_async_recover(void) {
}
// The card's timeouts, which the firmware's input routine counts down (deluge.cpp's inputRoutine()).
void disk_timerproc(UINT /*msPassed*/) {
}

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
volatile uint32_t sdCardChangeCount = 0;
uint8_t currentlyAccessingCard = 0;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
}
// NOLINTEND(readability-identifier-naming)
