// The SD card below its file system, headless (DELUGE_HOST_MAIN_LOOP): the disk access FatFs calls (RZA1/diskio.c),
// the card's asynchronous reads (RZA1/sdhi) and the card's timer. FatFs itself is built. The card is a disk image
// file, named by HEADLESS_CARD (e.g. card.img, which the run scripts make from a folder); without one, no card is in.
#include "unbuilt.h"
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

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

namespace {
constexpr UINT kSectorSize = 512;
int image = -1; // the card image, once the card is initialized

DRESULT readSectors(BYTE* buff, LBA_t sector, UINT count) {
	if (image < 0) {
		return RES_NOTRDY;
	}
	const size_t bytes = (size_t)count * kSectorSize;
	return pread(image, buff, bytes, (off_t)sector * kSectorSize) == (ssize_t)bytes ? RES_OK : RES_ERROR;
}
} // namespace

// A card is in when HEADLESS_CARD names one; initializing it opens the image.
DSTATUS disk_initialize(BYTE /*pdrv*/) {
	char const* path = std::getenv("HEADLESS_CARD");
	if (path == nullptr) {
		return STA_NOINIT | STA_NODISK;
	}
	if (image < 0) {
		image = open(path, O_RDWR | O_CLOEXEC);
	}
	return image < 0 ? STA_NOINIT : 0;
}
DSTATUS disk_status(BYTE /*pdrv*/) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return STA_NOINIT | STA_NODISK;
	}
	return image < 0 ? STA_NOINIT : 0;
}
DRESULT disk_read(BYTE /*pdrv*/, BYTE* buff, LBA_t sector, UINT count) {
	return readSectors(buff, sector, count);
}
DRESULT disk_read_without_streaming_first(BYTE /*pdrv*/, BYTE* buff, DWORD sector, UINT count) {
	return readSectors(buff, sector, count);
}
// The card is written as well as read: mounting it, the firmware already writes to its FAT.
DRESULT disk_write(BYTE /*pdrv*/, const BYTE* buff, LBA_t sector, UINT count) {
	if (image < 0) {
		return RES_NOTRDY;
	}
	const size_t bytes = (size_t)count * kSectorSize;
	return pwrite(image, buff, bytes, (off_t)sector * kSectorSize) == (ssize_t)bytes ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE /*pdrv*/, BYTE cmd, void* buff) {
	if (image < 0) {
		return RES_NOTRDY;
	}
	switch (cmd) {
	case CTRL_SYNC:
		return RES_OK;
	case GET_SECTOR_COUNT:
		*static_cast<LBA_t*>(buff) = (LBA_t)(lseek(image, 0, SEEK_END) / kSectorSize);
		return RES_OK;
	case GET_SECTOR_SIZE:
		*static_cast<WORD*>(buff) = kSectorSize;
		return RES_OK;
	case GET_BLOCK_SIZE:
		*static_cast<DWORD*>(buff) = 1;
		return RES_OK;
	default:
		return RES_PARERR;
	}
}
// The time FatFs stamps a file with: the host's clock, in FAT's packed local date and time.
DWORD get_fattime(void) {
	const time_t now = time(nullptr);
	tm local{};
	localtime_r(&now, &local);
	return (DWORD)(local.tm_year - 80) << 25 | (DWORD)(local.tm_mon + 1) << 21 | (DWORD)local.tm_mday << 16
	       | (DWORD)local.tm_hour << 11 | (DWORD)local.tm_min << 5 | (DWORD)(local.tm_sec / 2);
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
