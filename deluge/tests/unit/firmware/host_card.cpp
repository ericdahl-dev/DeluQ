// The SD card below its file system, headless (the headless profile): the disk access FatFs calls (RZA1/diskio.c),
// the card's asynchronous reads of sample clusters (RZA1/sdhi's sd_async.h, done by the card reader, card_reader.h)
// and the card's timer. FatFs itself is built. The card is a disk image file, named by HEADLESS_CARD (e.g. card.img,
// which the run scripts make from a folder); without one, no card is in.
#include "host_card.h"
#include "card_reader.h"
#include "card_write_order.h"
#include "OSLikeStuff/scheduler_api.h"
#include "definitions.h"
#include "extern.h"
#include "host_realtime.h"
#include "host_time.h"
#include "processing/engines/audio_engine.h"
#include "unbuilt.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string_view>
#include <utility>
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
void loadAnyEnqueuedClustersRoutine(void);
extern int pendingGlobalMIDICommandNumClustersWritten;
extern int currentlySearchingForCluster;

namespace {
using host_card::Done;
using host_card::WriteOrder;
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

/// One read or write of the firmware's own, in its own buffer, or a flush of what it wrote: the firmware's thread waits until
/// it is done.
struct Transfer {
	enum class Kind { read, write, flush } kind;
	off_t at;
	BYTE* bytes;
	size_t size;

	/// Whether all of it was read or written, or is on the disk.
	[[nodiscard]] bool run() const {
		if (kind == Kind::flush) {
			return fdatasync(image) == 0;
		}
		return (kind == Kind::write ? pwrite(image, bytes, size, at) : pread(image, bytes, size, at)) == static_cast<ssize_t>(size);
	}
};

/// How long the firmware's thread sleeps at most between two calls of the audio routine while it waits for the card: as
/// long as when it idles (host_main.cpp), so the codec's ring stays full.
constexpr std::chrono::microseconds kBetweenAudio{180};

/// The thread that does the firmware's own reads and writes when they would wait for the disk, so that the firmware's
/// thread can run the audio routine meanwhile: as the SDHI's DMA does on the Deluge. Real-time as the card reader's,
/// and never destroyed either. One transfer at a time.
class OwnTransfers {
public:
	void start(Transfer const& transfer) {
		{
			std::lock_guard const lock(mutex_);
			transfer_ = transfer;
			state_ = State::asked;
			if (!thread_.joinable()) {
				thread_ = std::thread([this] { run(); });
			}
		}
		changed_.notify_all();
	}
	/// Waits for the transfer to end, for kBetweenAudio at most. Whether it has.
	bool ended() {
		host_realtime::aboutToSleep();
		std::unique_lock lock(mutex_);
		return changed_.wait_for(lock, kBetweenAudio, [this] { return state_ == State::ended; });
	}
	/// Once it has ended: whether it was fine.
	bool ok() {
		std::lock_guard const lock(mutex_);
		return ok_;
	}
	void setBefore(std::function<void()> before) {
		std::lock_guard const lock(mutex_);
		before_ = std::move(before);
		watched = before_ != nullptr;
	}
	std::atomic<bool> watched{false}; ///< A test's setBeforeOwnTransfer() is there

private:
	enum class State { idle, asked, ended };
	void run() {
		becomeRealtime();
		std::unique_lock lock(mutex_);
		while (true) {
			changed_.wait(lock, [this] { return state_ == State::asked; });
			state_ = State::idle;
			Transfer const transfer = transfer_;
			std::function<void()> const before = before_;
			lock.unlock();
			if (before) {
				before();
			}
			bool const ok = transfer.run();
			lock.lock();
			ok_ = ok;
			state_ = State::ended;
			changed_.notify_all();
		}
	}
	std::mutex mutex_;
	std::condition_variable changed_;
	State state_ = State::idle;
	Transfer transfer_{};
	bool ok_ = false;
	std::function<void()> before_;
	std::thread thread_;
};
OwnTransfers& ownTransfers() {
	static auto* transfers = new OwnTransfers;
	return *transfers;
}

/// The audio routine once, as routineForSD() runs it (deluge.cpp), and nothing else of what that runs: no pads, buttons,
/// encoders, MIDI in or screen, nor the scheduler's other tasks, which the Deluge runs while it waits for the card. With
/// those let in, a press could read the card in the middle of a read (E259), and an encoder's turns, held back and then
/// handed over as one, took a held clip past the end of the song's clips (PR 149). They wait for the access to end, as
/// they always have here. Nothing at all from inside the audio routine or routineForSD(), or before the scheduler has
/// its tasks: nothing plays yet.
void serveAudio() {
	if (sdRoutineLock || AudioEngine::audioRoutineLocked || AudioEngine::routine_task_id < 0) {
		return;
	}
	sdRoutineLock = true; // as in routineForSD(): what the audio routine asks of the card is queued, not read in there
	AudioEngine::runRoutine();
	sdRoutineLock = false;
}

WriteOrder order;
bool flushesHeld = false; ///< holdFlushes()
std::function<void(Done const&)> recorder;
std::function<bool(uint64_t)> badSectors; ///< setBadSectors()
std::function<bool()> failsNow; ///< setFails()
/// Whether a test has made one of these unreadable.
bool cannotRead(LBA_t sector, UINT count) {
	for (UINT i = 0; badSectors && i < count; i++) {
		if (badSectors(sector + i)) {
			return true;
		}
	}
	return false;
}

// What the firmware wrote put on the disk, on the thread of its own transfers. An eMMC takes some milliseconds, now and then
// a hundred, so the card isn't taken: sample clusters go on being read, by the card reader, and handed over, and the audio
// routine and the MIDI and gate output timer's interrupt run, as they do on the Deluge while it writes its card.
bool flushWaiting() {
	if (failsNow && failsNow()) {
		return false;
	}
	ownTransfers().start({.kind = Transfer::Kind::flush, .at = 0, .bytes = nullptr, .size = 0});
	while (!ownTransfers().ended()) {
		cardReader().kick(); // hands over what was read, and reads what else is asked for
		serveAudio();
		host_time::dispatchInterrupts();
	}
	if (!ownTransfers().ok()) {
		return false;
	}
	order.flushed();
	if (recorder) {
		recorder({.flush = true, .at = 0, .bytes = nullptr, .size = 0});
	}
	return true;
}

// As diskio.c's readSectors() and disk_write(): the card taken from the sample clusters' reads (first letting those
// queued be read, or only the one that is under way), the transfer, and the card given back. The audio routine runs once
// for each access, as in sd_read_sect(), so that a file read a sector at a time keeps it served, and all the while the
// card is waited for.
//
// No time limit, unlike the Deluge's 2 s: a card may never answer, but the host's disk only ever answers
// late, and its read or write can't be taken back. Given up on, a write would fail a save that the disk then completes;
// in the middle of an overwriting save, that left the song without a file of its name.
DRESULT transfer(bool write, BYTE* buff, LBA_t sector, UINT count, bool letClustersLoadFirst) {
	if (image < 0) {
		return RES_NOTRDY;
	}
	if (currentlyAccessingCard != 0) {
		FREEZE_WITH_ERROR(write ? "E258" : "E259");
		return RES_ERROR; // one inside another would mix the two up
	}
	if (failsNow && failsNow()) {
		return RES_ERROR;
	}
	if (write && !flushesHeld && order.flushBefore(sector, count) && !flushWaiting()) {
		return RES_ERROR;
	}
	currentlyAccessingCard = 1;
	if (!letClustersLoadFirst) {
		cardReader().pause();
	}
	serveAudio();
	while (cardReader().busy()) {
		host_realtime::aboutToSleep();
		std::this_thread::sleep_for(kBetweenAudio / 2);
		serveAudio();
	}
	if (letClustersLoadFirst) {
		cardReader().pause();
	}
	cardReader().recover();

	size_t const bytes = (size_t)count * kSectorSize;
	off_t const at = (off_t)sector * kSectorSize;
	// What the host has in memory is read at once, on this thread: nothing to wait for, and nothing handed over.
	iovec const into{.iov_base = buff, .iov_len = bytes};
	bool ok = !write && !ownTransfers().watched && preadv2(image, &into, 1, at, RWF_NOWAIT) == (ssize_t)bytes;
	if (!ok) {
		ownTransfers().start({.kind = write ? Transfer::Kind::write : Transfer::Kind::read, .at = at, .bytes = buff, .size = bytes});
		while (!ownTransfers().ended()) {
			serveAudio();
		}
		ok = ownTransfers().ok();
	}
	ok = ok && (write || !cannotRead(sector, count));
	cardReader().resume();
	currentlyAccessingCard = 0;
	if (write) {
		order.wrote(sector, count); // also if it failed: part of it may be written
		if (recorder && ok) {
			recorder({.flush = false, .at = (uint64_t)at, .bytes = (std::byte const*)buff, .size = bytes});
		}
	}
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
// The card is written as well as read: mounting it, the firmware already writes to its FAT. In an order the disk keeps
// (card_write_order.h).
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
		return flushesHeld || !order.unflushed() || flushWaiting() ? RES_OK : RES_ERROR;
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
void holdFlushes(bool hold) {
	flushesHeld = hold;
}
bool flush() {
	return image < 0 || !order.unflushed() || flushWaiting();
}
bool flushHere() {
	return image < 0 || fdatasync(image) == 0;
}
void setRecorder(std::function<void(Done const&)> to) {
	recorder = std::move(to);
}
void setBadSectors(std::function<bool(uint64_t)> bad) {
	badSectors = std::move(bad);
}
void setFails(std::function<bool()> fails) {
	failsNow = std::move(fails);
}
void setBeforeOwnTransfer(std::function<void()> before) {
	ownTransfers().setBefore(std::move(before));
}
} // namespace host_card
