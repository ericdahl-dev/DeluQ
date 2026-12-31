#include "share_sync.h"
#include "cut_off.h"
#include "damaged_text.h"
#include "replace_file.h"
#include "sample_cut_off.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fcntl.h>
#include <future>
#include <iterator>
#include <map>
#include <pthread.h>
#include <semaphore.h>
#include <sys/stat.h>
#include <thread>
#include <utility>
#include <unistd.h>
#include <unordered_map>

extern "C" {
#include "diskio.h"
#include "ff.h"
}

namespace share_sync {

uint64_t hashMore(uint64_t hash, void const* data, size_t size) {
	auto const* bytes = static_cast<unsigned char const*>(data);
	for (size_t i = 0; i < size; i++) {
		hash = (hash ^ bytes[i]) * 0x100000001B3ull;
	}
	return hash;
}

namespace {
int64_t systemNowNs() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch())
	    .count();
}

std::string parentOf(std::string const& path) {
	size_t const slash = path.rfind('/');
	return slash == std::string::npos ? std::string() : path.substr(0, slash);
}
std::string nameOf(std::string const& path) {
	size_t const slash = path.rfind('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}
std::string join(std::string const& folder, std::string const& name) {
	return folder.empty() ? name : folder + "/" + name;
}

bool endsWithBak(std::string const& name) {
	return name.size() >= 4 && key(name.substr(name.size() - 4)) == ".BAK";
}
/// Left out of the sync on both sides, unreported: hidden files (ours among them), .bak files, Windows' junk.
bool leftOut(std::string const& name) {
	std::string const upper = key(name);
	return name.starts_with('.') || endsWithBak(name) || upper == "THUMBS.DB" || upper == "DESKTOP.INI";
}

// ---- The share: plain files.

int64_t mtimeNs(struct stat const& st) {
	return int64_t(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
}

/// Opens each folder from the one already checked. A link or a file in the way never serves as a folder.
int openShareFolder(int root, std::string_view path, bool make = false) {
	int fd = fcntl(root, F_DUPFD_CLOEXEC, 0);
	while (fd >= 0 && !path.empty()) {
		size_t const slash = path.find('/');
		std::string const part(path.substr(0, slash));
		int next = openat(fd, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (next < 0 && errno == ENOENT && make && (mkdirat(fd, part.c_str(), 0775) == 0 || errno == EEXIST)) {
			next = openat(fd, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		}
		close(fd);
		fd = next;
		path.remove_prefix(slash == std::string_view::npos ? path.size() : slash + 1);
	}
	return fd;
}

int openShareFile(int root, std::string const& path) {
	int const folder = openShareFolder(root, parentOf(path));
	if (folder < 0) {
		return -1;
	}
	int const fd = openat(folder, nameOf(path).c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	close(folder);
	return fd;
}

/// Whether someone has the file open to write, a computer that copies it in by way of Samba among them: then the kernel
/// refuses a read lease on it. False too where it gives none (another's file, or a file system without): its time must do.
bool beingWritten(int fd) {
	// Opened to write while we have the lease, for a moment, sends a signal: SIGIO, which would end the program, if not this
	// one, which is ignored.
	if (fcntl(fd, F_SETSIG, SIGURG) != 0) {
		return false;
	}
	if (fcntl(fd, F_SETLEASE, F_RDLCK) != 0) {
		return errno == EAGAIN;
	}
	fcntl(fd, F_SETLEASE, F_UNLCK);
	return false;
}

/// Whether this is what the firmware saves as text: a song, a preset, a pattern or a device definition.
bool isText(std::string const& path) {
	std::string const upper = key(path);
	return upper.ends_with(".XML") || upper.ends_with(".JSON");
}

constexpr std::string_view kNothing{" \t\r\n\0", 5}; ///< What a text has around it, at most
constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";

/// Bytes looked through a piece, where the song may be playing: as many as its loader does (damaged_text.h).
constexpr size_t kLookAPiece = 4096;

/// What a text is worth, as it is fed.
class TextLook {
public:
	/// In doubt a text isn't good: what it replaces is looked at then too. Cut: its end is missing, or it never began.
	enum class Worth : uint8_t { good, doubtful, cut, damaged };

	void feed(std::string_view piece) {
		size_t const mark = size_ == 0 && piece.starts_with(kByteOrderMark) ? kByteOrderMark.size() : 0;
		if (first_ == 0) {
			size_t const at = piece.find_first_not_of(kNothing, mark);
			zerosFirst_ = zerosFirst_ || piece.substr(0, at).contains('\0');
			first_ = at == std::string_view::npos ? char(0) : piece[at];
		}
		for (size_t at = 0; !element_ && at < piece.size(); at++) {
			char const c = piece[at];
			element_ = last_ == '<' && c != '?' && c != '!' && !kNothing.contains(c);
			last_ = c;
		}
		if (size_t const at = piece.find_last_not_of(kNothing); at != std::string_view::npos) {
			last_ = piece[at];
			end_ = size_ + at + 1;
		}
		size_ += piece.size();
		text_.feed(piece);
	}
	[[nodiscard]] bool good() const {
		bool const ends = first_ == '<' ? element_ && last_ == '>' : first_ == '{' && last_ == '}';
		return ends && !zerosFirst_ && !text_.holed() && text_.look() == hosted::Look::whole;
	}
	/// read(offset, to, size) reads the file that was fed, for its two ends: twice 1 KiB at most, as what follows the text,
	/// however long, is known to be nothing. Patterns and device definitions, which cut_off.h doesn't know, are told by their
	/// elements.
	template <typename Read>
	[[nodiscard]] Worth worth(Read&& read) const {
		bool const markup = first_ == '<';
		if (text_.holed() && (markup || first_ == '{')) {
			return Worth::damaged;
		}
		if (first_ == 0) {
			return zerosFirst_ ? Worth::damaged : Worth::cut;
		}
		if ((markup && (!element_ || text_.unfinished())) || hosted::cutOff(end_, read)) {
			return Worth::cut;
		}
		return good() ? Worth::good : Worth::doubtful;
	}

private:
	hosted::DamagedText text_;
	uint64_t size_ = 0;
	uint64_t end_ = 0; ///< Behind its last character
	char first_ = 0;   ///< Its first and last characters
	char last_ = 0;
	bool element_ = false; ///< One has begun
	bool zerosFirst_ = false;
};

/// What a whole file of the share, or its stage there, is worth. A copy into the share that broke off, as its computer went
/// away, isn't told by its time, nor has anybody it open by then. A sample is good, or cut.
TextLook::Worth worthOf(int fd, std::string const& path, std::optional<TextLook> const& look) {
	auto const read = [fd](uint64_t offset, char* to, size_t size) {
		return pread(fd, to, size, off_t(offset)) == ssize_t(size);
	};
	if (look) {
		return look->worth(read);
	}
	std::string const upper = key(path);
	bool const sample = upper.ends_with(".WAV") || upper.ends_with(".AIF") || upper.ends_with(".AIFF"); // the engine's
	struct stat st{};
	bool const cut = sample && fstat(fd, &st) == 0 && hosted::sampleCutOff(uint64_t(st.st_size), read);
	return cut ? TextLook::Worth::cut : TextLook::Worth::good;
}

/// A stage of our own, even if a stopped sync left one or a client used the name.
int openStage(int folder, std::string& name) {
	constexpr int flags = O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
	name = kStageName;
	int fd = openat(folder, name.c_str(), flags, 0664);
	if (fd < 0 && errno == EEXIST) {
		static std::atomic<unsigned> next{0};
		name += "." + std::to_string(getpid()) + "." + std::to_string(next.fetch_add(1, std::memory_order_relaxed));
		fd = openat(folder, name.c_str(), flags, 0664);
	}
	if (fd < 0) {
		name.clear();
	}
	return fd;
}

// ---- The card: FatFs.

/// FAT's packed local date and time, in ns since the epoch.
int64_t fatTimeNs(uint32_t fatTime) {
	tm local{};
	local.tm_year = int((fatTime >> 25) & 0x7F) + 80;
	local.tm_mon = int((fatTime >> 21) & 0x0F) - 1;
	local.tm_mday = int((fatTime >> 16) & 0x1F);
	local.tm_hour = int((fatTime >> 11) & 0x1F);
	local.tm_min = int((fatTime >> 5) & 0x3F);
	local.tm_sec = int(fatTime & 0x1F) * 2;
	local.tm_isdst = -1;
	return int64_t(mktime(&local)) * 1'000'000'000;
}

uint32_t fatTimeOf(FILINFO const& info) {
	return uint32_t(info.fdate) << 16 | info.ftime;
}

CardFile cardFile(std::string const& path, FILINFO const& info) {
	uint32_t const fatTime = uint32_t(info.fdate) << 16 | info.ftime;
	return {.path = path, .size = info.fsize, .fatTime = fatTime, .mtimeNs = fatTimeNs(fatTime),
	        .written = (info.fattrib & AM_ARC) != 0};
}

/// Creates the card's folders down to this one.
bool makeCardFolders(std::string const& folder) {
	size_t start = 0;
	while (start < folder.size()) {
		size_t end = folder.find('/', start);
		if (end == std::string::npos) {
			end = folder.size();
		}
		FRESULT const made = f_mkdir(folder.substr(0, end).c_str());
		if (made != FR_OK && made != FR_EXIST) {
			return false;
		}
		start = end + 1;
	}
	return true;
}

std::optional<uint64_t> cardFreeBytes() {
	DWORD clusters = 0;
	FATFS* fs = nullptr;
	if (f_getfree("", &clusters, &fs) != FR_OK) {
		return std::nullopt;
	}
	return uint64_t(clusters) * fs->csize * 512;
}

std::string timestamp() {
	time_t const now = time(nullptr);
	tm local{};
	localtime_r(&now, &local);
	char text[32];
	strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &local);
	return text;
}

std::string readWhole(int folder, char const* file) {
	std::string out;
	int const fd = openat(folder, file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		return out;
	}
	struct stat st{};
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		close(fd);
		return out;
	}
	char buffer[8192];
	for (ssize_t n; (n = read(fd, buffer, sizeof(buffer))) > 0;) {
		out.append(buffer, size_t(n));
	}
	close(fd);
	return out;
}

/// A name for a file's nth .bak: A.XML.bak, A.XML.1.bak...
std::string bakName(std::string const& name, unsigned n) {
	return name + (n == 0 ? "" : "." + std::to_string(n)) + ".bak";
}

/// Writes a whole file in the share, under the temporary name, then into place.
bool writeWhole(int folder, char const* file, std::string const& content) {
	std::string temp;
	int const fd = openStage(folder, temp);
	if (fd < 0) {
		return false;
	}
	bool ok = write(fd, content.data(), content.size()) == ssize_t(content.size());
	ok = close(fd) == 0 && ok;
	if (ok && renameat(folder, temp.c_str(), folder, file) == 0) {
		return true;
	}
	unlinkat(folder, temp.c_str(), 0);
	return false;
}
} // namespace

std::optional<uint32_t> cardSerial() {
	DWORD clusters = 0;
	FATFS* fs = nullptr;
	if (f_getfree("", &clusters, &fs) != FR_OK) {
		return std::nullopt;
	}
	BYTE sector[512];
	if (disk_read(fs->pdrv, sector, fs->volbase, 1) != RES_OK) {
		return std::nullopt;
	}
	size_t const at = fs->fs_type == FS_FAT32 ? 0x43 : 0x27; // BS_VolID32, BS_VolID
	return uint32_t(sector[at]) | uint32_t(sector[at + 1]) << 8 | uint32_t(sector[at + 2]) << 16
	       | uint32_t(sector[at + 3]) << 24;
}

namespace {
/// Marks the card as one the engine has started on. Before the first save on it, so at the end of the first sync that may
/// write the card: the start-up's, which the song's loading waits for. False: it has no mark.
bool markCardStarted() {
	FILINFO info{};
	FIL file{};
	return f_stat(kStartedName, &info) == FR_OK
	       || (f_open(&file, kStartedName, FA_CREATE_NEW | FA_WRITE) == FR_OK && f_close(&file) == FR_OK);
}
} // namespace

void removeCardLeftovers() {
	for (char const* folder : kFolders) {
		std::vector<std::string> folders{folder};
		while (!folders.empty()) {
			std::string const here = folders.back();
			folders.pop_back();
			DIR dir{};
			if (f_opendir(&dir, here.c_str()) != FR_OK) {
				continue;
			}
			FILINFO info{};
			bool leftover = false;
			while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
				if ((info.fattrib & AM_DIR) != 0) {
					folders.push_back(join(here, info.fname));
				}
				else if (std::strcmp(info.fname, kTempName) == 0) {
					leftover = true;
				}
			}
			f_closedir(&dir);
			if (leftover) {
				f_unlink(join(here, kTempName).c_str());
			}
		}
	}
}

// ---- The executor.

namespace {
// A piece is short on the UNO Q too, some 0.2 ms: the engine's audio routine runs only between two (share_sync_engine.cpp).
constexpr size_t kEntriesAPiece = 8; ///< Folder entries listed a piece
constexpr size_t kGroupsAPiece = 8;  ///< Paths planned a piece
constexpr size_t kManifestReadAPiece = 1024; ///< Bytes of the manifest read a piece: some ten lines
constexpr size_t kReleasedAPiece = 16; ///< Entries of each list given back a piece

enum class Outcome : uint8_t {
	more,    ///< Not finished: another piece
	done,    ///< In place
	failed,  ///< Something went wrong: in the log
	full,    ///< The card is full
	changed, ///< The source, or the file it would replace, changed since the listing: the next sync takes it
	busy,    ///< The source is still being written
	inUse,   ///< The engine has loaded the file it would replace
	damaged, ///< The source is, for certain
	cut,     ///< The source's end is missing
	backup,  ///< Ready to replace a good file, which is to be kept as .bak first
};

bool sameShare(struct stat const& st, uint64_t size, int64_t mtime) {
	return S_ISREG(st.st_mode) && uint64_t(st.st_size) == size && mtimeNs(st) == mtime;
}
bool sameShareInode(struct stat const& a, struct stat const& b) {
	return a.st_dev == b.st_dev && a.st_ino == b.st_ino && sameShare(a, uint64_t(b.st_size), mtimeNs(b));
}
bool sameShareVersion(struct stat const& a, struct stat const& b) {
	return sameShareInode(a, b) && a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}
bool sameCard(FILINFO const& info, uint64_t size, uint32_t fatTime) {
	return (info.fattrib & AM_DIR) == 0 && info.fsize == size && fatTimeOf(info) == fatTime;
}

/// A card file held open across pieces, read from where it was. A FIL stays good between pieces unless the firmware
/// remounts the card (StorageManager::initSD calls f_mount, which clears the volume; FatFs's validate() then refuses
/// every FIL and DIR opened before, FR_INVALID_OBJECT): then it is opened again, and found its place (f_lseek).
FRESULT readHeld(FIL& file, bool& open, std::string const& path, uint64_t offset, void* buffer, size_t size,
                 UINT& got) {
	got = 0;
	FRESULT r = open ? f_read(&file, buffer, UINT(size), &got) : FR_INVALID_OBJECT;
	if (r == FR_INVALID_OBJECT) {
		open = false;
		r = f_open(&file, path.c_str(), FA_READ);
		if (r != FR_OK) {
			return r;
		}
		open = true;
		r = f_lseek(&file, FSIZE_t(offset));
		if (r == FR_OK) {
			r = f_read(&file, buffer, UINT(size), &got);
		}
	}
	return r;
}

/// The same for writing: each piece is synced (the directory entry has the size), so nothing is lost to a remount.
FRESULT writeHeld(FIL& file, bool& open, std::string const& path, uint64_t offset, void const* data, UINT size,
                  UINT& written) {
	written = 0;
	FRESULT r = open ? f_write(&file, data, size, &written) : FR_INVALID_OBJECT;
	if (r == FR_INVALID_OBJECT) {
		open = false;
		r = f_open(&file, path.c_str(), FA_WRITE | FA_OPEN_EXISTING);
		if (r != FR_OK) {
			return r;
		}
		open = true;
		r = f_size(&file) == offset ? f_lseek(&file, FSIZE_t(offset)) : FR_INT_ERR;
		if (r == FR_OK) {
			r = f_write(&file, data, size, &written);
		}
	}
	if (r == FR_OK && written == size) {
		r = f_sync(&file);
	}
	return r;
}

constexpr char const* kNotMarked = "couldn't mark the card as started on: a save made before a sync has written its record "
                                   "may be taken for the deploy's";

bool ready(std::future<bool>& f) {
	return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
std::future<bool> flushLater(int fd) {
	return std::async(std::launch::async, [fd] { return fdatasync(fd) == 0; });
}

/// The backup's name and the chain of folders to it must be on disk before the card can lose its old file.
std::future<bool> flushBakLater(int root, int folder, std::string path, int existing = -1) {
	return std::async(std::launch::async, [root, folder, path = std::move(path), existing]() mutable {
		if (existing >= 0) {
			bool const flushed = fdatasync(existing) == 0;
			close(existing);
			if (!flushed) {
				return false;
			}
		}
		struct stat child{};
		if (fstat(folder, &child) != 0 || fsync(folder) != 0) {
			return false;
		}
		while (!path.empty()) {
			std::string const name = nameOf(path);
			path = parentOf(path);
			int const parent = openShareFolder(root, path);
			if (parent < 0) {
				return false;
			}
			struct stat linked{};
			bool const flushed = fstatat(parent, name.c_str(), &linked, AT_SYMLINK_NOFOLLOW) == 0
			                     && linked.st_dev == child.st_dev && linked.st_ino == child.st_ino
			                     && fstat(parent, &child) == 0 && fsync(parent) == 0;
			close(parent);
			if (!flushed) {
				return false;
			}
		}
		return true;
	});
}

enum class Kept : uint8_t { more, named, same, failed };

/// A file under a temporary name in one of the share's folders, on its way to be a .bak: unless what is in it is there
/// already, as the file itself, a .bak of it, or the card's.
struct Keep {
	int folder = -1;      ///< Not closed here
	std::string temp;     ///< In the folder
	std::string name;     ///< The file it is a version of
	std::string cardPath; ///< The card's, if that is to be looked at
	bool compare = true;  ///< False: it may be written yet
	unsigned at = 0;      ///< What is looked at next: the file itself, the card's, then the .baks
	int own = -1;
	int other = -1; ///< The one it is compared with, if that is the share's
	struct stat otherWas{};
	FIL card{};
	bool cardOpen = false;
	uint64_t offset = 0;
	uint64_t size = 0;      ///< Its own
	std::string mine;       ///< The next of it, read to be compared with the card's: that is the next piece
	bool mineRead = false;
	bool handedOver = false; ///< State::handedOver, for its caller
	std::optional<Kept> ended; ///< What became of it, until its caller has seen to that
	std::string kept; ///< Its .bak's name, or that of the file with the same in it (which other has open, if the share's)

	/// Whether its next piece is the card's, not the share's (State::shareNext).
	[[nodiscard]] bool cardNext() const { return !ended && (cardOpen ? mineRead : at == 1); }
	void closeOther() {
		if (other >= 0) {
			close(std::exchange(other, -1));
		}
		if (cardOpen) {
			f_close(&card);
			cardOpen = false;
		}
		offset = 0;
		mineRead = false;
	}
	void closeAll() {
		closeOther();
		if (own >= 0) {
			close(std::exchange(own, -1));
		}
	}
};
/// One name tried, or one piece compared: two reads.
Kept keepPiece(Keep& k) {
	auto const next = [&k] {
		k.closeOther();
		k.at++;
		return Kept::more;
	};
	if (k.other >= 0 || k.cardOpen) {
		if (!k.mineRead) {
			k.mine.resize(kLookAPiece);
			ssize_t const got = pread(k.own, k.mine.data(), k.mine.size(), off_t(k.offset));
			k.mine.resize(size_t(std::max<ssize_t>(got, 0)));
			k.mineRead = true;
			if (k.cardOpen) {
				// One that can't be read ends short of its size: not the same (below)
				k.handedOver = true;
				return Kept::more;
			}
		}
		k.mineRead = false;
		char theirs[kLookAPiece];
		ssize_t const size = ssize_t(k.mine.size());
		ssize_t otherSize = -1;
		if (k.cardOpen) {
			UINT got = 0;
			otherSize = readHeld(k.card, k.cardOpen, k.cardPath, k.offset, theirs, sizeof(theirs), got) == FR_OK ? got : -1;
		}
		else {
			otherSize = pread(k.other, theirs, sizeof(theirs), off_t(k.offset));
		}
		if (size != otherSize || std::memcmp(k.mine.data(), theirs, size_t(size)) != 0
		    || (size == 0 && k.offset != k.size)) {
			return next();
		}
		if (size > 0) {
			k.offset += uint64_t(size);
			return Kept::more;
		}
		struct stat now{};
		bool const still = k.cardOpen || (fstatat(k.folder, k.kept.c_str(), &now, AT_SYMLINK_NOFOLLOW) == 0
		                                  && sameShareVersion(now, k.otherWas));
		return still ? Kept::same : next();
	}
	if (k.at == 1) {
		FILINFO info{};
		if (!k.compare || k.cardPath.empty() || f_stat(k.cardPath.c_str(), &info) != FR_OK
		    || info.fsize != k.size || f_open(&k.card, k.cardPath.c_str(), FA_READ) != FR_OK) {
			return next();
		}
		k.cardOpen = true;
		k.kept = k.name;
		return Kept::more;
	}
	struct stat mine{};
	if (k.own < 0) {
		k.own = openat(k.folder, k.temp.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	}
	if (k.own < 0 || fstat(k.own, &mine) != 0) {
		return Kept::failed;
	}
	k.size = uint64_t(mine.st_size);
	k.kept = k.at == 0 ? k.name : bakName(k.name, k.at - 2);
	if (fstatat(k.folder, k.kept.c_str(), &k.otherWas, AT_SYMLINK_NOFOLLOW) == 0) {
		if (!k.compare || !S_ISREG(k.otherWas.st_mode) || k.otherWas.st_size != mine.st_size) {
			return next();
		}
		k.other = openat(k.folder, k.kept.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		return k.other < 0 ? next() : Kept::more;
	}
	if (errno != ENOENT) {
		return Kept::failed;
	}
	if (k.at == 0) {
		return next();
	}
	if (renameat2(k.folder, k.temp.c_str(), k.folder, k.kept.c_str(), RENAME_NOREPLACE) == 0) {
		return Kept::named;
	}
	return errno == EEXIST ? Kept::more : Kept::failed; // a client took the name just now
}

/// The manifest's temporary file flushed, closed and renamed over the old one, then the folder flushed: the renames on the
/// share's disk too (its journal keeps them in order: the copies' before this). Whether it is in place; if not, the
/// temporary file is gone. Off the firmware's thread, all of it: replacing the old file took longest, 1 ms on the UNO Q.
std::future<bool> placeManifestLater(int fd, std::string temp, int folder, std::function<bool()> flushCard) {
	return std::async(std::launch::async, [fd, temp = std::move(temp), folder,
	                                       flushCard = std::move(flushCard)] {
		// The card first: the manifest never says a copy is there that a power cut could take back.
		bool const flushed = (!flushCard || flushCard()) && fdatasync(fd) == 0;
		bool const closed = close(fd) == 0;
		if (!flushed || !closed || renameat(folder, temp.c_str(), folder, kManifestName) != 0) {
			unlinkat(folder, temp.c_str(), 0);
			return false;
		}
		fsync(folder);
		return true;
	});
}

/// The lines at the end of the share's log, which keeps its newest half when it grows past its limit.
void addToLog(int folder, std::vector<std::string> const& lines) {
	std::string log = readWhole(folder, kLogName);
	for (auto const& line : lines) {
		log += line + "\n";
	}
	if (log.size() > kLogLimit) { // from a line's start
		size_t cut = log.size() - kLogLimit / 2;
		size_t const line = log.find('\n', cut);
		cut = line == std::string::npos ? log.size() : line + 1;
		log = log.substr(cut);
	}
	writeWhole(folder, kLogName, log);
}
} // namespace

namespace {
/// The thread of the share's file calls (Options::ownShareThread), one for all syncs: what one that was dropped leaves is
/// done before the next one's first call. It is made with the first call and never ends, so nobody waits for a share that
/// hangs. No locks: the firmware's thread, which is real-time, never waits for this one, which isn't (ADR 0009).
class ShareThread {
public:
	static void post(std::function<void()> call) {
		if (instance == nullptr) {
			instance = new ShareThread; // the firmware's thread only
			// A process made by fork() has no thread but the one that called it.
			static int const forgotten = pthread_atfork(nullptr, nullptr, [] { instance = nullptr; });
			(void)forgotten;
		}
		auto* const job = new Job{.call = std::move(call), .before = instance->last_.load(std::memory_order_relaxed)};
		while (!instance->last_.compare_exchange_weak(job->before, job, std::memory_order_release,
		                                              std::memory_order_relaxed)) {}
		sem_post(&instance->posted_);
	}

private:
	struct Job {
		std::function<void()> call;
		Job* before;
	};
	ShareThread() {
		sem_init(&posted_, 0, 0);
		std::thread([this] { run(); }).detach();
	}
	[[noreturn]] void run() {
		while (true) {
			while (sem_wait(&posted_) != 0) {} // a signal's
			Job* oldest = nullptr;
			for (Job* job = last_.exchange(nullptr, std::memory_order_acquire); job != nullptr;) {
				oldest = std::exchange(job, std::exchange(job->before, oldest));
			}
			while (oldest != nullptr) {
				std::unique_ptr<Job> const job(std::exchange(oldest, oldest->before));
				job->call();
			}
		}
	}
	static inline ShareThread* instance = nullptr;
	std::atomic<Job*> last_{nullptr};
	sem_t posted_{};
};
constexpr std::chrono::microseconds kAwayLook{50}; ///< How often a step looks whether the share's call is back
} // namespace

/// While one lives, what is written to the card isn't flushed by itself: a temporary file's making, which needs it once.
class CardFlushesHeld {
public:
	explicit CardFlushesHeld(Options const& options) : options_(options) { hold(true); }
	~CardFlushesHeld() { hold(false); }
	CardFlushesHeld(CardFlushesHeld const&) = delete;
	CardFlushesHeld& operator=(CardFlushesHeld const&) = delete;

private:
	void hold(bool on) {
		if (options_.holdCardFlushes) {
			options_.holdCardFlushes(on);
		}
	}
	Options const& options_;
};

/// One copy in progress: from one side to the other, a chunk a piece.
struct Transfer {
	bool toCard = false;
	bool bak = false;           ///< The card's old file kept in the share as .bak, before the share's is copied over it
	std::string from;           ///< The source's path (the share's, relative to its root, or the card's)
	std::string to;             ///< Where it goes, the same way
	uint64_t size = 0;          ///< The source as listed: its size, and its time
	int64_t fromMtimeNs = 0;    ///<   (a share file)
	uint32_t fromFatTime = 0;   ///<   (a card file)
	bool targetThere = false;   ///< The file it replaces, as listed: whether there is one, its size and time
	uint64_t targetSize = 0;
	uint32_t targetFatTime = 0;
	bool keepBak = false;       ///< Keep the file we replace
	uint64_t offset = 0;
	uint64_t hash = kHashStart;
	bool started = false;
	/// The second half of a piece is next: the share's calls and the card's in one are made in two (State::shareNext).
	bool half = false;
	ssize_t got = 0;            ///< What the first half read into the buffer
	TextLook::Worth worth = TextLook::Worth::good; ///< Onto the card: the source's
	/// Onto the card, after the last chunk, a directory lookup or so a piece (each reads the folder: long in a big one).
	/// Judging, on either side: the source may be damaged, so the file it replaces is looked at.
	enum class Stage : uint8_t { copying, judging, whole, placed } stage = Stage::copying;
	std::optional<TextLook> look{}; ///< Of the source, if it is a text and not on its way to a .bak
	bool setAside = false;      ///< Into the share: damaged, so it becomes a .bak, and the share's file stays
	TextLook oldLook;           ///< Of the file it replaces, and how far that is read
	uint64_t oldOffset = 0;
	int oldFd = -1;
	FIL oldCard{};
	bool oldCardOpen = false;
	bool checked = false;       ///< Into the share: flushed, and the card's file still the one listed
	int shareFd = -1;           ///< The share's side, open across pieces: its source, or its temporary file
	int shareFolder = -1;       ///< Into the share: the checked folder for all writes and renames
	std::string temp;           ///< Our temporary file (if any) in that folder
	bool displaced = false;     ///< The temporary name now holds the share's old file, never cleaned up on failure
	Keep keep;                  ///< That file, or the copy (bak), as it becomes a .bak
	struct stat shareWas {};    ///< Onto the card: the source as the copy began
	FIL card{};                 ///< The card's side, the same way
	bool cardOpen = false;
	uint64_t writesAtStart = 0; ///< Options::cardWrites of the card source, when the copy began
	uint64_t writesAtListing = 0; ///< Options::cardWrites of the card's file (source or target), when it was listed
	std::future<bool> flushed;  ///< Into the share: the copy on the share's disk before it goes into place
	std::future<bool> bakFlushed; ///< The card's .bak and its name on disk before the card's original goes
	// In place: both sides as they then are, for the manifest.
	uint64_t shareSize = 0;
	int64_t shareMtimeNs = 0;
	uint64_t cardSize = 0;
	uint32_t cardFatTime = 0;
};

static void closeShare(Transfer& t) {
	t.keep.closeAll();
	for (auto* const job : {&t.flushed, &t.bakFlushed}) {
		if (job->valid()) {
			job->wait();
		}
	}
	for (int* const fd : {&t.shareFd, &t.oldFd}) {
		if (*fd >= 0) {
			close(std::exchange(*fd, -1));
		}
	}
	if (t.shareFolder >= 0) {
		if (!t.temp.empty() && !t.displaced) {
			unlinkat(t.shareFolder, t.temp.c_str(), 0);
		}
		close(std::exchange(t.shareFolder, -1));
	}
}

struct Sync::State {
	Options options;
	bool exportOnly = false;
	std::vector<std::string> exportPaths;
	Result result;

	enum class Phase : uint8_t {
		start,
		unshared, ///< There is no share folder
		loading,  ///< The manifest read, some lines a piece
		loaded,   ///< The card looked at, whether it is the last sync's
		listing,  ///< Both sides listed, some entries a piece
		bringing, ///< What a sync that was cut short left in the share brought back, a name or a chunk a piece
		needing,  ///< What to hash worked out, some paths a piece
		hashing,  ///< A chunk a piece
		planning, ///< Some paths a piece
		acting,   ///< A chunk a piece
		writing,  ///< The manifest written, some lines a piece, then put in place
		clearing, ///< The card's files it left the same on both sides marked as not written since, one a piece
		finishing,
		releasing, ///< What it worked with given back, some files a piece: result is complete
		done
	} phase = Phase::start;
	Manifest manifest;
	std::string manifestText; ///< Of the manifest, what is read and not yet taken in, or the lines to be written next
	int manifestReadFd = -1;  ///< The manifest, while it is read
	bool manifestBegun = false; ///< Its first line taken in
	int shareRootFd = -1;
	std::string manifestTemp;
	size_t manifestAt = 0;    ///< The files written (writing)
	int manifestFd = -1;      ///< Its temporary file, while it is written
	bool manifestOk = true;
	std::future<bool> manifestPlaced; ///< placeManifestLater()'s
	std::future<bool> logWritten;
	uint32_t serial = 0;
	bool newCard = false;  ///< A card the last sync didn't see (share_sync_plan.h)
	bool noLastSync = false; ///< Input::noLastSync
	std::optional<uint32_t> cardStarted; ///< Input::cardStarted
	int64_t listedAt = 0;
	// The lists of all files are deques: a vector moves all it has to a bigger block now and then, in one piece.
	std::deque<ShareFile> share;
	std::deque<struct stat> shareListed;
	std::deque<CardFile> card;
	std::deque<uint64_t> cardWritesListed; ///< Options::cardWrites of each of card, as it was listed
	std::set<std::string> inUse;
	/// The share's spelling of each component, including folders and entries we can't copy.
	struct ShareName {
		std::string name;
		bool clash = false;
	};
	std::map<std::string, ShareName> shareNames;
	std::set<std::string> exportFolders;
	size_t exporting = 0;

	/// Both sides' files by key: the planner's unit.
	struct Group {
		std::string key;
		std::optional<size_t> share;
		std::optional<size_t> card;
	};
	std::unordered_map<std::string, size_t> groupAt;
	std::deque<Group> groups;
	size_t grouped = 0; ///< Groups done (needing, planning)

	// Listing: the folders still to list ([on the card, path]), and the one open.
	std::vector<std::pair<bool, std::string>> toList;
	bool listOpen = false;
	bool listingCard = false;
	std::string listPath;
	size_t listRead = 0;
	DIR cardDir{};
	std::deque<std::pair<std::string, std::string>> leftovers; ///< Temporary files found in the share: folder, name
	Keep bringing;
	std::filesystem::directory_iterator shareDir;

	// Hashes still to work out: [side (true: card), path]
	std::deque<std::pair<bool, std::string>> toHash;
	size_t hashing = 0;
	uint64_t hashOffset = 0;
	uint64_t hashValue = kHashStart;
	int hashFd = -1;
	FIL hashFile{};
	bool hashFileOpen = false;

	/// A card file as the manifest has it now, whose archive attribute is still set (CardFile::written).
	struct Settled {
		std::string path;
		uint64_t size;
		uint32_t fatTime;
		uint64_t writes; ///< Options::cardWrites when it was listed
	};
	std::deque<Settled> settled;

	std::deque<Action> actions;
	size_t acting = 0;
	std::vector<Transfer> transfers; ///< The current action's, in order (a .bak first, then the copy)
	bool actionBegun = false;
	/// Before a copy begins, the share's file: whether somebody writes it, or its end is missing.
	struct Seen {
		bool busy = false;
		bool cut = false;
	};
	std::optional<Seen> seen;
	std::optional<Outcome> outcome; ///< Of the current transfer, until its files are closed and it is seen to
	std::vector<char> buffer;

	/// A piece was ended early, since what follows it is the other side's. Without a thread for the share it goes on at once.
	bool handedOver = false;
	bool away = false;              ///< A piece is on the share's thread: all here but this and what follows is that thread's
	std::atomic<bool> back{false};  ///< It is done
	bool sentNow = false;           ///< In this step
	std::chrono::steady_clock::time_point sentAt;
	bool waits = false;             ///< run(): there is nothing else to do

	std::string root(std::string const& path) const { return join(options.shareRoot, path); }
	int64_t now() const { return options.nowNs ? options.nowNs() : systemNowNs(); }
	/// Whether the engine has loaded this card file, or something that plays from it.
	bool loaded(std::string const& path) const {
		return (options.inUse && options.inUse().contains(key(path))) || (options.streams && options.streams(path));
	}
	uint64_t writesTo(std::string const& path) const { return options.cardWrites ? options.cardWrites(key(path)) : 0; }
	void log(std::string const& line) { result.log.push_back(timestamp() + " " + line); }
	void fail(std::string const& line) {
		result.failed = true;
		log("FAILED " + line);
	}

	Group& groupFor(std::string const& k) {
		auto const [at, added] = groupAt.try_emplace(k, groups.size());
		if (added) {
			groups.push_back({.key = k});
		}
		return groups[at->second];
	}
	void addShare(std::string const& path, struct stat const& st) {
		share.push_back({.path = path, .size = uint64_t(st.st_size), .mtimeNs = mtimeNs(st)});
		shareListed.push_back(st);
		groupFor(key(path)).share = share.size() - 1;
	}
	/// In the piece that read the file's folder entry: the engine writes the card on this thread, between pieces, so its
	/// count is the one the entry goes with.
	void addCard(CardFile file) {
		cardWritesListed.push_back(writesTo(file.path));
		card.push_back(std::move(file));
		groupFor(key(card.back().path)).card = card.size() - 1;
	}
	ShareFile* shareOf(std::string const& k) {
		auto const at = groupAt.find(k);
		return at == groupAt.end() || !groups[at->second].share ? nullptr : &share[*groups[at->second].share];
	}
	struct stat const& shareStat(std::string const& k) const {
		return shareListed[*groups[groupAt.at(k)].share];
	}
	CardFile* cardOf(std::string const& k) {
		auto const at = groupAt.find(k);
		return at == groupAt.end() || !groups[at->second].card ? nullptr : &card[*groups[at->second].card];
	}
	bool shareClash(std::string k) const {
		for (; !k.empty(); k = parentOf(k)) {
			if (auto const at = shareNames.find(k); at != shareNames.end() && at->second.clash) {
				return true;
			}
		}
		return false;
	}
	/// A card path's name in the share: every part already there as the share names it.
	std::string sharePathOf(std::string const& path) const {
		std::string out;
		for (size_t start = 0; start < path.size();) {
			size_t end = path.find('/', start);
			end = end == std::string::npos ? path.size() : end;
			auto const at = shareNames.find(key(std::string_view(path).substr(0, end)));
			out = join(out, at == shareNames.end() ? path.substr(start, end - start) : at->second.name);
			start = end + 1;
		}
		return out;
	}
	/// A share path's name on the card: its synced folder as the card names it.
	static std::string cardPathOf(std::string const& path) {
		size_t const slash = path.find('/');
		return slash == std::string::npos ? key(path) : key(path.substr(0, slash)) + path.substr(slash);
	}
	/// The groups [from, to) as the planner takes them.
	void subset(size_t from, size_t to, std::vector<ShareFile>& s, std::vector<CardFile>& c) const {
		for (size_t i = from; i < to; i++) {
			if (shareClash(groups[i].key)) {
				continue;
			}
			if (groups[i].share) {
				s.push_back(share[*groups[i].share]);
			}
			if (groups[i].card) {
				c.push_back(card[*groups[i].card]);
			}
		}
	}

	~State();
	bool shareNext() const;
	bool shareNext(Transfer const& t) const;
	void piece();
	bool cameBack();
	/// Whether a flush in the background has ended. The share's thread waits for it.
	bool ended(std::future<bool>& flush) const {
		if (options.ownShareThread) {
			flush.wait();
		}
		return ready(flush);
	}
	Outcome half(Transfer& t) {
		t.half = handedOver = true;
		return Outcome::more;
	}

	void begin();
	void loadPiece();
	void listStart();
	void listPiece();
	void needPiece();
	void hashPiece();
	bool hashFilePiece(bool onCard, std::string const& path);
	void planPiece();
	void actPiece();
	Seen look(Action const& action);
	bool toBeRead(Action const& action) const;
	bool beginAction(Action const& action);
	Outcome transferPiece(Transfer& t);
	Outcome startToCard(Transfer& t, std::string const& folder, std::string const& temp);
	Outcome readShare(Transfer& t);
	Outcome pieceToCard(Transfer& t, std::string const& temp);
	Outcome startToShare(Transfer& t, std::string const& folder);
	Outcome pieceToShare(Transfer& t);
	Outcome publishToShare(Transfer& t);
	Outcome keepOld(Transfer& t);
	bool judgeOld(Transfer& t);
	void bringPiece();
	void closeCard(Transfer& t);
	void forgetIfSaved(Transfer const& t);
	void stillNew(Action const& action);
	void skipCutOff(std::string const& path) {
		result.skippedCutOff++;
		log("skipped " + path + ": cut off, its end is missing (copy it into the folder again)");
	}
	void endAction(Action const& action, Transfer const* done);
	void writePiece();
	void clearPiece();
	void finish();
	void releasePiece();
};

Sync::Sync(Options options) : state_(std::make_unique<State>()) {
	state_->options = std::move(options);
	state_->buffer.resize(state_->options.chunkBytes);
}

Sync::Sync(Options options, std::vector<std::string> cardPaths) : Sync(std::move(options)) {
	state_->exportOnly = true;
	state_->options.writeCard = false;
	state_->exportPaths = std::move(cardPaths);
}

// Stopped part way: the share's temporary files go. The card's, a copy cut short (synced a chunk at a time, so the
// card stays whole), go at the next start (removeCardLeftovers): this isn't the firmware's thread, or needn't be.
Sync::State::~State() {
	for (auto* const job : {&manifestPlaced, &logWritten}) {
		if (job->valid()) {
			job->wait();
		}
	}
	if (manifestFd >= 0) {
		close(manifestFd);
		unlinkat(shareRootFd, manifestTemp.c_str(), 0);
	}
	if (manifestReadFd >= 0) {
		close(manifestReadFd);
	}
	if (hashFd >= 0) {
		close(hashFd);
	}
	for (auto& t : transfers) {
		closeShare(t);
	}
	bringing.cardOpen = false; // only read: FatFs has nothing to close
	bringing.closeAll();
	if (bringing.folder >= 0) {
		close(bringing.folder);
	}
	if (shareRootFd >= 0) {
		close(shareRootFd);
	}
}

Sync::~Sync() {
	if (state_->options.ownShareThread) { // after the call that is away, if one is: nobody waits for it
		ShareThread::post([state = state_.release()] { delete state; });
	}
}

bool Sync::waitForShare(std::chrono::milliseconds limit) {
	auto const reached = std::make_shared<std::promise<void>>(); // the thread's too: it may come to it after we gave up
	ShareThread::post([reached] { reached->set_value(); });
	return reached->get_future().wait_for(limit) == std::future_status::ready;
}

bool Sync::done() const {
	return !state_->away && state_->phase == State::Phase::done;
}
Result const& Sync::result() const {
	return state_->result;
}

bool Sync::step(std::function<bool()> const& timeUp) {
	State& s = *state_;
	s.sentNow = false;
	do {
		if (s.away) {
			if (!s.cameBack()) {
				if (!s.sentNow && s.options.ownShareThread && !s.waits) {
					return false; // slow: looked for once a step
				}
				continue;
			}
		}
		if (s.options.ownShareThread && s.shareNext()) {
			s.away = s.sentNow = true;
			s.sentAt = std::chrono::steady_clock::now();
			s.back.store(false, std::memory_order_relaxed);
			ShareThread::post([&s] {
				s.piece();
				s.back.store(true, std::memory_order_release);
			});
			continue;
		}
		do {
			s.handedOver = false;
			s.piece();
		} while (s.handedOver && !s.options.ownShareThread);
	} while ((s.away || s.phase != State::Phase::done) && !timeUp());
	return done();
}

void Sync::run() {
	state_->waits = true;
	step([] { return false; });
	state_->waits = false;
}

bool Sync::run(std::chrono::milliseconds callLimit, std::chrono::milliseconds limit) {
	State& s = *state_;
	auto const from = std::chrono::steady_clock::now();
	s.sentAt = from; // one that is away already has its time from here on
	s.waits = true;
	step([&] {
		auto const now = std::chrono::steady_clock::now();
		return now - from >= limit || (s.away && now - s.sentAt >= callLimit);
	});
	s.waits = false;
	return done();
}

/// Whether the piece on the share's thread is done. If not, some of the time until then has gone by.
bool Sync::State::cameBack() {
	if (!back.load(std::memory_order_acquire)) {
		if (sentNow || waits) {
			std::this_thread::sleep_for(kAwayLook);
		}
		if (!back.load(std::memory_order_acquire)) {
			return false;
		}
	}
	away = false;
	return true;
}

/// Whether the next piece only makes the share's file calls, which may take as long as they like, and none of the card's or
/// the engine's (Options), which are the firmware's thread's. Every piece is one or the other, or neither.
bool Sync::State::shareNext() const {
	switch (phase) {
	case Phase::start:
	case Phase::loading:
	case Phase::writing:
		return true;
	case Phase::listing:
		return exporting >= exportPaths.size() && (listOpen ? !listingCard : !toList.empty() && !toList.back().first);
	case Phase::bringing:
		return !bringing.cardNext();
	case Phase::hashing:
		return hashing < toHash.size() && !toHash[hashing].first;
	case Phase::acting: {
		if (acting >= actions.size()) {
			return false;
		}
		Action const& action = actions[acting];
		if (action.op != Op::toCard && action.op != Op::toShare) {
			return false;
		}
		if (!actionBegun) {
			if (toBeRead(action)) { // the file it replaces
				return action.op == Op::toShare;
			}
			return !seen;
		}
		if (outcome) {
			return *outcome != Outcome::backup && !transfers.front().half;
		}
		return shareNext(transfers.front());
	}
	case Phase::finishing:
		return logWritten.valid();
	default:
		return false;
	}
}

bool Sync::State::shareNext(Transfer const& t) const {
	using Stage = Transfer::Stage;
	if (!t.started) {
		return !t.half;
	}
	if (t.toCard) {
		return (t.stage == Stage::copying || t.stage == Stage::whole) && !t.half;
	}
	if (t.bakFlushed.valid()) {
		return true;
	}
	if (t.displaced) {
		return !t.keep.cardNext();
	}
	if (t.stage == Stage::judging) {
		return true;
	}
	if (t.flushed.valid()) {
		return true;
	}
	if (t.checked) {
		return t.half && !(t.bak && t.keep.cardNext());
	}
	return t.shareFd < 0 ? !t.half : t.half;
}

void Sync::State::piece() {
	switch (phase) {
	case Phase::start:
		return begin();
	case Phase::unshared:
		if (!exportOnly && options.writeCard && !markCardStarted()) {
			log(kNotMarked);
		}
		result.noShare = true;
		result.done = true;
		phase = Phase::done;
		return;
	case Phase::loading:
		return loadPiece();
	case Phase::loaded:
		return listStart();
	case Phase::listing:
		return listPiece();
	case Phase::bringing:
		return bringPiece();
	case Phase::needing:
		return needPiece();
	case Phase::hashing:
		return hashPiece();
	case Phase::planning:
		return planPiece();
	case Phase::acting:
		return actPiece();
	case Phase::writing:
		return writePiece();
	case Phase::clearing:
		return clearPiece();
	case Phase::finishing:
		return finish();
	case Phase::releasing:
		return releasePiece();
	case Phase::done:
		return;
	}
}

void Sync::State::begin() {
	while (options.shareRoot.size() > 1 && options.shareRoot.back() == '/') {
		options.shareRoot.pop_back();
	}
	shareRootFd = open(options.shareRoot.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (shareRootFd < 0) {
		phase = Phase::unshared;
		handedOver = true;
		return;
	}
	manifestReadFd = openat(shareRootFd, kManifestName, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	struct stat st{};
	if (manifestReadFd >= 0 && (fstat(manifestReadFd, &st) != 0 || !S_ISREG(st.st_mode))) {
		close(std::exchange(manifestReadFd, -1)); // as if there were none
	}
	phase = Phase::loading;
}

void Sync::State::loadPiece() {
	char some[kManifestReadAPiece];
	ssize_t const got = manifestReadFd < 0 ? 0 : read(manifestReadFd, some, sizeof(some));
	manifestText.append(some, size_t(std::max<ssize_t>(got, 0)));
	bool ended = got <= 0;
	size_t at = 0;
	while (at < manifestText.size()) {
		size_t end = manifestText.find('\n', at);
		if (end == std::string::npos) {
			if (!ended) {
				break; // the rest of this line comes with the next piece
			}
			end = manifestText.size();
		}
		bool const first = !std::exchange(manifestBegun, true);
		if (!manifest.readLine(std::string_view(manifestText).substr(at, end - at), first)) {
			manifest = {}; // not a manifest of ours: as if there were none
			ended = true;
			break;
		}
		at = end + 1;
	}
	manifestText.erase(0, at);
	if (ended) {
		if (manifestReadFd >= 0) {
			close(std::exchange(manifestReadFd, -1));
		}
		manifestText.clear();
		phase = Phase::loaded;
		handedOver = true;
	}
}

void Sync::State::listStart() {
	serial = cardSerial().value_or(0);
	newCard = manifest.cardSerial.has_value() && *manifest.cardSerial != serial;
	listedAt = now();
	if (exportOnly) {
		// Only these paths, and the manifest's card serial is kept: an export never decides the card is new.
		noLastSync = newCard;
		serial = manifest.cardSerial.value_or(serial);
		newCard = false;
	}
	else {
		FILINFO info{};
		if (newCard && f_stat(kStartedName, &info) == FR_OK) {
			cardStarted = fatTimeOf(info);
			noLastSync = true;
		}
		if (options.inUse) {
			inUse = options.inUse();
		}
		for (char const* folder : kFolders) {
			toList.emplace_back(true, folder);
		}
	}
	toList.emplace_back(false, ""); // The share's root first, before either side's synced folders.
	phase = Phase::listing;
}

void Sync::State::listPiece() {
	if (exporting < exportPaths.size()) {
		auto const& path = exportPaths[exporting++];
		FILINFO info{};
		if (f_stat(path.c_str(), &info) != FR_OK) { // a save that waited for this try, deleted since
			result.gone++;
			log("skipped " + path + ": no longer on the card");
		}
		else if ((info.fattrib & AM_DIR) == 0 && !cardOf(key(path))) {
			addCard(cardFile(path, info));
			if (fatName(path)) {
				for (std::string folder = parentOf(key(path)); !folder.empty(); folder = parentOf(folder)) {
					exportFolders.insert(folder);
				}
			}
		}
		return;
	}
	if (!listOpen) {
		if (toList.empty()) {
			phase = Phase::bringing;
			return;
		}
		auto [onCard, path] = std::move(toList.back());
		toList.pop_back();
		listingCard = onCard;
		listPath = std::move(path);
		listRead = 0;
		if (onCard) {
			listOpen = f_opendir(&cardDir, listPath.c_str()) == FR_OK;
		}
		else if (!shareClash(key(listPath))) {
			std::error_code error;
			shareDir = std::filesystem::directory_iterator(root(listPath), error);
			listOpen = !error;
			if (error) {
				fail("listing the share's " + listPath);
				phase = Phase::finishing; // no plan from half a listing
			}
		}
		return;
	}
	for (size_t n = 0; n < kEntriesAPiece; n++) {
		if (listingCard) {
			FILINFO info{};
			FRESULT r = f_readdir(&cardDir, &info);
			if (r == FR_INVALID_OBJECT) { // remounted since the last piece (readHeld): open again, past what was read
				r = f_opendir(&cardDir, listPath.c_str());
				for (size_t i = 0; r == FR_OK && i <= listRead; i++) {
					r = f_readdir(&cardDir, &info);
				}
			}
			if (r != FR_OK) {
				fail("listing the card's " + listPath);
				phase = Phase::finishing; // no plan from half a listing
				return;
			}
			if (info.fname[0] == '\0') {
				f_closedir(&cardDir);
				listOpen = false;
				return;
			}
			listRead++;
			std::string const name = info.fname;
			if (leftOut(name)) {
				continue;
			}
			std::string const path = join(listPath, name);
			if ((info.fattrib & AM_DIR) != 0) {
				if (key(name) != "TEMP") { // the firmware's recordings not yet saved with a song
					toList.emplace_back(true, path);
				}
			}
			else {
				addCard(cardFile(path, info));
			}
		}
		else {
			if (shareDir == std::filesystem::directory_iterator()) {
				if (listPath.empty() && !exportOnly) {
					for (char const* folder : kFolders) {
						if (!shareNames.contains(folder)) {
							mkdirat(shareRootFd, folder, 0775); // somewhere to drop the first file
						}
					}
				}
				listOpen = false;
				return;
			}
			std::string const name = shareDir->path().filename().string();
			std::error_code error;
			shareDir.increment(error);
			if (error) {
				fail("listing the share's " + listPath);
				phase = Phase::finishing;
				return;
			}
			if (leftOut(name)) {
				if (!listPath.empty() && options.writeShare && name.starts_with(".deluq-sync.")) {
					leftovers.emplace_back(listPath, name);
				}
				continue;
			}
			std::string const path = join(listPath, name);
			struct stat st{};
			std::string const k = key(path);
			if (listPath.empty() && std::find(std::begin(kFolders), std::end(kFolders), k) == std::end(kFolders)) {
				continue;
			}
			if (exportOnly && !exportFolders.contains(k) && !cardOf(k)) {
				continue;
			}
			auto const [at, added] = shareNames.try_emplace(k, ShareName{.name = name});
			if (!added) {
				if (name != at->second.name) {
					if (!at->second.clash) {
						result.skippedBadName++;
					}
					at->second.clash = true;
					log("skipped " + join(listPath, at->second.name) + " and " + path + ": names differ only in case");
				}
				continue;
			}
			if (lstat(root(path).c_str(), &st) != 0) { // a link isn't followed: a folder, or a file, of its own only
				continue;
			}
			if (S_ISDIR(st.st_mode) && (!exportOnly || exportFolders.contains(k))) {
				toList.emplace_back(false, path);
			}
			else if (!listPath.empty() && S_ISREG(st.st_mode)) {
				addShare(path, st);
			}
		}
	}
}

/// The temporary files of a sync that was cut short: no sync but this one runs, and it has copied nothing yet. A copy of a
/// card's file is of no use. Any other may be the only one of its content.
void Sync::State::bringPiece() {
	if (leftovers.empty()) {
		phase = Phase::needing;
		return;
	}
	auto const& [folder, name] = leftovers.back();
	Keep& k = bringing;
	auto const done = [&] {
		k.closeAll();
		if (k.folder >= 0) {
			close(k.folder);
		}
		k = {};
		leftovers.pop_back();
	};
	if (k.folder < 0) {
		k.folder = openShareFolder(shareRootFd, folder);
		struct stat st{};
		if (k.folder < 0 || fstatat(k.folder, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(st.st_mode)) {
			return done();
		}
		bool const known = name.starts_with(kOldPrefix);
		if (name.starts_with(kStageName) || (!known && !name.starts_with(kTempName))) {
			if (name.starts_with(kStageName)) {
				unlinkat(k.folder, name.c_str(), 0);
			}
			return done();
		}
		k.temp = name;
		k.name = known ? name.substr(std::strlen(kOldPrefix)) : "RECOVERED";
		k.cardPath = known ? cardPathOf(join(folder, k.name)) : "";
		int const fd = openat(k.folder, name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		k.compare = fd >= 0 && !beingWritten(fd);
		if (fd >= 0) {
			close(fd);
		}
		return;
	}
	if (!k.ended) {
		Kept const kept = keepPiece(k);
		handedOver = std::exchange(k.handedOver, false);
		if (kept != Kept::more) {
			k.ended = kept;
			handedOver = true;
		}
		return;
	}
	switch (*k.ended) {
	case Kept::more:
		return;
	case Kept::named:
		result.baks++;
		log("brought back " + join(folder, k.kept) + ", which a sync that was cut short had left hidden");
		break;
	case Kept::same:
		unlinkat(k.folder, name.c_str(), 0);
		break;
	case Kept::failed:
		fail("bringing back " + join(folder, name));
		break;
	}
	done();
}

void Sync::State::needPiece() {
	if (grouped >= groups.size()) {
		grouped = 0;
		phase = Phase::hashing;
		return;
	}
	size_t const end = std::min(groups.size(), grouped + kGroupsAPiece);
	std::vector<ShareFile> s;
	std::vector<CardFile> c;
	subset(grouped, end, s, c);
	Input const input{.manifest = manifest, .share = s, .card = c, .nowNs = listedAt, .cardSerial = serial,
	                  .cardStarted = cardStarted, .noLastSync = noLastSync, .inUse = inUse};
	Needed const needed = hashesNeeded(input);
	for (auto const& p : needed.share) {
		toHash.emplace_back(false, p);
	}
	for (auto const& p : needed.card) {
		// The start-up's first half keeps the song waiting: a card file whose copy in the share is as the last sync left it
		// can only go into the share, which is the second half's, so its content is left for that to read.
		bool const later = !options.writeShare && !newCard && key(p) != kStartSong
		                   && std::none_of(needed.share.begin(), needed.share.end(),
		                                   [&](std::string const& inShare) { return key(inShare) == key(p); });
		if (!later) {
			toHash.emplace_back(true, p);
		}
	}
	if (exportOnly) { // saved again in FAT's same two seconds, at the same size: only its content tells
		for (size_t i = grouped; i < end; i++) {
			if (groups[i].card && groups[i].share && !shareClash(groups[i].key)) {
				std::string const& path = card[*groups[i].card].path;
				if (std::find(needed.card.begin(), needed.card.end(), path) == needed.card.end()) {
					toHash.emplace_back(true, path);
				}
			}
		}
	}
	grouped = end;
}

void Sync::State::hashPiece() {
	if (hashing >= toHash.size()) {
		phase = Phase::planning;
		return;
	}
	auto const& [onCard, path] = toHash[hashing];
	if (hashFilePiece(onCard, path)) {
		hashing++;
	}
}

bool Sync::State::hashFilePiece(bool onCard, std::string const& path) {
	std::string const k = key(path);
	uint64_t const size = onCard ? cardOf(k)->size : shareOf(k)->size;
	long got = -1;
	if (onCard) {
		UINT n = 0;
		if (readHeld(hashFile, hashFileOpen, path, hashOffset, buffer.data(), buffer.size(), n) == FR_OK) {
			got = long(n);
		}
	}
	else {
		if (hashFd < 0) {
			hashFd = openShareFile(shareRootFd, path);
			struct stat st{};
			if (hashFd >= 0 && (fstat(hashFd, &st) != 0 || !sameShareVersion(st, shareStat(k)))) {
				close(std::exchange(hashFd, -1));
			}
		}
		got = hashFd < 0 ? -1 : long(pread(hashFd, buffer.data(), buffer.size(), off_t(hashOffset)));
		if (got == 0) {
			struct stat st{};
			if (fstat(hashFd, &st) != 0 || !sameShareVersion(st, shareStat(k))) {
				got = -1;
			}
		}
	}
	if (got > 0 && uint64_t(got) <= size - hashOffset) {
		hashValue = hashMore(hashValue, buffer.data(), size_t(got));
		hashOffset += uint64_t(got);
		return false;
	}
	if (got == 0 && hashOffset == size) { // the end: the hash is known
		if (onCard) {
			cardOf(k)->hash = hashValue;
		}
		else {
			shareOf(k)->hash = hashValue;
		}
	}
	else {
		log(std::string("couldn't read ") + (onCard ? "card " : "share ") + path);
	}
	if (hashFd >= 0) {
		close(hashFd);
		hashFd = -1;
	}
	if (hashFileOpen) {
		f_close(&hashFile);
		hashFileOpen = false;
	}
	hashOffset = 0;
	hashValue = kHashStart;
	return true;
}

void Sync::State::planPiece() {
	if (grouped >= groups.size()) {
		phase = Phase::acting;
		return;
	}
	size_t const end = std::min(groups.size(), grouped + kGroupsAPiece);
	std::vector<ShareFile> s;
	std::vector<CardFile> c;
	subset(grouped, end, s, c);
	Input const input{.manifest = manifest, .share = s, .card = c, .nowNs = listedAt, .cardSerial = serial,
	                  .cardStarted = cardStarted, .noLastSync = noLastSync, .inUse = inUse};
	for (auto const& action : share_sync::plan(input)) {
		// The start song's copy into the share (a new card's, with the share's old one kept as .bak) is never left for
		// later: the card stops being new to the manifest with this sync, and the start song is one small file.
		bool const startSong = key(action.path) == kStartSong;
		if ((!options.writeCard && action.op == Op::toCard)
		    || (!options.writeShare && action.op == Op::toShare && !startSong)) {
			stillNew(action);
			result.leftOnCard += exportOnly && action.op == Op::toCard ? 1 : 0;
			continue; // a later sync takes it
		}
		if (action.op == Op::toCard || action.op == Op::toShare) {
			result.toCopy++;
		}
		actions.push_back(action);
	}
	grouped = end;
}

Sync::State::Seen Sync::State::look(Action const& action) {
	Seen now;
	if (ShareFile const* const s = shareOf(key(action.path)); s != nullptr) {
		if (int const fd = openShareFile(shareRootFd, s->path); fd >= 0) {
			now.busy = beingWritten(fd);
			// A text is looked at as it is copied
			now.cut = action.op == Op::toCard && !now.busy
			          && worthOf(fd, s->path, std::nullopt) == TextLook::Worth::cut;
			close(fd);
		}
	}
	return now;
}

/// Size and time suffice to leave a file alone, not to overwrite it: whether the one this copy would replace is yet to be
/// read. A deploy's ordinary card files are still rebuildable, not backed up.
bool Sync::State::toBeRead(Action const& action) const {
	std::string const k = key(action.path);
	auto const at = groupAt.find(k);
	if (action.keepBak || at == groupAt.end() || manifest.find(k) == nullptr) {
		return false;
	}
	Group const& group = groups[at->second];
	return action.op == Op::toCard ? !newCard && group.card && !card[*group.card].hash
	                               : group.share && !share[*group.share].hash;
}

bool Sync::State::beginAction(Action const& action) {
	std::string const k = key(action.path);
	ShareFile* s = shareOf(k);
	CardFile* c = cardOf(k);
	transfers.clear();
	uint64_t const writesAtListing = c != nullptr ? cardWritesListed[*groups[groupAt.at(k)].card] : 0;
	if (action.op == Op::toCard) {
		// Loaded since the listing (a song or kit opened while the sync waited): not copied over.
		if (loaded(c != nullptr ? c->path : k)) {
			result.skippedInUse++;
			log("skipped " + action.path + ": in use by the loaded song");
			return false;
		}
		if (seen->busy) {
			result.skippedBusy++;
			log("skipped " + action.path + ": still being copied in");
			return false;
		}
		if (seen->cut) {
			skipCutOff(action.path);
			return false;
		}
		transfers.push_back({.toCard = true, .from = s->path, .to = c != nullptr ? c->path : cardPathOf(s->path),
		                     .size = s->size, .fromMtimeNs = s->mtimeNs, .targetThere = c != nullptr,
		                     .targetSize = c != nullptr ? c->size : 0, .targetFatTime = c != nullptr ? c->fatTime : 0,
		                     .keepBak = action.keepBak, .writesAtListing = writesAtListing});
		if (isText(s->path)) {
			transfers.back().look.emplace();
		}
		return true;
	}
	if (seen->busy) { // what a computer writes yet would go into a file with no name
		result.skippedBusy++;
		log("skipped " + action.path + ": a computer has it open for writing");
		return false;
	}
	transfers.push_back({.from = c->path, .to = s != nullptr ? s->path : sharePathOf(c->path), .size = c->size,
	                     .fromFatTime = c->fatTime, .targetThere = s != nullptr, .targetSize = s != nullptr ? s->size : 0,
	                     .keepBak = action.keepBak, .writesAtListing = writesAtListing});
	if (s != nullptr && isText(s->path)) {
		transfers.back().look.emplace();
	}
	return true;
}

Outcome Sync::State::transferPiece(Transfer& t) {
	if (!t.started) {
		std::string const folder = parentOf(t.to);
		return t.toCard ? startToCard(t, folder, join(folder, kTempName)) : startToShare(t, folder);
	}
	return t.toCard ? pieceToCard(t, join(parentOf(t.to), kTempName)) : pieceToShare(t);
}

Outcome Sync::State::startToCard(Transfer& t, std::string const& folder, std::string const& temp) {
	if (!t.half) {
		t.shareFd = openShareFile(shareRootFd, t.from);
		struct stat st{};
		if (t.shareFd < 0 || fstat(t.shareFd, &st) != 0) {
			return Outcome::failed;
		}
		if (!sameShare(st, t.size, t.fromMtimeNs)) { // still being copied in: changed since the listing
			return Outcome::changed;
		}
		t.shareWas = st;
		return half(t);
	}
	t.half = false;
	auto const free = cardFreeBytes();
	if (free && *free < t.size + 64 * 1024) { // the copy, and room for its folder's entries
		return Outcome::full;
	}
	t.started = true;
	// The flushes not held: a folder made, or one that the new entry makes longer, leads to a cluster that has to be cleared
	// on the disk by then, or a cut leaves what a deleted file had there as the folder's files.
	if (!makeCardFolders(folder) || f_open(&t.card, temp.c_str(), FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
		return Outcome::failed;
	}
	t.cardOpen = true;
	return Outcome::more;
}

Outcome Sync::State::pieceToCard(Transfer& t, std::string const& temp) {
	using Stage = Transfer::Stage;
	FILINFO info{};
	if (t.stage == Stage::judging) {
		if (!judgeOld(t)) {
			return Outcome::more;
		}
		t.stage = Stage::whole;
		return t.keepBak ? Outcome::backup : Outcome::more;
	}
	if (t.stage == Stage::whole) {
		if (!t.half) {
			// The share's still the one copied: the card's may have been backed up since, which takes a while.
			int const source = openShareFile(shareRootFd, t.from);
			struct stat now{};
			bool const same = source >= 0 && fstat(source, &now) == 0 && sameShareVersion(now, t.shareWas);
			bool const busy = same && beingWritten(source);
			if (source >= 0) {
				close(source);
			}
			if (!same || busy) {
				return busy ? Outcome::busy : Outcome::changed;
			}
			return half(t);
		}
		t.half = false;
		// The file it replaces still the one listed: a save since then is never copied over.
		FRESULT const there = f_stat(t.to.c_str(), &info);
		// (The engine's count of its writes too: a save the same size in FAT's same two seconds looks the same.)
		bool const asListed = t.targetThere ? there == FR_OK && sameCard(info, t.targetSize, t.targetFatTime)
		                                          && writesTo(t.to) == t.writesAtListing
		                                    : there == FR_NO_FILE;
		if (!asListed) {
			return Outcome::changed;
		}
		if (loaded(t.to)) { // loaded since the copy began: it may stream from there
			return Outcome::inUse;
		}
		// In its place in one step (replace_file.h): the file it replaces was there until now, and is the temporary one now.
		FRESULT const placed = hosted::takePlace(t.card, t.to.c_str(), !t.targetThere);
		if (options.cardPlaced) {
			options.cardPlaced();
		}
		if (placed != FR_OK) {
			return placed == FR_EXIST ? Outcome::changed : Outcome::failed;
		}
		t.stage = Stage::placed;
		return Outcome::more;
	}
	if (t.stage == Stage::placed) { // the old one deleted, and the new one with the time it was written
		t.cardOpen = false;
		f_close(&t.card);
		f_unlink(temp.c_str());
		if (writesTo(t.to) != t.writesAtListing) { // saved since: that time is the save's
			return Outcome::changed;
		}
		info.fdate = WORD(t.cardFatTime >> 16);
		info.ftime = WORD(t.cardFatTime);
		return f_utime(t.to.c_str(), &info) == FR_OK ? Outcome::done : Outcome::failed;
	}
	if (!t.half) {
		return readShare(t);
	}
	t.half = false;
	if (t.got > 0) {
		CardFlushesHeld const held(options);
		UINT written = 0;
		FRESULT const r = writeHeld(t.card, t.cardOpen, temp, t.offset, buffer.data(), UINT(t.got), written);
		if (r != FR_OK || written != UINT(t.got)) {
			return r == FR_OK || r == FR_DENIED ? Outcome::full : Outcome::failed; // FatFs writes short when full
		}
		t.offset += uint64_t(t.got);
		return Outcome::more;
	}
	{
		CardFlushesHeld const held(options);
		if (f_sync(&t.card) != FR_OK || f_stat(temp.c_str(), &info) != FR_OK) {
			return Outcome::failed;
		}
	}
	if (options.flushCard && !options.flushCard()) { // whole on the disk before it takes the old one's place
		return Outcome::failed;
	}
	// Both sides as they will be once in place.
	t.shareSize = t.size;
	t.shareMtimeNs = t.fromMtimeNs;
	t.cardSize = info.fsize;
	t.cardFatTime = fatTimeOf(info);
	t.stage = t.worth == TextLook::Worth::doubtful && t.targetThere && !t.keepBak ? Stage::judging : Stage::whole;
	return t.keepBak ? Outcome::backup : Outcome::more;
}

/// The next chunk of a copy onto the card, or what tells whether the source is whole, once all of it is there.
Outcome Sync::State::readShare(Transfer& t) {
	// Written over since the copy began, at the same size and with its time put back, shows only in its ctime.
	struct stat st{};
	if (fstat(t.shareFd, &st) != 0 || !sameShareVersion(st, t.shareWas)) {
		return Outcome::changed;
	}
	t.got = pread(t.shareFd, buffer.data(), buffer.size(), off_t(t.offset));
	if (t.got < 0) {
		return Outcome::failed;
	}
	if (t.got > 0) {
		t.hash = hashMore(t.hash, buffer.data(), size_t(t.got));
		if (t.look) {
			t.look->feed({buffer.data(), size_t(t.got)});
		}
		return half(t);
	}
	// The end. The source still the one listed, start to end (not replaced by a rename either).
	if (t.offset != t.size || stat(root(t.from).c_str(), &st) != 0 || !sameShareVersion(st, t.shareWas)) {
		return Outcome::changed;
	}
	if (beingWritten(t.shareFd)) {
		return Outcome::busy;
	}
	t.worth = t.look ? worthOf(t.shareFd, t.from, t.look) : TextLook::Worth::good;
	if (t.worth == TextLook::Worth::damaged || t.worth == TextLook::Worth::cut) {
		return t.worth == TextLook::Worth::cut ? Outcome::cut : Outcome::damaged;
	}
	close(std::exchange(t.shareFd, -1));
	return half(t);
}

/// The next piece of the file that a doubtful copy is to replace. True once it is judged: keepBak, if it is any better, or
/// can't be read.
bool Sync::State::judgeOld(Transfer& t) {
	size_t const size = std::min(buffer.size(), kLookAPiece);
	long got = -1;
	if (t.toCard) {
		UINT n = 0;
		if (readHeld(t.oldCard, t.oldCardOpen, t.to, t.oldOffset, buffer.data(), size, n) == FR_OK) {
			got = long(n);
		}
	}
	else {
		if (t.oldFd < 0) {
			t.oldFd = openShareFile(shareRootFd, t.to);
		}
		got = t.oldFd < 0 ? -1 : long(pread(t.oldFd, buffer.data(), size, off_t(t.oldOffset)));
	}
	if (got > 0) {
		t.oldLook.feed({buffer.data(), size_t(got)});
		t.oldOffset += uint64_t(got);
		return false;
	}
	if (t.oldCardOpen) {
		f_close(&t.oldCard);
		t.oldCardOpen = false;
	}
	t.keepBak = t.keepBak || got < 0 || t.oldLook.good();
	return true;
}

Outcome Sync::State::startToShare(Transfer& t, std::string const& folder) {
	if (!t.half) {
		t.shareFolder = openShareFolder(shareRootFd, folder, true);
		if (t.shareFolder < 0) {
			return Outcome::failed;
		}
		for (std::string path = folder; !path.empty(); path = parentOf(path)) {
			shareNames.try_emplace(key(path), ShareName{.name = nameOf(path)});
		}
		return half(t);
	}
	t.half = false;
	t.started = true;
	FILINFO info{};
	t.writesAtStart = writesTo(t.from);
	if (t.writesAtStart != t.writesAtListing || f_stat(t.from.c_str(), &info) != FR_OK
	    || !sameCard(info, t.size, t.fromFatTime)) {
		return Outcome::changed;
	}
	return Outcome::more; // the temporary file is the next piece's
}

/// The next piece of the way of the share's old file, or of the card's copied there (bak), to a .bak.
Outcome Sync::State::keepOld(Transfer& t) {
	t.keep.folder = t.shareFolder;
	t.keep.temp = t.temp;
	t.keep.name = nameOf(t.to);
	Kept const kept = keepPiece(t.keep);
	handedOver = std::exchange(t.keep.handedOver, false);
	switch (kept) {
	case Kept::more:
		return Outcome::more;
	case Kept::failed:
		return Outcome::failed;
	case Kept::named:
		result.baks++;
		log(std::string("kept the ") + (t.bak ? "card's old " + t.from : "share's old " + t.to) + " as " + t.keep.kept);
		break;
	case Kept::same:
		if (unlinkat(t.shareFolder, t.temp.c_str(), 0) != 0) {
			return Outcome::failed;
		}
		break;
	}
	t.temp.clear();
	if (t.bak) { // the one with the same in it on the disk too
		t.bakFlushed = flushBakLater(shareRootFd, t.shareFolder, parentOf(t.to), std::exchange(t.keep.other, -1));
		return Outcome::more;
	}
	return Outcome::done;
}

Outcome Sync::State::publishToShare(Transfer& t) {
	std::string const name = nameOf(t.to);
	if (!t.targetThere) {
		if (renameat2(t.shareFolder, t.temp.c_str(), t.shareFolder, name.c_str(), RENAME_NOREPLACE) != 0) {
			return errno == EEXIST ? Outcome::changed : Outcome::failed;
		}
	}
	else {
		// Hold the checked inode across the swap so it can't be reused. If a client renamed another file over it,
		// that file lands at our temporary name instead of being unlinked by the rename.
		int const checked = openat(t.shareFolder, name.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC);
		struct stat before{}, after{};
		if (checked < 0) {
			return errno == ENOENT ? Outcome::changed : Outcome::failed;
		}
		if (fstat(checked, &before) != 0 || !sameShareVersion(before, shareStat(key(t.to)))) {
			close(checked);
			return Outcome::changed;
		}
		// Under the name the old file is to have, if we are cut short right after the swap (kOldPrefix).
		std::string const old = kOldPrefix + name;
		std::string const aside = old.size() <= 255 ? old : kTempName;
		if (renameat2(t.shareFolder, t.temp.c_str(), t.shareFolder, aside.c_str(), RENAME_NOREPLACE) != 0) {
			close(checked);
			return Outcome::failed;
		}
		t.temp = aside;
		int const swapped = renameat2(t.shareFolder, t.temp.c_str(), t.shareFolder, name.c_str(), RENAME_EXCHANGE);
		int const error = errno;
		if (swapped != 0) {
			close(checked);
			return error == ENOENT ? Outcome::changed : Outcome::failed;
		}
		t.displaced = true;
		// Who writes it is asked first, and whether it is the file we checked after that: a computer that finishes in between
		// shows in the one or in the other. Nobody can open it by its name now. What a writer has yet to write goes into the .bak.
		int const displaced = openat(t.shareFolder, t.temp.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		t.keep.compare = displaced >= 0 && !beingWritten(displaced);
		if (displaced >= 0) {
			close(displaced);
		}
		// The swap can change ctime. Compare the actual file moved, not the name we checked before the swap.
		bool const asChecked = fstatat(t.shareFolder, t.temp.c_str(), &after, AT_SYMLINK_NOFOLLOW) == 0
		                       && sameShareInode(after, before);
		close(checked);
		if (!asChecked || t.keepBak || !t.keep.compare) {
			return Outcome::more;
		}
		if (unlinkat(t.shareFolder, t.temp.c_str(), 0) != 0) {
			return Outcome::failed;
		}
	}
	t.temp.clear();
	return Outcome::done;
}

Outcome Sync::State::pieceToShare(Transfer& t) {
	if (t.bakFlushed.valid()) {
		if (!ended(t.bakFlushed)) {
			return Outcome::more;
		}
		if (!t.bakFlushed.get()) {
			log("skipped " + t.from + ": couldn't sync " + join(parentOf(t.to), t.keep.kept) + " to disk");
			return Outcome::failed;
		}
		return Outcome::done;
	}
	if (t.displaced) {
		return keepOld(t);
	}
	if (t.stage == Transfer::Stage::judging) {
		if (judgeOld(t)) {
			t.stage = Transfer::Stage::whole;
			t.flushed = flushLater(t.shareFd); // off the firmware's thread: a disk's flush can take a while
		}
		return Outcome::more;
	}
	// The card's file still the one listed: not saved since (by its time and size, and the engine's word for it).
	auto const cardAsListed = [&] {
		FILINFO info{};
		return writesTo(t.from) == t.writesAtStart && f_stat(t.from.c_str(), &info) == FR_OK
		       && sameCard(info, t.size, t.fromFatTime);
	};
	if (t.flushed.valid()) { // the copy on the share's disk
		if (!ended(t.flushed)) {
			return Outcome::more;
		}
		bool const flushed = t.flushed.get();
		struct stat st{};
		bool const stated = fstat(t.shareFd, &st) == 0;
		bool const closed = close(std::exchange(t.shareFd, -1)) == 0;
		if (!flushed || !stated || !closed) {
			return Outcome::failed;
		}
		t.shareSize = uint64_t(st.st_size);
		t.shareMtimeNs = mtimeNs(st);
		return half(t);
	}
	if (t.checked) { // into place
		if (!t.half) {
			return writesTo(t.from) != t.writesAtStart ? Outcome::changed : half(t); // saved since the last piece
		}
		t.half = false;
		return t.bak ? keepOld(t) : publishToShare(t);
	}
	if (t.half && t.shareFd < 0) { // flushed and closed
		t.half = false;
		if (!cardAsListed()) {
			return Outcome::changed;
		}
		t.cardSize = t.size;
		t.cardFatTime = t.fromFatTime;
		t.checked = true;
		return Outcome::more;
	}
	if (t.shareFd < 0) {
		t.shareFd = openStage(t.shareFolder, t.temp);
		return t.shareFd < 0 ? Outcome::failed : Outcome::more;
	}
	if (!t.half) {
		if (writesTo(t.from) != t.writesAtStart) { // the time and size are checked at the end: a folder lookup each
			return Outcome::changed;
		}
		UINT got = 0;
		size_t const size = t.look ? std::min(buffer.size(), kLookAPiece) : buffer.size();
		if (readHeld(t.card, t.cardOpen, t.from, t.offset, buffer.data(), size, got) != FR_OK) {
			return cardAsListed() ? Outcome::failed : Outcome::changed; // saved over: its old clusters gone
		}
		t.got = ssize_t(got);
		if (got == 0) {
			if (t.offset != t.size) {
				return Outcome::changed;
			}
			f_close(&t.card);
			t.cardOpen = false;
		}
		return half(t);
	}
	t.half = false;
	if (t.got > 0) {
		if (write(t.shareFd, buffer.data(), size_t(t.got)) != t.got) {
			return Outcome::failed;
		}
		t.hash = hashMore(t.hash, buffer.data(), size_t(t.got));
		t.offset += uint64_t(t.got);
		if (t.look) {
			t.look->feed({buffer.data(), size_t(t.got)});
		}
		return Outcome::more;
	}
	auto const worth = t.bak || !t.targetThere ? TextLook::Worth::good : worthOf(t.shareFd, t.to, t.look);
	if (worth == TextLook::Worth::damaged || worth == TextLook::Worth::cut) {
		t.bak = t.setAside = true;
	}
	else if (worth == TextLook::Worth::doubtful && !t.keepBak) {
		t.stage = Transfer::Stage::judging;
		return Outcome::more;
	}
	t.flushed = flushLater(t.shareFd); // off the firmware's thread: a disk's flush can take a while
	return Outcome::more;
}

/// The card's side of a copy that is given up.
void Sync::State::closeCard(Transfer& t) {
	if (t.cardOpen) {
		f_close(&t.card);
		t.cardOpen = false;
	}
	if (t.oldCardOpen) {
		f_close(&t.oldCard);
		t.oldCardOpen = false;
	}
	if (t.started && t.toCard) {
		f_unlink(join(parentOf(t.to), kTempName).c_str());
	}
}

/// A card file the engine has written since it was listed may have the size and time the manifest knows it by, and its
/// content not: the manifest's time for it is cleared (FAT has no such time), so the next sync looks at the content.
void Sync::State::forgetIfSaved(Transfer const& t) {
	std::string const& path = t.toCard ? t.to : t.from;
	if (Known* const known = manifest.find(path); known != nullptr && writesTo(path) != t.writesAtListing) {
		known->cardFatTime = 0;
	}
}

/// A new card's file left as it is, with another of its name in the share. The manifest's card is this one from now on, but
/// the card's file is still the deploy's, not a change someone made on it: the next sync must not take it for one.
void Sync::State::stillNew(Action const& action) {
	std::string const k = key(action.path);
	ShareFile const* const s = shareOf(k);
	CardFile const* const c = cardOf(k);
	if (!newCard || s == nullptr || c == nullptr) {
		return;
	}
	Known left{.path = s->path, .hash = c->hash.value_or(0), .shareSize = s->size, .shareMtimeNs = 0, .cardSize = c->size,
	           .cardFatTime = c->fatTime}; // the card's as known, the share's as changed
	if (k == kStartSong) { // the other way round, and whatever the share's is by then is kept as .bak
		left.hash = 0;
		left.cardFatTime = kStartSongWaits;
	}
	else if (cardStarted) { // perhaps a save: both as changed, so that the next sync keeps both
		left.hash = 0;
		left.cardFatTime = 0;
	}
	manifest.put(std::move(left));
}

void Sync::State::endAction(Action const& action, Transfer const* done) {
	actionBegun = false;
	acting++;
	if (done != nullptr) { // both sides as the copy left them, and the content they hold
		manifest.put({.path = done->toCard ? done->from : done->to, .hash = done->hash, .shareSize = done->shareSize,
		              .shareMtimeNs = done->shareMtimeNs, .cardSize = done->cardSize,
		              .cardFatTime = done->cardFatTime});
		settled.push_back({.path = done->toCard ? done->to : done->from, .size = done->cardSize,
		                   .fatTime = done->cardFatTime, .writes = done->writesAtListing});
	}
	(void)action;
	transfers.clear();
}

void Sync::State::actPiece() {
	if (acting >= actions.size()) {
		phase = Phase::writing;
		return;
	}
	Action& action = actions[acting];
	std::string const k = key(action.path);
	if (action.op == Op::skip) {
		static char const* const why[] = {"", "a name the card can't hold", "still being copied in",
		                                  "in use by the loaded song"};
		(action.why == Skip::inUse ? result.skippedInUse
		 : action.why == Skip::busy ? result.skippedBusy
		                            : result.skippedBadName)++;
		log("skipped " + action.path + ": " + why[int(action.why)]);
		if (action.why != Skip::badName) {
			stillNew(action);
		}
		acting++;
		return;
	}
	if (action.op == Op::same) {
		ShareFile* s = shareOf(k);
		CardFile* c = cardOf(k);
		Known const* known = manifest.find(k);
		uint64_t const hash = s->hash ? *s->hash : c->hash ? *c->hash : known != nullptr ? known->hash : 0;
		manifest.put({.path = s->path, .hash = hash, .shareSize = s->size, .shareMtimeNs = s->mtimeNs,
		              .cardSize = c->size, .cardFatTime = c->fatTime});
		if (c->written) {
			settled.push_back({.path = c->path, .size = c->size, .fatTime = c->fatTime,
			                   .writes = cardWritesListed[*groups[groupAt.at(k)].card]});
		}
		acting++;
		return;
	}
	if (!actionBegun) {
		// Only the side this copy would replace is checked, keeping the planned winner.
		bool const onCard = action.op == Op::toCard;
		if (toBeRead(action)) {
			auto const read = [&](auto* file) {
				if (!hashFilePiece(onCard, file->path)) {
					return;
				}
				handedOver = true;
				if (!file->hash) {
					fail("checking the file to replace: " + file->path);
					stillNew(action);
					endAction(action, nullptr);
				}
			};
			onCard ? read(cardOf(k)) : read(shareOf(k));
			return;
		}
		if (!seen) {
			seen = look(action);
			handedOver = true;
			return;
		}
		if (Known const* const known = manifest.find(k); known != nullptr && !(onCard && newCard)) {
			std::optional<uint64_t> hash;
			if (onCard) {
				hash = cardOf(k) != nullptr ? cardOf(k)->hash : std::nullopt;
			}
			else {
				hash = shareOf(k) != nullptr ? shareOf(k)->hash : std::nullopt;
			}
			action.keepBak |= hash && *hash != known->hash;
		}
		actionBegun = true;
		bool const begun = beginAction(action);
		seen.reset();
		if (!begun) {
			stillNew(action);
			endAction(action, nullptr);
		}
		return;
	}
	Transfer& t = transfers.front();
	if (!this->outcome) {
		if (Outcome const now = transferPiece(t); now != Outcome::more) {
			this->outcome = now;
			t.half = false;
			handedOver = true;
		}
		return;
	}
	Outcome const outcome = *this->outcome;
	if (outcome != Outcome::backup && !t.half) { // the share's files first
		if (outcome == Outcome::done) {
			closeShare(t);
		}
		else {
			for (Transfer& each : transfers) { // a .bak's copy may be waiting for it
				if (each.displaced && !each.temp.empty()) {
					log("left the share's old " + each.to + " at " + join(parentOf(each.to), each.temp));
				}
				closeShare(each);
			}
		}
		t.half = handedOver = true;
		return;
	}
	this->outcome.reset();
	t.half = false;
	if (outcome == Outcome::backup) {
		CardFile const& c = *cardOf(k);
		transfers.insert(transfers.begin(), {.bak = true, .from = c.path, .to = shareOf(k)->path, .size = c.size,
		                                     .fromFatTime = c.fatTime, .writesAtListing = t.writesAtListing});
		return;
	}
	std::string const where = t.toCard ? "onto the card" : "into the share";
	if (outcome != Outcome::done) {
		for (Transfer& each : transfers) {
			closeCard(each);
		}
		stillNew(action);
		if (outcome == Outcome::full) {
			result.cardFull++;
			log("not copied " + where + ", the card is full: " + t.from);
		}
		else if (outcome == Outcome::changed) {
			result.skippedChanged++;
			forgetIfSaved(t);
			log("skipped " + action.path + ": changed while syncing (the next sync takes it)");
		}
		else if (outcome == Outcome::busy) {
			result.skippedBusy++;
			log("skipped " + action.path + ": still being copied in");
		}
		else if (outcome == Outcome::inUse) {
			result.skippedInUse++;
			log("skipped " + action.path + ": in use by the loaded song");
		}
		else if (outcome == Outcome::cut) {
			skipCutOff(action.path);
		}
		else if (outcome == Outcome::damaged) {
			result.skippedDamaged++;
			log("skipped " + action.path + ": damaged (copy it into the folder again)");
		}
		else {
			fail("copying " + t.from + " " + where);
		}
		endAction(action, nullptr);
		return;
	}
	if (t.bak) { // the .bak is in place: on to the copy
		if (t.setAside) { // the card's as known and the share's as changed: the next sync brings that onto the card
			result.skippedDamaged++;
			log("skipped " + action.path + ": damaged on the card (the next sync brings the folder's back)");
			manifest.put({.path = t.to, .hash = t.hash, .shareSize = t.targetSize, .shareMtimeNs = 0, .cardSize = t.cardSize,
			              .cardFatTime = t.cardFatTime});
			endAction(action, nullptr);
			return;
		}
		transfers.erase(transfers.begin());
		return;
	}
	result.copied++;
	log("copied " + where + ": " + (t.toCard ? t.from : t.to));
	endAction(action, &t);
}

void Sync::State::writePiece() {
	// Straight into a temporary file, some lines a piece, then flushed to the share's disk and put in place.
	if (manifestPlaced.valid()) {
		if (!ended(manifestPlaced)) {
			return;
		}
		if (!manifestPlaced.get()) {
			fail(std::string("writing the manifest ") + kManifestName);
			phase = Phase::finishing;
			return;
		}
		phase = exportOnly ? Phase::finishing : Phase::clearing; // an export writes nothing to the card
		return;
	}
	if (manifestFd < 0) {
		manifest.cardSerial = serial;
		manifestFd = openStage(shareRootFd, manifestTemp);
		manifestOk = manifestFd >= 0;
		manifestText = manifest.header();
		if (manifestOk) {
			return; // a file made is a piece's work
		}
	}
	for (size_t n = 0; n < kManifestLinesAPiece && manifestAt < manifest.files.size(); n++) {
		manifestText += Manifest::line(manifest.files[manifestAt++]);
	}
	manifestOk = manifestOk
	             && write(manifestFd, manifestText.data(), manifestText.size()) == ssize_t(manifestText.size());
	manifestText.clear();
	if (manifestOk && manifestAt < manifest.files.size()) {
		return;
	}
	if (!manifestOk) {
		if (manifestFd >= 0) {
			close(manifestFd);
			manifestFd = -1;
			unlinkat(shareRootFd, manifestTemp.c_str(), 0);
		}
		fail(std::string("writing the manifest ") + kManifestName);
		phase = Phase::finishing;
		return;
	}
	manifestPlaced =
	    placeManifestLater(std::exchange(manifestFd, -1), manifestTemp, shareRootFd, options.flushCardHere);
}

/// Only after the manifest is on the share's disk: cleared before, a power cut would leave the older manifest, whose size
/// and time for the file may be the same, with nothing to say that it was written. Its own flush can wait: lost, the next
/// sync reads the file once more.
void Sync::State::clearPiece() {
	if (settled.empty()) {
		phase = Phase::finishing;
		return;
	}
	Settled const file = std::move(settled.back());
	settled.pop_back();
	FILINFO info{};
	if (writesTo(file.path) != file.writes || f_stat(file.path.c_str(), &info) != FR_OK
	    || !sameCard(info, file.size, file.fatTime)) {
		return; // written since: the next sync's
	}
	CardFlushesHeld const held(options);
	f_chmod(file.path.c_str(), 0, AM_ARC);
}

void Sync::State::finish() {
	if (!exportOnly && options.writeCard && !logWritten.valid() && !markCardStarted()) {
		log(kNotMarked);
	}
	if (!result.log.empty()) {
		if (!logWritten.valid()) { // The last of result.log: nothing adds to it from here on
			logWritten = std::async(std::launch::async, [this] {
				addToLog(shareRootFd, result.log);
				return true;
			});
			return;
		}
		if (!ended(logWritten)) {
			return;
		}
	}
	result.done = true;
	phase = Phase::releasing;
}

// Some of each list's entries a piece. Left to ~Sync(), a card of a thousand files took one long piece, on the engine's
// thread as the song played (Dex ea1nswib).
void Sync::State::releasePiece() {
	auto const some = [](auto& list) {
		for (size_t n = 0; n < kReleasedAPiece && !list.empty(); n++) {
			if constexpr (requires { list.pop_back(); }) {
				list.pop_back();
			}
			else {
				list.erase(list.begin());
			}
		}
		return list.empty();
	};
	// All of them, each time: & and not &&.
	if (some(groupAt) & some(groups) & some(share) & some(card) & some(manifest.byKey) & some(manifest.files)
	    & some(toHash) & some(actions) & some(inUse) & some(shareListed) & some(shareNames) & some(exportFolders)
	    & some(exportPaths) & some(toList) & some(settled) & some(leftovers)) {
		phase = Phase::done;
	}
}

} // namespace share_sync
