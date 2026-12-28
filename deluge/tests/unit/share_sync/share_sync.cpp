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
#include <sys/stat.h>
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
/// Files no bigger than this get their .bak compared with the .bak files already there, so the same old file isn't kept
/// twice (read whole, at once: so small that it takes a piece's time; songs, kits and synths are smaller).
constexpr uint64_t kDedupeBytes = 256 * 1024;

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

/// Whether a text broke off before its outermost element: empty, blank, or no more than <?xml ...>.
template <typename Read>
bool neverBegan(uint64_t size, Read&& read) {
	char piece[1024];
	if (size > sizeof(piece) || !read(uint64_t(0), piece, size_t(size))) {
		return false;
	}
	std::string_view text(piece, size_t(size));
	text.remove_prefix(text.starts_with(kByteOrderMark) ? kByteOrderMark.size() : 0);
	size_t const first = text.find_first_not_of(kNothing.substr(0, 4));
	if (first == std::string_view::npos) {
		return true;
	}
	for (size_t at = first; text[first] == '<' && at != std::string_view::npos; at = text.find('<', at + 1)) {
		char const next = at + 1 < text.size() ? text[at + 1] : '?';
		if (next != '?' && next != '!') {
			return false;
		}
	}
	return text[first] == '<';
}

/// What a text is worth, as it is fed. In doubt it isn't good: what it replaces is looked at then too.
class TextLook {
public:
	enum class Worth : uint8_t { good, doubtful, damaged };

	void feed(std::string_view piece) {
		if (first_ == 0) {
			piece.remove_prefix(piece.starts_with(kByteOrderMark) ? kByteOrderMark.size() : 0);
			size_t const at = piece.find_first_not_of(kNothing);
			zerosFirst_ = zerosFirst_ || piece.substr(0, at).contains('\0');
			first_ = at == std::string_view::npos ? char(0) : piece[at];
		}
		if (size_t const at = piece.find_last_not_of(kNothing); at != std::string_view::npos) {
			last_ = piece[at];
		}
		text_.feed(piece);
	}
	[[nodiscard]] Worth worth() const {
		hosted::Look const look = text_.look();
		bool const begins = first_ == '<' || first_ == '{'; // if not, a zero in it means nothing
		if (first_ == 0 || (begins && look == hosted::Look::damaged)) {
			return Worth::damaged;
		}
		bool const whole = begins && last_ == (first_ == '<' ? '>' : '}') && !zerosFirst_ && look == hosted::Look::whole;
		return whole ? Worth::good : Worth::doubtful;
	}

private:
	hosted::DamagedText text_;
	char first_ = 0; ///< Its first and last characters
	char last_ = 0;
	bool zerosFirst_ = false;
};
/// Bytes of a text looked through a piece, where the song may be playing: as many as its loader does (damaged_text.h).
constexpr size_t kLookAPiece = 4096;

/// Whether this is a song, kit, synth or sample whose end is missing: a copy into the share that broke off, as its computer
/// went away. By then nobody has it open, and its time doesn't tell.
bool cutOff(int fd, std::string const& path) {
	std::string const upper = key(path);
	bool const text = isText(path);
	bool const sample = upper.ends_with(".WAV") || upper.ends_with(".AIF") || upper.ends_with(".AIFF"); // the engine's
	struct stat st{};
	if (!(text || sample) || fstat(fd, &st) != 0) {
		return false;
	}
	auto const read = [fd](uint64_t offset, char* to, size_t size) {
		return pread(fd, to, size, off_t(offset)) == ssize_t(size);
	};
	uint64_t const size = uint64_t(st.st_size);
	return text ? neverBegan(size, read) || hosted::cutOff(size, read) : hosted::sampleCutOff(size, read);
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
/// write the card: the start-up's, which the song's loading waits for.
void markCardStarted() {
	FILINFO info{};
	FIL file{};
	if (f_stat(kStartedName, &info) == FR_NO_FILE && f_open(&file, kStartedName, FA_CREATE_NEW | FA_WRITE) == FR_OK) {
		f_close(&file);
	}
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

/// An existing small .bak may already hold this version. Return it open so a card backup can flush it too.
int matchingBak(int folder, std::string const& name, uint64_t size, std::optional<uint64_t> hash) {
	if (!hash || size > kDedupeBytes) {
		return -1;
	}
	int const fd = openat(folder, name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		return -1;
	}
	struct stat before{}, after{};
	if (fstat(fd, &before) == 0 && S_ISREG(before.st_mode) && uint64_t(before.st_size) == size) {
		uint64_t value = kHashStart;
		char buffer[32 * 1024];
		uint64_t left = size;
		while (left > 0) {
			ssize_t const got = read(fd, buffer, std::min(left, uint64_t(sizeof(buffer))));
			if (got <= 0) {
				break;
			}
			left -= uint64_t(got);
			value = hashMore(value, buffer, size_t(got));
		}
		if (left == 0 && value == *hash && fstatat(folder, name.c_str(), &after, AT_SYMLINK_NOFOLLOW) == 0
		    && sameShareVersion(after, before)) {
			return fd;
		}
	}
	close(fd);
	return -1;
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
	bool keepBak = false;       ///< Into the share: keep the file we replace
	std::optional<uint64_t> bakHash; ///< The version to keep, to tell if there's already a .bak of it
	uint64_t offset = 0;
	uint64_t hash = kHashStart;
	bool started = false;
	/// Onto the card, after the last chunk, a directory lookup or so a piece (each reads the folder: long in a big one).
	/// Judging, on either side: the source may be damaged, so the file it replaces is looked at.
	enum class Stage : uint8_t { copying, judging, whole, placed } stage = Stage::copying;
	std::optional<TextLook> look{}; ///< Of the source, if it is a text that replaces something or goes onto the card
	bool backedUp = false;      ///< Onto the card: the card's file is kept already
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
	unsigned bakNumber = 0;
	std::string backupName;
	bool deduped = false;
	ino_t shareIno = 0;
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
		loading,  ///< The manifest read, some lines a piece
		listing,  ///< Both sides listed, some entries a piece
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
	bool otherCards = false; ///< An export: the manifest is another card's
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
	std::vector<char> buffer;

	std::string root(std::string const& path) const { return join(options.shareRoot, path); }
	int64_t now() const { return options.nowNs ? options.nowNs() : systemNowNs(); }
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

	void begin();
	void loadPiece();
	void listStart();
	void listPiece();
	void needPiece();
	void hashPiece();
	bool hashFilePiece(bool onCard, std::string const& path);
	void planPiece();
	void actPiece();
	bool beginAction(Action const& action);
	Outcome transferPiece(Transfer& t);
	Outcome startToCard(Transfer& t, std::string const& folder, std::string const& temp);
	Outcome pieceToCard(Transfer& t, std::string const& temp);
	Outcome startToShare(Transfer& t, std::string const& folder);
	Outcome pieceToShare(Transfer& t);
	Outcome publishToShare(Transfer& t);
	Outcome chooseBak(Transfer& t);
	Outcome placeBak(Transfer& t);
	bool judgeOld(Transfer& t);
	void bringBack(std::string const& name);
	void abandon(Transfer& t);
	void forgetIfSaved(Transfer const& t);
	void stillNew(Action const& action);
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
// card stays whole), go at the next start (removeCardLeftovers): this may not be the firmware's thread.
Sync::~Sync() {
	State& s = *state_;
	for (auto* const job : {&s.manifestPlaced, &s.logWritten}) {
		if (job->valid()) {
			job->wait();
		}
	}
	if (s.manifestFd >= 0) {
		close(s.manifestFd);
		unlinkat(s.shareRootFd, s.manifestTemp.c_str(), 0);
	}
	if (s.manifestReadFd >= 0) {
		close(s.manifestReadFd);
	}
	if (s.hashFd >= 0) {
		close(s.hashFd);
	}
	for (auto& t : s.transfers) {
		closeShare(t);
	}
	if (s.shareRootFd >= 0) {
		close(s.shareRootFd);
	}
}

bool Sync::done() const {
	return state_->phase == State::Phase::done;
}
Result const& Sync::result() const {
	return state_->result;
}

bool Sync::step(std::function<bool()> const& timeUp) {
	State& s = *state_;
	using Phase = State::Phase;
	do {
		switch (s.phase) {
		case Phase::start:
			s.begin();
			break;
		case Phase::loading:
			s.loadPiece();
			break;
		case Phase::listing:
			s.listPiece();
			break;
		case Phase::needing:
			s.needPiece();
			break;
		case Phase::hashing:
			s.hashPiece();
			break;
		case Phase::planning:
			s.planPiece();
			break;
		case Phase::acting:
			s.actPiece();
			break;
		case Phase::writing:
			s.writePiece();
			break;
		case Phase::clearing:
			s.clearPiece();
			break;
		case Phase::finishing:
			s.finish();
			break;
		case Phase::releasing:
			s.releasePiece();
			break;
		case Phase::done:
			break;
		}
	} while (s.phase != Phase::done && !timeUp());
	return s.phase == Phase::done;
}

void Sync::State::begin() {
	while (options.shareRoot.size() > 1 && options.shareRoot.back() == '/') {
		options.shareRoot.pop_back();
	}
	shareRootFd = open(options.shareRoot.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (shareRootFd < 0) {
		if (!exportOnly && options.writeCard) {
			markCardStarted();
		}
		result.noShare = true;
		result.done = true;
		phase = Phase::done;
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
		listStart();
	}
}

void Sync::State::listStart() {
	serial = cardSerial().value_or(0);
	newCard = manifest.cardSerial.has_value() && *manifest.cardSerial != serial;
	listedAt = now();
	if (exportOnly) {
		// Only these paths, and the manifest's card serial is kept: an export never decides the card is new.
		otherCards = newCard;
		serial = manifest.cardSerial.value_or(serial);
		newCard = false;
	}
	else {
		FILINFO info{};
		if (newCard && f_stat(kStartedName, &info) == FR_OK) {
			cardStarted = fatTimeOf(info);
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
		if (f_stat(path.c_str(), &info) == FR_OK && (info.fattrib & AM_DIR) == 0 && !cardOf(key(path))) {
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
			phase = Phase::needing;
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
				if (!listPath.empty() && name.starts_with(".deluq-sync.")) {
					bringBack(name);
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

/// A temporary file in the share's folder being listed, of a sync that was cut short: no sync but this one runs, and it has
/// copied nothing yet. A copy of a card's file is of no use. Any other may be the only one of its content.
void Sync::State::bringBack(std::string const& name) {
	int const folder = openShareFolder(shareRootFd, listPath);
	struct stat st{};
	if (folder >= 0 && fstatat(folder, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode)) {
		if (name.starts_with(kStageName)) {
			unlinkat(folder, name.c_str(), 0);
		}
		else if (name.starts_with(kOldPrefix) || name.starts_with(kTempName)) {
			std::string const was = name.starts_with(kOldPrefix) ? name.substr(std::strlen(kOldPrefix)) : "RECOVERED";
			unsigned n = 0;
			while (renameat2(folder, name.c_str(), folder, bakName(was, n).c_str(), RENAME_NOREPLACE) != 0) {
				if (errno != EEXIST) {
					fail("bringing back " + join(listPath, name));
					close(folder);
					return;
				}
				n++;
			}
			result.baks++;
			log("brought back " + join(listPath, bakName(was, n)) + ", which a sync that was cut short had left hidden");
		}
	}
	if (folder >= 0) {
		close(folder);
	}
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
	                  .cardStarted = cardStarted, .inUse = inUse};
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
	                  .cardStarted = cardStarted, .inUse = inUse};
	for (auto& action : share_sync::plan(input)) {
		// Another card's manifest doesn't say that the share's file was ever on this one.
		action.keepBak = action.keepBak || (otherCards && action.op == Op::toShare && shareOf(key(action.path)) != nullptr);
		// The start song's copy into the share (a new card's, with the share's old one kept as .bak) is never left for
		// later: the card stops being new to the manifest with this sync, and the start song is one small file.
		bool const startSong = key(action.path) == kStartSong;
		if ((!options.writeCard && action.op == Op::toCard)
		    || (!options.writeShare && action.op == Op::toShare && !startSong)) {
			stillNew(action);
			continue; // a later sync takes it
		}
		if (action.op == Op::toCard || action.op == Op::toShare) {
			result.toCopy++;
		}
		actions.push_back(action);
	}
	grouped = end;
}

bool Sync::State::beginAction(Action const& action) {
	std::string const k = key(action.path);
	ShareFile* s = shareOf(k);
	CardFile* c = cardOf(k);
	transfers.clear();
	uint64_t const writesAtListing = c != nullptr ? cardWritesListed[*groups[groupAt.at(k)].card] : 0;
	if (action.op == Op::toCard) {
		// Loaded since the listing (a song or kit opened while the sync waited): not copied over.
		if (options.inUse && options.inUse().contains(k)) {
			result.skippedInUse++;
			log("skipped " + action.path + ": in use by the loaded song");
			return false;
		}
		int const source = openShareFile(shareRootFd, s->path);
		bool const busy = source >= 0 && beingWritten(source);
		bool const cut = source >= 0 && !busy && cutOff(source, s->path);
		if (source >= 0) {
			close(source);
		}
		if (busy) {
			result.skippedBusy++;
			log("skipped " + action.path + ": still being copied in");
			return false;
		}
		if (cut) {
			result.skippedCutOff++;
			log("skipped " + action.path + ": cut off, its end is missing (copy it into the folder again)");
			return false;
		}
		if (action.keepBak) { // the card's file, changed too, kept in the share first
			transfers.push_back({.toCard = false, .bak = true, .from = c->path, .to = s->path, .size = c->size,
			                     .fromFatTime = c->fatTime, .bakHash = c->hash, .writesAtListing = writesAtListing});
		}
		transfers.push_back({.toCard = true, .from = s->path, .to = c != nullptr ? c->path : cardPathOf(s->path),
		                     .size = s->size, .fromMtimeNs = s->mtimeNs, .targetThere = c != nullptr,
		                     .targetSize = c != nullptr ? c->size : 0, .targetFatTime = c != nullptr ? c->fatTime : 0,
		                     .backedUp = action.keepBak, .writesAtListing = writesAtListing});
		if (isText(s->path)) {
			transfers.back().look.emplace();
		}
		return true;
	}
	if (s != nullptr) { // what a computer writes yet would go into a file with no name
		int const target = openShareFile(shareRootFd, s->path);
		bool const busy = target >= 0 && beingWritten(target);
		if (target >= 0) {
			close(target);
		}
		if (busy) {
			result.skippedBusy++;
			log("skipped " + action.path + ": a computer has it open for writing");
			return false;
		}
	}
	transfers.push_back({.from = c->path, .to = s != nullptr ? s->path : sharePathOf(c->path), .size = c->size,
	                     .fromFatTime = c->fatTime, .targetThere = s != nullptr, .targetSize = s != nullptr ? s->size : 0,
	                     .keepBak = action.keepBak, .bakHash = s != nullptr ? s->hash : std::nullopt,
	                     .writesAtListing = writesAtListing});
	if (s != nullptr && isText(s->path)) {
		transfers.back().look.emplace();
	}
	return true;
}

Outcome Sync::State::transferPiece(Transfer& t) {
	if (!t.started) {
		t.started = true;
		std::string const folder = parentOf(t.to);
		return t.toCard ? startToCard(t, folder, join(folder, kTempName)) : startToShare(t, folder);
	}
	return t.toCard ? pieceToCard(t, join(parentOf(t.to), kTempName)) : pieceToShare(t);
}

Outcome Sync::State::startToCard(Transfer& t, std::string const& folder, std::string const& temp) {
	auto const free = cardFreeBytes();
	if (free && *free < t.size + 64 * 1024) { // the copy, and room for its folder's entries
		return Outcome::full;
	}
	t.shareFd = openShareFile(shareRootFd, t.from);
	struct stat st{};
	if (t.shareFd < 0 || fstat(t.shareFd, &st) != 0) {
		return Outcome::failed;
	}
	if (!sameShare(st, t.size, t.fromMtimeNs)) { // still being copied in: changed since the listing
		return Outcome::changed;
	}
	t.shareIno = st.st_ino;
	CardFlushesHeld const held(options);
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
		// The file it replaces still the one listed: a save since then is never copied over.
		FRESULT const there = f_stat(t.to.c_str(), &info);
		// (The engine's count of its writes too: a save the same size in FAT's same two seconds looks the same.)
		bool const asListed = t.targetThere ? there == FR_OK && sameCard(info, t.targetSize, t.targetFatTime)
		                                          && writesTo(t.to) == t.writesAtListing
		                                    : there == FR_NO_FILE;
		if (!asListed) {
			return Outcome::changed;
		}
		if (options.inUse && options.inUse().contains(key(t.to))) { // loaded since the copy began: it may stream from there
			return Outcome::inUse;
		}
		// In its place in one step (replace_file.h): the file it replaces was there until now, and is the temporary one now.
		FRESULT const placed = hosted::takePlace(t.card, t.to.c_str(), !t.targetThere);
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
	struct stat st{};
	if (fstat(t.shareFd, &st) != 0 || !sameShare(st, t.size, t.fromMtimeNs)) {
		return Outcome::changed;
	}
	ssize_t const got = pread(t.shareFd, buffer.data(), buffer.size(), off_t(t.offset));
	if (got < 0) {
		return Outcome::failed;
	}
	if (got > 0) {
		CardFlushesHeld const held(options);
		UINT written = 0;
		FRESULT const r = writeHeld(t.card, t.cardOpen, temp, t.offset, buffer.data(), UINT(got), written);
		if (r != FR_OK || written != UINT(got)) {
			return r == FR_OK || r == FR_DENIED ? Outcome::full : Outcome::failed; // FatFs writes short when full
		}
		t.hash = hashMore(t.hash, buffer.data(), size_t(got));
		t.offset += uint64_t(got);
		if (t.look) {
			t.look->feed({buffer.data(), size_t(got)});
		}
		return Outcome::more;
	}
	// The end. The source still the one listed, start to end (not replaced by a rename either).
	if (t.offset != t.size || stat(root(t.from).c_str(), &st) != 0 || st.st_ino != t.shareIno
	    || !sameShare(st, t.size, t.fromMtimeNs)) {
		return Outcome::changed;
	}
	if (beingWritten(t.shareFd)) {
		return Outcome::busy;
	}
	auto const worth = t.look ? t.look->worth() : TextLook::Worth::good;
	if (worth == TextLook::Worth::damaged) {
		return Outcome::damaged;
	}
	close(t.shareFd);
	t.shareFd = -1;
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
	t.stage = worth == TextLook::Worth::doubtful && t.targetThere && !t.backedUp ? Stage::judging : Stage::whole;
	return Outcome::more;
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
	t.keepBak = t.keepBak || got < 0 || t.oldLook.worth() == TextLook::Worth::good;
	return true;
}

Outcome Sync::State::startToShare(Transfer& t, std::string const& folder) {
	t.shareFolder = openShareFolder(shareRootFd, folder, true);
	if (t.shareFolder < 0) {
		return Outcome::failed;
	}
	for (std::string path = folder; !path.empty(); path = parentOf(path)) {
		shareNames.try_emplace(key(path), ShareName{.name = nameOf(path)});
	}
	FILINFO info{};
	t.writesAtStart = writesTo(t.from);
	if (t.writesAtStart != t.writesAtListing || f_stat(t.from.c_str(), &info) != FR_OK
	    || !sameCard(info, t.size, t.fromFatTime)) {
		return Outcome::changed;
	}
	return Outcome::more; // the temporary file is the next piece's
}

Outcome Sync::State::chooseBak(Transfer& t) {
	// One name a piece, including a small content comparison when the same version might be there already.
	unsigned const n = t.bakNumber++;
	std::string const name = bakName(nameOf(t.to), n);
	struct stat st{};
	if (fstatat(t.shareFolder, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
		if (errno != ENOENT) {
			return Outcome::failed;
		}
		t.backupName = name;
	}
	else if (int const same = matchingBak(t.shareFolder, name, t.bak ? t.size : t.targetSize, t.bakHash); same >= 0) {
		if (t.bak) {
			t.backupName = name;
			t.deduped = true;
			t.bakFlushed = flushBakLater(shareRootFd, t.shareFolder, parentOf(t.to), same);
		}
		else {
			close(same);
			if (unlinkat(t.shareFolder, t.temp.c_str(), 0) != 0) {
				return Outcome::failed;
			}
			t.temp.clear();
			return Outcome::done;
		}
	}
	return Outcome::more;
}

Outcome Sync::State::placeBak(Transfer& t) {
	if (renameat2(t.shareFolder, t.temp.c_str(), t.shareFolder, t.backupName.c_str(), RENAME_NOREPLACE) != 0) {
		if (errno != EEXIST) {
			return Outcome::failed;
		}
		t.backupName.clear(); // a client took the name: look for the next one
		return Outcome::more;
	}
	t.temp.clear();
	if (t.bak) {
		t.bakFlushed = flushBakLater(shareRootFd, t.shareFolder, parentOf(t.to));
		return Outcome::more;
	}
	result.baks++;
	log("kept the share's old " + t.to + " as " + t.backupName);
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
		// The swap can change ctime. Compare the actual file moved, not the name we checked before the swap.
		bool const asChecked = fstatat(t.shareFolder, t.temp.c_str(), &after, AT_SYMLINK_NOFOLLOW) == 0
		                       && sameShareInode(after, before);
		close(checked);
		if (!asChecked) {
			t.bakHash.reset(); // an unexpected version can't be deduplicated against the checked one
		}
		// Opened for writing since the copy began: what comes yet goes into the .bak. Nobody can open it by its name now.
		int const displaced = openat(t.shareFolder, t.temp.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		bool const writer = displaced < 0 || beingWritten(displaced);
		if (displaced >= 0) {
			close(displaced);
		}
		if (writer) {
			t.bakHash.reset();
		}
		if (!asChecked || t.keepBak || writer) {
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
		if (!ready(t.bakFlushed)) {
			return Outcome::more;
		}
		if (!t.bakFlushed.get()) {
			log("skipped " + t.from + ": couldn't sync " + join(parentOf(t.to), t.backupName) + " to disk");
			return Outcome::failed;
		}
		return Outcome::done;
	}
	if (t.displaced) {
		return t.backupName.empty() ? chooseBak(t) : placeBak(t);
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
	if (t.flushed.valid() && !ready(t.flushed)) {
		return Outcome::more;
	}
	if (t.flushed.valid()) { // the copy on the share's disk
		bool const flushed = t.flushed.get();
		struct stat st{};
		bool const stated = fstat(t.shareFd, &st) == 0;
		bool const closed = close(std::exchange(t.shareFd, -1)) == 0;
		if (!flushed || !stated || !closed) {
			return Outcome::failed;
		}
		if (!cardAsListed()) {
			return Outcome::changed;
		}
		t.shareSize = uint64_t(st.st_size);
		t.shareMtimeNs = mtimeNs(st);
		t.cardSize = t.size;
		t.cardFatTime = t.fromFatTime;
		t.checked = true;
		return Outcome::more;
	}
	if (t.bak && t.backupName.empty()) {
		return chooseBak(t);
	}
	if (t.checked) { // into place
		if (writesTo(t.from) != t.writesAtStart) { // saved since the last piece
			return Outcome::changed;
		}
		return t.bak ? placeBak(t) : publishToShare(t);
	}
	if (t.shareFd < 0) {
		t.shareFd = openStage(t.shareFolder, t.temp);
		return t.shareFd < 0 ? Outcome::failed : Outcome::more;
	}
	if (writesTo(t.from) != t.writesAtStart) { // the time and size are checked at the end: a folder lookup each
		return Outcome::changed;
	}
	UINT got = 0;
	size_t const size = t.look ? std::min(buffer.size(), kLookAPiece) : buffer.size();
	if (readHeld(t.card, t.cardOpen, t.from, t.offset, buffer.data(), size, got) != FR_OK) {
		return cardAsListed() ? Outcome::failed : Outcome::changed; // saved over: its old clusters gone
	}
	if (got > 0) {
		if (write(t.shareFd, buffer.data(), got) != ssize_t(got)) {
			return Outcome::failed;
		}
		t.hash = hashMore(t.hash, buffer.data(), got);
		t.offset += got;
		if (t.look) {
			t.look->feed({buffer.data(), got});
		}
		return Outcome::more;
	}
	if (t.offset != t.size) {
		return Outcome::changed;
	}
	f_close(&t.card);
	t.cardOpen = false;
	auto const worth = t.look ? t.look->worth() : TextLook::Worth::good;
	if (worth == TextLook::Worth::damaged || (t.look && cutOff(t.shareFd, t.to))) {
		t.bak = t.setAside = true;
		t.bakHash = t.hash;
	}
	else if (worth == TextLook::Worth::doubtful && !t.keepBak) {
		t.stage = Transfer::Stage::judging;
		return Outcome::more;
	}
	t.flushed = flushLater(t.shareFd); // off the firmware's thread: a disk's flush can take a while
	return Outcome::more;
}

void Sync::State::abandon(Transfer& t) {
	if (t.displaced && !t.temp.empty()) {
		log("left the share's old " + t.to + " at " + join(parentOf(t.to), t.temp));
	}
	closeShare(t);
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
	if (cardStarted) { // perhaps a save: both as changed, so that the next sync keeps both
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
		// Size and time suffice to leave a file alone, not to overwrite it. Only check the side this copy would
		// replace, keeping the planned winner. A deploy's ordinary card files are still rebuildable, not backed up.
		if (Known const* const known = manifest.find(k); known != nullptr) {
			bool const onCard = action.op == Op::toCard;
			auto const verify = [&](auto* file) {
				if (action.keepBak && file->size > kDedupeBytes) {
					return true; // already keeping it, with no small .bak to compare
				}
				if (!file->hash && !hashFilePiece(onCard, file->path)) {
					return false;
				}
				if (!file->hash) {
					fail("checking the file to replace: " + file->path);
					stillNew(action);
					endAction(action, nullptr);
					return false;
				}
				action.keepBak |= *file->hash != known->hash;
				return true;
			};
			if (onCard && !newCard) {
				if (auto* file = cardOf(k); file != nullptr && !verify(file)) {
					return;
				}
			}
			else if (!onCard) {
				if (auto* file = shareOf(k); file != nullptr && !verify(file)) {
					return;
				}
			}
		}
		actionBegun = true;
		if (!beginAction(action)) {
			stillNew(action);
			endAction(action, nullptr);
		}
		return;
	}
	Transfer& t = transfers.front();
	Outcome const outcome = transferPiece(t);
	if (outcome == Outcome::more) {
		return;
	}
	if (outcome == Outcome::backup) {
		CardFile const& c = *cardOf(k);
		transfers.insert(transfers.begin(), {.bak = true, .from = c.path, .to = shareOf(k)->path, .size = c.size,
		                                     .fromFatTime = c.fatTime, .bakHash = c.hash,
		                                     .writesAtListing = t.writesAtListing});
		return;
	}
	std::string const where = t.toCard ? "onto the card" : "into the share";
	if (outcome != Outcome::done) {
		for (Transfer& each : transfers) { // a .bak's copy may be waiting for it
			abandon(each);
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
	closeShare(t);
	if (t.bak) { // the .bak is in place: on to the copy
		if (!t.deduped) {
			result.baks++;
			log("kept the card's old " + t.from + " as " + t.backupName);
		}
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
		if (!ready(manifestPlaced)) {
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
	if (!exportOnly && options.writeCard && !logWritten.valid()) {
		markCardStarted();
	}
	if (!result.log.empty()) {
		if (!logWritten.valid()) { // The last of result.log: nothing adds to it from here on
			logWritten = std::async(std::launch::async, [this] {
				addToLog(shareRootFd, result.log);
				return true;
			});
			return;
		}
		if (!ready(logWritten)) {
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
	    & some(exportPaths) & some(toList) & some(settled)) {
		phase = Phase::done;
	}
}

} // namespace share_sync
