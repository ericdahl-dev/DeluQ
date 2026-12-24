#include "test_card_image.h"
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

extern "C" {
#include "diskio.h"
#include "ff.h"
}

namespace {
constexpr UINT kSectorSize = 512;
int image = -1;
unsigned diskWrites = 0;
unsigned long diskSectors = 0;
FATFS fs;
time_t heldTime = 0; // holdTime()'s; 0: the host's clock
} // namespace

namespace test_card {
void holdTime(long long seconds) {
	heldTime = time_t(seconds);
}
bool mount(std::string const& path) {
	unmount();
	image = open(path.c_str(), O_RDWR | O_CLOEXEC);
	diskWrites = 0;
	return image >= 0 && f_mount(&fs, "", 1) == FR_OK;
}
void unmount() {
	f_mount(nullptr, "", 0);
	if (image >= 0) {
		close(image);
		image = -1;
	}
}
unsigned writes() {
	return diskWrites;
}
unsigned long sectors() {
	return diskSectors;
}
} // namespace test_card

// The disk FatFs calls, over the image, as host_card.cpp's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// ff.c counts clusters it writes into the firmware's (view.cpp): here, nobody reads it.
int pendingGlobalMIDICommandNumClustersWritten = 0; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
DSTATUS disk_initialize(BYTE /*pdrv*/) {
	return image < 0 ? STA_NOINIT : 0;
}
DSTATUS disk_status(BYTE /*pdrv*/) {
	return image < 0 ? STA_NOINIT : 0;
}
DRESULT disk_read(BYTE /*pdrv*/, BYTE* buff, LBA_t sector, UINT count) {
	diskSectors += count;
	size_t const bytes = (size_t)count * kSectorSize;
	return pread(image, buff, bytes, (off_t)sector * kSectorSize) == (ssize_t)bytes ? RES_OK : RES_ERROR;
}
DRESULT disk_write(BYTE /*pdrv*/, const BYTE* buff, LBA_t sector, UINT count) {
	diskWrites++;
	diskSectors += count;
	size_t const bytes = (size_t)count * kSectorSize;
	return pwrite(image, buff, bytes, (off_t)sector * kSectorSize) == (ssize_t)bytes ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE /*pdrv*/, BYTE cmd, void* buff) {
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
DWORD get_fattime(void) {
	const time_t now = heldTime != 0 ? heldTime : time(nullptr);
	tm local{};
	localtime_r(&now, &local);
	return (DWORD)(local.tm_year - 80) << 25 | (DWORD)(local.tm_mon + 1) << 21 | (DWORD)local.tm_mday << 16
	       | (DWORD)local.tm_hour << 11 | (DWORD)local.tm_min << 5 | (DWORD)(local.tm_sec / 2);
}
}
// NOLINTEND(readability-identifier-naming)
