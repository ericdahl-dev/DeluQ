// The SD card below its file system, headless (the headless profile): the disk access FatFs calls (RZA1/diskio.c),
// the card's asynchronous reads of sample clusters (RZA1/sdhi's sd_async.h, done by the card reader, card_reader.h)
// and the card's timer. FatFs itself is built. The card is a disk image file, named by HEADLESS_CARD (e.g. card.img,
// which the run scripts make from a folder); without one, no card is in.
#include "host_card.h"
#include "card_reader.h"
#include "OSLikeStuff/scheduler_api.h"
#include "definitions.h"
#include "host_realtime.h"
#include "unbuilt.h"
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/uio.h>
#include <thread>
#include <unistd.h>

extern "C" {
#include "RZA1/sdhi/inc/sd_async.h"
#include "RZA1/sdhi/inc/sdif.h"
#include "diskio.h"
#include "ff.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// Declared by the firmware where it calls it (audio_file_manager.cpp).
DRESULT disk_read_without_streaming_first(BYTE pdrv, BYTE* buff, DWORD sector, UINT count);
// The firmware's own, for its card code (deluge.cpp, playback_handler.cpp, ff.c).
void routineForSD(void);
bool yieldingRoutineWithTimeoutForSD(RunCondition until, double timeoutSeconds);
void loadAnyEnqueuedClustersRoutine(void);
extern int pendingGlobalMIDICommandNumClustersWritten;
extern int currentlySearchingForCluster;
extern uint8_t currentlyAccessingCard;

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

// A thread that reads the card made real-time, unless HEADLESS_REALTIME=0 or it isn't allowed. As
// host_audio::makeRealtime(), which the bounce profile (no ALSA) doesn't build.
void becomeRealtime() {
	char const* wanted = std::getenv("HEADLESS_REALTIME");
	if (wanted == nullptr || std::string_view(wanted) != "0") {
		sched_param param{};
		param.sched_priority = host_realtime::kCardReaderPriority;
		pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);
	}
}

// The card reader, reading the image on its thread: real-time (kCardReaderPriority) where that's allowed, unless
// HEADLESS_REALTIME=0, otherwise ordinary. Made at the first use, never destroyed: the firmware never exits.
host_card::CardReader& cardReader() {
	static auto* reader = new host_card::CardReader(
	    [](unsigned char* buff, unsigned long sector, long count) {
		    return readSectors(buff, sector, (UINT)count) == RES_OK ? SD_OK : SD_ERR;
	    },
	    &becomeRealtime);
	return *reader;
}

/// One read or write of the firmware's own. Its bytes are its own too: one the firmware gave up on can still end, later,
/// and fills nothing that is anyone else's by then.
struct Transfer {
	bool write;
	off_t at;
	std::vector<BYTE> bytes;
	std::atomic<bool> done{false};
	bool ok = false;

	void run() {
		auto const size = static_cast<ssize_t>(bytes.size());
		ok = (write ? pwrite(image, bytes.data(), bytes.size(), at) : pread(image, bytes.data(), bytes.size(), at)) == size;
		done.store(true, std::memory_order_release);
	}
};

/// The thread that does the firmware's own reads and writes when they would wait for the disk, so that the firmware's
/// thread needn't: as the SDHI's DMA does on the Deluge. Real-time as the card reader's, and never destroyed either.
class OwnTransfers {
public:
	void start(std::shared_ptr<Transfer> transfer) {
		{
			std::lock_guard const lock(mutex_);
			next_ = std::move(transfer);
			if (!thread_.joinable()) {
				thread_ = std::thread([this] { run(); });
			}
		}
		wake_.notify_one();
	}
	void setBefore(std::function<void()> before) {
		std::lock_guard const lock(mutex_);
		before_ = std::move(before);
		watched = before_ != nullptr;
	}
	std::atomic<bool> watched{false}; ///< A test's setBeforeOwnTransfer() is there

private:
	void run() {
		becomeRealtime();
		while (true) {
			std::shared_ptr<Transfer> transfer;
			std::function<void()> before;
			{
				std::unique_lock lock(mutex_);
				wake_.wait(lock, [this] { return next_ != nullptr; });
				transfer = std::exchange(next_, nullptr);
				before = before_;
			}
			if (before) {
				before();
			}
			transfer->run();
		}
	}
	std::mutex mutex_;
	std::condition_variable wake_;
	std::shared_ptr<Transfer> next_;
	std::function<void()> before_;
	std::thread thread_;
};
OwnTransfers& ownTransfers() {
	static auto* transfers = new OwnTransfers;
	return *transfers;
}

/// Waits until this is so, the audio routine and the rest of what the Deluge runs meanwhile running (deluge.cpp); at most
/// this long. False if it isn't so by then.
bool waitServingAudio(RunCondition until, double seconds) {
	if (yieldingRoutineWithTimeoutForSD(until, seconds)) {
		return true;
	}
	return until(); // from inside an interrupt handler it doesn't wait at all
}
bool asyncReadsIdle() {
	return !cardReader().busy();
}
std::shared_ptr<Transfer> own; ///< The one the firmware waits for
bool ownDone() {
	return own->done.load(std::memory_order_acquire);
}

// As diskio.c's readSectors() and disk_write(): the card taken from the sample clusters' reads (first letting those
// queued be read, or only the one that is under way), the transfer, and the card given back. As sd_read_sect() and its
// wait for the DMA: routineForSD() once, so that a file read a sector at a time keeps the audio routine served, then
// the same while the transfer takes, for 2 s at most.
DRESULT transfer(bool write, BYTE* buff, LBA_t sector, UINT count, bool letClustersLoadFirst) {
	if (image < 0) {
		return RES_NOTRDY;
	}
	if (currentlyAccessingCard != 0) {
		FREEZE_WITH_ERROR(write ? "E258" : "E259");
		return RES_ERROR; // one inside another would mix the two up
	}
	currentlyAccessingCard = 1;
	if (!letClustersLoadFirst) {
		cardReader().pause();
	}
	while (cardReader().busy() && !waitServingAudio(&asyncReadsIdle, 3.0)) {
	}
	if (letClustersLoadFirst) {
		cardReader().pause();
	}
	cardReader().recover();
	routineForSD();

	size_t const bytes = (size_t)count * kSectorSize;
	off_t const at = (off_t)sector * kSectorSize;
	bool ok = false;
	// What the host has in memory is read at once, on this thread: nothing to wait for, and nothing handed over.
	iovec const into{.iov_base = buff, .iov_len = bytes};
	if (!write && !ownTransfers().watched && preadv2(image, &into, 1, at, RWF_NOWAIT) == (ssize_t)bytes) {
		ok = true;
	}
	else {
		own = std::make_shared<Transfer>();
		own->write = write;
		own->at = at;
		own->bytes.resize(bytes);
		if (write) {
			std::memcpy(own->bytes.data(), buff, bytes);
		}
		ownTransfers().start(own);
		ok = waitServingAudio(&ownDone, 2.0) && own->ok;
		if (ok && !write) {
			std::memcpy(buff, own->bytes.data(), bytes);
		}
		own = nullptr;
	}
	cardReader().resume();
	currentlyAccessingCard = 0;
	return ok ? RES_OK : RES_ERROR;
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
	loadAnyEnqueuedClustersRoutine(); // Sample clusters before anything else
	DRESULT const result = transfer(false, buff, sector, count, true);
	if (currentlySearchingForCluster != 0) {
		pendingGlobalMIDICommandNumClustersWritten++;
	}
	return result;
}
DRESULT disk_read_without_streaming_first(BYTE /*pdrv*/, BYTE* buff, DWORD sector, UINT count) {
	return transfer(false, buff, sector, count, false);
}
// The card is written as well as read: mounting it, the firmware already writes to its FAT.
DRESULT disk_write(BYTE /*pdrv*/, const BYTE* buff, LBA_t sector, UINT count) {
	loadAnyEnqueuedClustersRoutine();
	return transfer(true, const_cast<BYTE*>(buff), sector, count, true); // only read from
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
// The card's interrupt-driven reads of sample clusters, by the card reader. A read of a card that isn't in fails.
// No timeout: a read of the image doesn't hang as a card can.
void sd_async_init(int /*sd_port*/, SdAsyncNextFn next, SdAsyncDoneFn done) {
	cardReader().init(next, done);
}
void sd_async_kick(void) {
	cardReader().kick();
}
bool sd_async_busy(void) {
	return cardReader().busy();
}
void sd_async_pause(void) {
	cardReader().pause();
}
void sd_async_resume(void) {
	cardReader().resume();
}
void sd_async_check_timeout(void) {
	cardReader().checkTimeout();
}
void sd_async_recover(void) {
	cardReader().recover();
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

namespace host_card {
void setBeforeOwnTransfer(std::function<void()> before) {
	ownTransfers().setBefore(std::move(before));
}
} // namespace host_card
