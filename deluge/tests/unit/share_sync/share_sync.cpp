#include "share_sync.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fcntl.h>
#include <future>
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

/// The share's file for this path, case ignored (the share folder's own name for each part), if there is one. Links
/// are not followed.
std::optional<ShareFile> findShare(std::string const& root, std::string const& path) {
	std::string folder;
	std::string rest = path;
	while (true) {
		size_t const slash = rest.find('/');
		std::string const part = slash == std::string::npos ? rest : rest.substr(0, slash);
		std::string match;
		std::error_code error;
		for (auto const& entry : std::filesystem::directory_iterator(join(root, folder), error)) {
			std::string const name = entry.path().filename().string();
			std::error_code linkError;
			if (key(name) == key(part) && !entry.is_symlink(linkError)) {
				match = name;
				break;
			}
		}
		if (match.empty()) {
			return std::nullopt;
		}
		folder = join(folder, match);
		if (slash == std::string::npos) {
			break;
		}
		rest = rest.substr(slash + 1);
	}
	struct stat st{};
	if (lstat(join(root, folder).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
		return std::nullopt;
	}
	return ShareFile{.path = folder, .size = uint64_t(st.st_size), .mtimeNs = mtimeNs(st)};
}

std::optional<uint64_t> hashShareFile(std::string const& file) {
	int const fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return std::nullopt;
	}
	uint64_t hash = kHashStart;
	char buffer[32 * 1024];
	ssize_t n = 0;
	while ((n = read(fd, buffer, sizeof(buffer))) > 0) {
		hash = hashMore(hash, buffer, size_t(n));
	}
	close(fd);
	return n == 0 ? std::optional(hash) : std::nullopt;
}

/// Creates the share's folders down to this one.
bool makeShareFolders(std::string const& root, std::string const& folder) {
	std::string path = root;
	size_t start = 0;
	while (start < folder.size()) {
		size_t end = folder.find('/', start);
		if (end == std::string::npos) {
			end = folder.size();
		}
		path += "/" + folder.substr(start, end - start);
		if (mkdir(path.c_str(), 0775) != 0 && errno != EEXIST) {
			return false;
		}
		start = end + 1;
	}
	return true;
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
	return {.path = path, .size = info.fsize, .fatTime = fatTime, .mtimeNs = fatTimeNs(fatTime)};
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

std::string readWhole(std::string const& file) {
	std::string out;
	int const fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return out;
	}
	char buffer[8192];
	for (ssize_t n; (n = read(fd, buffer, sizeof(buffer))) > 0;) {
		out.append(buffer, size_t(n));
	}
	close(fd);
	return out;
}

/// Writes a whole file in the share, under the temporary name, then into place.
bool writeWhole(std::string const& file, std::string const& content) {
	std::string const temp = join(parentOf(file), kTempName);
	int const fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664);
	if (fd < 0) {
		return false;
	}
	bool ok = write(fd, content.data(), content.size()) == ssize_t(content.size());
	ok = close(fd) == 0 && ok;
	return ok && rename(temp.c_str(), file.c_str()) == 0;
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
constexpr size_t kReleasedAPiece = 16; ///< Entries of each list given back a piece

enum class Outcome : uint8_t {
	more,    ///< Not finished: another piece
	done,    ///< In place
	failed,  ///< Something went wrong: in the log
	full,    ///< The card is full
	changed, ///< The source, or the file it would replace, changed since the listing: the next sync takes it
};

bool sameShare(struct stat const& st, uint64_t size, int64_t mtime) {
	return S_ISREG(st.st_mode) && uint64_t(st.st_size) == size && mtimeNs(st) == mtime;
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

/// The manifest's temporary file flushed, closed and renamed over the old one, then the folder flushed: the renames on the
/// share's disk too (its journal keeps them in order: the copies' before this). Whether it is in place; if not, the
/// temporary file is gone. Off the firmware's thread, all of it: replacing the old file took longest, 1 ms on the UNO Q.
std::future<bool> placeManifestLater(int fd, std::string temp, std::string shareRoot, std::function<bool()> flushCard) {
	return std::async(std::launch::async, [fd, temp = std::move(temp), shareRoot = std::move(shareRoot),
	                                       flushCard = std::move(flushCard)] {
		// The card first: the manifest never says a copy is there that a power cut could take back.
		bool const flushed = (!flushCard || flushCard()) && fdatasync(fd) == 0;
		bool const closed = close(fd) == 0;
		if (!flushed || !closed || rename(temp.c_str(), join(shareRoot, kManifestName).c_str()) != 0) {
			unlink(temp.c_str());
			return false;
		}
		if (int const folder = open(shareRoot.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); folder >= 0) {
			fsync(folder);
			close(folder);
		}
		return true;
	});
}

/// The lines at the end of the share's log, which keeps its newest half when it grows past its limit.
void addToLog(std::string const& file, std::vector<std::string> const& lines) {
	std::string log = readWhole(file);
	for (auto const& line : lines) {
		log += line + "\n";
	}
	if (log.size() > kLogLimit) { // from a line's start
		size_t cut = log.size() - kLogLimit / 2;
		size_t const line = log.find('\n', cut);
		cut = line == std::string::npos ? log.size() : line + 1;
		log = log.substr(cut);
	}
	writeWhole(file, log);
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
	int64_t targetMtimeNs = 0;
	uint32_t targetFatTime = 0;
	std::string movedToBak;     ///< Into the share: the share's own file, moved to this .bak first (put back if stopped)
	uint64_t offset = 0;
	uint64_t hash = kHashStart;
	bool started = false;
	/// Onto the card, after the last chunk, a directory lookup or so a piece (each reads the folder: long in a big one).
	enum class Stage : uint8_t { copying, closed, cleared } stage = Stage::copying;
	bool checked = false;       ///< Into the share: flushed, and the card's file still the one listed
	int shareFd = -1;           ///< The share's side, open across pieces: its source, or its temporary file
	ino_t shareIno = 0;
	FIL card{};                 ///< The card's side, the same way
	bool cardOpen = false;
	uint64_t writesAtStart = 0; ///< Options::cardWrites of the card source, when the copy began
	uint64_t writesAtListing = 0; ///< Options::cardWrites of the card's file (source or target), when it was listed
	std::future<bool> flushed;  ///< Into the share: the copy on the share's disk before it goes into place
	// In place: both sides as they then are, for the manifest.
	uint64_t shareSize = 0;
	int64_t shareMtimeNs = 0;
	uint64_t cardSize = 0;
	uint32_t cardFatTime = 0;
};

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
		finishing,
		releasing, ///< What it worked with given back, some files a piece: result is complete
		done
	} phase = Phase::start;
	Manifest manifest;
	std::string manifestText; ///< The manifest as read, or as it is being written
	size_t manifestAt = 0;    ///< Where in it (loading), or the files written (writing)
	int manifestFd = -1;      ///< Its temporary file, while it is written
	bool manifestOk = true;
	std::future<bool> manifestPlaced; ///< placeManifestLater()'s
	std::future<bool> logWritten;
	uint32_t serial = 0;
	bool newCard = false;  ///< A card the last sync didn't see (share_sync_plan.h)
	int64_t listedAt = 0;
	std::vector<ShareFile> share;
	std::vector<CardFile> card;
	std::vector<uint64_t> cardWritesListed; ///< Options::cardWrites of each of card, as it was listed
	std::set<std::string> inUse;
	/// The share's own names for the synced folders, by the card's ("SONGS": "Songs").
	std::map<std::string, std::string> shareTop;

	/// Both sides' files by key: the planner's unit.
	struct Group {
		std::string key;
		std::vector<size_t> share; ///< More than one: names that differ only in case
		std::optional<size_t> card;
	};
	std::unordered_map<std::string, size_t> groupAt;
	std::vector<Group> groups;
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
	std::vector<std::pair<bool, std::string>> toHash;
	size_t hashing = 0;
	uint64_t hashOffset = 0;
	uint64_t hashValue = kHashStart;
	int hashFd = -1;
	FIL hashFile{};
	bool hashFileOpen = false;

	std::vector<Action> actions;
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
	void addShare(ShareFile file) {
		share.push_back(std::move(file));
		groupFor(key(share.back().path)).share.push_back(share.size() - 1);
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
		return at == groupAt.end() || groups[at->second].share.empty() ? nullptr : &share[groups[at->second].share[0]];
	}
	CardFile* cardOf(std::string const& k) {
		auto const at = groupAt.find(k);
		return at == groupAt.end() || !groups[at->second].card ? nullptr : &card[*groups[at->second].card];
	}
	/// A card path's name in the share: its synced folder as the share names it.
	std::string sharePathOf(std::string const& path) const {
		size_t const slash = path.find('/');
		auto const at = shareTop.find(key(path.substr(0, slash)));
		if (at == shareTop.end()) {
			return path;
		}
		return slash == std::string::npos ? at->second : at->second + path.substr(slash);
	}
	/// A share path's name on the card: its synced folder as the card names it.
	static std::string cardPathOf(std::string const& path) {
		size_t const slash = path.find('/');
		return slash == std::string::npos ? key(path) : key(path.substr(0, slash)) + path.substr(slash);
	}
	/// The groups [from, to) as the planner takes them.
	void subset(size_t from, size_t to, std::vector<ShareFile>& s, std::vector<CardFile>& c) const {
		for (size_t i = from; i < to; i++) {
			for (size_t const at : groups[i].share) {
				s.push_back(share[at]);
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
	void planPiece();
	void actPiece();
	bool beginAction(Action const& action);
	Outcome transferPiece(Transfer& t);
	Outcome startToCard(Transfer& t, std::string const& folder, std::string const& temp);
	Outcome pieceToCard(Transfer& t, std::string const& temp);
	Outcome startToShare(Transfer& t, std::string const& folder);
	Outcome pieceToShare(Transfer& t, std::string const& temp);
	void abandon(Transfer& t);
	void forgetIfSaved(Transfer const& t);
	void endAction(Action const& action, Transfer const* done);
	void writePiece();
	void finish();
	void releasePiece();
	std::optional<std::string> bakName(std::string const& path, uint64_t size, std::optional<uint64_t> hash);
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
		unlink(s.root(kTempName).c_str());
	}
	if (s.hashFd >= 0) {
		close(s.hashFd);
	}
	for (auto& t : s.transfers) {
		if (t.flushed.valid()) {
			t.flushed.wait();
		}
		if (!t.toCard && (t.shareFd >= 0 || t.checked)) { // its temporary file: open, or whole and not in place yet
			unlink(s.root(join(parentOf(t.to), kTempName)).c_str());
		}
		if (t.shareFd >= 0) {
			close(t.shareFd);
		}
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
	struct stat st{};
	if (stat(options.shareRoot.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
		result.noShare = true;
		result.done = true;
		phase = Phase::done;
		return;
	}
	manifestText = readWhole(root(kManifestName));
	phase = Phase::loading;
}

void Sync::State::loadPiece() {
	for (size_t n = 0; n < kManifestLinesAPiece && manifestAt < manifestText.size(); n++) {
		size_t end = manifestText.find('\n', manifestAt);
		if (end == std::string::npos) {
			end = manifestText.size();
		}
		std::string_view const line(manifestText.data() + manifestAt, end - manifestAt);
		bool const first = manifestAt == 0;
		manifestAt = end + 1;
		if (!manifest.readLine(line, first)) {
			manifest = {}; // not a manifest of ours: as if there were none
			manifestAt = manifestText.size();
		}
	}
	if (manifestAt >= manifestText.size()) {
		manifestText.clear();
		manifestAt = 0;
		listStart();
	}
}

void Sync::State::listStart() {
	serial = cardSerial().value_or(0);
	newCard = manifest.cardSerial.has_value() && *manifest.cardSerial != serial;
	listedAt = now();
	// The share's own names for the synced folders: any case (Windows makes "Songs"), not a link.
	std::error_code error;
	for (auto const& entry : std::filesystem::directory_iterator(options.shareRoot, error)) {
		std::error_code typeError;
		if (entry.symlink_status(typeError).type() != std::filesystem::file_type::directory) {
			continue;
		}
		std::string const name = entry.path().filename().string();
		for (char const* folder : kFolders) {
			if (key(name) == folder && !shareTop.contains(folder)) {
				shareTop[folder] = name;
			}
		}
	}
	if (exportOnly) {
		// Only these paths, and the manifest's card serial is kept: an export never decides the card is new.
		serial = manifest.cardSerial.value_or(serial);
		newCard = false;
		for (auto const& path : exportPaths) {
			FILINFO info{};
			if (f_stat(path.c_str(), &info) == FR_OK && (info.fattrib & AM_DIR) == 0 && !cardOf(key(path))) {
				addCard(cardFile(path, info));
				if (auto found = findShare(options.shareRoot, path)) {
					addShare(*found);
				}
			}
		}
		phase = Phase::needing;
		return;
	}
	if (options.inUse) {
		inUse = options.inUse();
	}
	for (char const* folder : kFolders) {
		// One the share lacks is made: somewhere to drop files. (A file or a link of that name: left, and not listed.)
		if (!shareTop.contains(folder) && mkdir(root(folder).c_str(), 0775) == 0) {
			shareTop[folder] = folder;
		}
		toList.emplace_back(true, folder);
		if (auto const at = shareTop.find(folder); at != shareTop.end()) {
			toList.emplace_back(false, at->second);
		}
	}
	phase = Phase::listing;
}

void Sync::State::listPiece() {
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
		else {
			std::error_code error;
			shareDir = std::filesystem::directory_iterator(root(listPath), error);
			listOpen = !error;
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
				continue;
			}
			std::string const path = join(listPath, name);
			struct stat st{};
			if (lstat(root(path).c_str(), &st) != 0) { // a link isn't followed: a folder, or a file, of its own only
				continue;
			}
			if (S_ISDIR(st.st_mode)) {
				toList.emplace_back(false, path);
			}
			else if (S_ISREG(st.st_mode)) {
				addShare({.path = path, .size = uint64_t(st.st_size), .mtimeNs = mtimeNs(st)});
			}
		}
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
	                  .inUse = inUse};
	Needed const needed = hashesNeeded(input);
	for (auto const& p : needed.share) {
		toHash.emplace_back(false, p);
	}
	for (auto const& p : needed.card) {
		toHash.emplace_back(true, p);
	}
	if (exportOnly) { // saved again in FAT's same two seconds, at the same size: only its content tells
		for (size_t i = grouped; i < end; i++) {
			if (groups[i].card && groups[i].share.size() == 1) {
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
	long got = -1;
	if (onCard) {
		UINT n = 0;
		if (readHeld(hashFile, hashFileOpen, path, hashOffset, buffer.data(), buffer.size(), n) == FR_OK) {
			got = long(n);
		}
	}
	else {
		if (hashFd < 0) {
			hashFd = open(root(path).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
		}
		got = hashFd < 0 ? -1 : long(pread(hashFd, buffer.data(), buffer.size(), off_t(hashOffset)));
	}
	if (got > 0) {
		hashValue = hashMore(hashValue, buffer.data(), size_t(got));
		hashOffset += uint64_t(got);
		return;
	}
	if (got == 0) { // the end: the hash is known
		if (onCard) {
			cardOf(key(path))->hash = hashValue;
		}
		else {
			shareOf(key(path))->hash = hashValue;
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
	hashing++;
	hashOffset = 0;
	hashValue = kHashStart;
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
	                  .inUse = inUse};
	for (auto const& action : share_sync::plan(input)) {
		// The start song's copy into the share (a new card's, with the share's old one kept as .bak) is never left for
		// later: the card stops being new to the manifest with this sync, and the start song is one small file.
		bool const startSong = key(action.path) == kStartSong;
		if ((!options.writeCard && action.op == Op::toCard)
		    || (!options.writeShare && action.op == Op::toShare && !startSong)) {
			continue; // a later sync takes it
		}
		if (action.op == Op::toCard || action.op == Op::toShare) {
			result.toCopy++;
		}
		actions.push_back(action);
	}
	grouped = end;
}

std::optional<std::string> Sync::State::bakName(std::string const& path, uint64_t size, std::optional<uint64_t> hash) {
	// The same content kept already: no second .bak.
	bool const compare = hash.has_value() && size <= kDedupeBytes;
	for (int n = 0;; n++) {
		std::string const name = n == 0 ? path + ".bak" : path + "." + std::to_string(n) + ".bak";
		struct stat st{};
		if (lstat(root(name).c_str(), &st) != 0) {
			return name;
		}
		if (compare && S_ISREG(st.st_mode) && uint64_t(st.st_size) == size && hashShareFile(root(name)) == hash) {
			return std::nullopt;
		}
	}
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
		if (action.keepBak) { // the card's file, changed too, kept in the share first
			if (auto bak = bakName(s->path, c->size, c->hash)) {
				transfers.push_back({.toCard = false, .bak = true, .from = c->path, .to = *bak, .size = c->size,
				                     .fromFatTime = c->fatTime, .writesAtListing = writesAtListing});
			}
		}
		transfers.push_back({.toCard = true, .from = s->path, .to = c != nullptr ? c->path : cardPathOf(s->path),
		                     .size = s->size, .fromMtimeNs = s->mtimeNs, .targetThere = c != nullptr,
		                     .targetSize = c != nullptr ? c->size : 0, .targetFatTime = c != nullptr ? c->fatTime : 0,
		                     .writesAtListing = writesAtListing});
		return true;
	}
	Transfer t{.toCard = false, .from = c->path, .to = s != nullptr ? s->path : sharePathOf(c->path), .size = c->size,
	           .fromFatTime = c->fatTime, .targetThere = s != nullptr, .targetSize = s != nullptr ? s->size : 0,
	           .targetMtimeNs = s != nullptr ? s->mtimeNs : 0, .writesAtListing = writesAtListing};
	if (action.keepBak && s != nullptr) { // the share's file, changed too, kept as .bak first
		std::optional<uint64_t> hash = s->hash;
		if (!hash && s->size <= kDedupeBytes) {
			hash = hashShareFile(root(s->path));
		}
		if (auto bak = bakName(s->path, s->size, hash)) {
			if (rename(root(s->path).c_str(), root(*bak).c_str()) != 0) {
				fail("keeping " + s->path + " as " + *bak + ": " + std::strerror(errno));
				return false;
			}
			result.baks++;
			log("kept the share's old " + s->path + " as " + nameOf(*bak));
			t.movedToBak = *bak;
			t.targetThere = false;
		}
	}
	transfers.push_back(std::move(t));
	return true;
}

Outcome Sync::State::transferPiece(Transfer& t) {
	std::string const folder = parentOf(t.to);
	std::string const temp = t.toCard ? join(folder, kTempName) : root(join(folder, kTempName));
	if (!t.started) {
		t.started = true;
		return t.toCard ? startToCard(t, folder, temp) : startToShare(t, folder);
	}
	return t.toCard ? pieceToCard(t, temp) : pieceToShare(t, temp);
}

Outcome Sync::State::startToCard(Transfer& t, std::string const& folder, std::string const& temp) {
	auto const free = cardFreeBytes();
	if (free && *free < t.size + 64 * 1024) { // the copy, and room for its folder's entries
		return Outcome::full;
	}
	t.shareFd = open(root(t.from).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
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
	if (t.stage == Stage::closed) {
		// The file it replaces still the one listed: a save since then is never copied over. Then out of the way.
		FRESULT const there = f_stat(t.to.c_str(), &info);
		// (The engine's count of its writes too: a save the same size in FAT's same two seconds looks the same.)
		bool const asListed = t.targetThere ? there == FR_OK && sameCard(info, t.targetSize, t.targetFatTime)
		                                          && writesTo(t.to) == t.writesAtListing
		                                    : there == FR_NO_FILE;
		if (!asListed) {
			return Outcome::changed;
		}
		if (t.targetThere && f_unlink(t.to.c_str()) != FR_OK) {
			return Outcome::failed;
		}
		t.stage = Stage::cleared;
		return Outcome::more;
	}
	if (t.stage == Stage::cleared) { // into place (a file saved under the name since the last piece: left as it is)
		FRESULT const r = f_rename(temp.c_str(), t.to.c_str());
		return r == FR_OK ? Outcome::done : r == FR_EXIST ? Outcome::changed : Outcome::failed;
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
		return Outcome::more;
	}
	// The end. The source still the one listed, start to end (not replaced by a rename either).
	if (t.offset != t.size || stat(root(t.from).c_str(), &st) != 0 || st.st_ino != t.shareIno
	    || !sameShare(st, t.size, t.fromMtimeNs)) {
		return Outcome::changed;
	}
	close(t.shareFd);
	t.shareFd = -1;
	t.cardOpen = false;
	{
		CardFlushesHeld const held(options);
		if (f_close(&t.card) != FR_OK || f_stat(temp.c_str(), &info) != FR_OK) {
			return Outcome::failed;
		}
	}
	if (options.flushCard && !options.flushCard()) { // whole on the disk before it takes the old one's place
		return Outcome::failed;
	}
	// Both sides as they will be once in place (a rename keeps the time).
	t.shareSize = t.size;
	t.shareMtimeNs = t.fromMtimeNs;
	t.cardSize = info.fsize;
	t.cardFatTime = fatTimeOf(info);
	t.stage = Stage::closed;
	return Outcome::more;
}

Outcome Sync::State::startToShare(Transfer& t, std::string const& folder) {
	if (!makeShareFolders(options.shareRoot, folder)) {
		return Outcome::failed;
	}
	FILINFO info{};
	if (f_stat(t.from.c_str(), &info) != FR_OK || !sameCard(info, t.size, t.fromFatTime)) {
		return Outcome::changed;
	}
	t.writesAtStart = writesTo(t.from);
	return Outcome::more; // the temporary file is the next piece's
}

Outcome Sync::State::pieceToShare(Transfer& t, std::string const& temp) {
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
		bool const closed = close(t.shareFd) == 0;
		t.shareFd = -1;
		if (!flushed || !closed) {
			return Outcome::failed;
		}
		if (!cardAsListed()) {
			return Outcome::changed;
		}
		t.checked = true;
		return Outcome::more;
	}
	if (t.checked) { // into place
		if (writesTo(t.from) != t.writesAtStart) { // saved since the last piece
			return Outcome::changed;
		}
		struct stat st{};
		bool const there = lstat(root(t.to).c_str(), &st) == 0;
		bool const asListed = t.targetThere ? there && sameShare(st, t.targetSize, t.targetMtimeNs) : !there;
		if (!asListed) { // changed in the share since the listing: never copied over
			return Outcome::changed;
		}
		if (rename(temp.c_str(), root(t.to).c_str()) != 0 || stat(root(t.to).c_str(), &st) != 0) {
			return Outcome::failed;
		}
		t.shareSize = uint64_t(st.st_size);
		t.shareMtimeNs = mtimeNs(st);
		t.cardSize = t.size;
		t.cardFatTime = t.fromFatTime;
		return Outcome::done;
	}
	if (t.shareFd < 0) {
		t.shareFd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664);
		return t.shareFd < 0 ? Outcome::failed : Outcome::more;
	}
	if (writesTo(t.from) != t.writesAtStart) { // the time and size are checked at the end: a folder lookup each
		return Outcome::changed;
	}
	UINT got = 0;
	if (readHeld(t.card, t.cardOpen, t.from, t.offset, buffer.data(), buffer.size(), got) != FR_OK) {
		return cardAsListed() ? Outcome::failed : Outcome::changed; // saved over: its old clusters gone
	}
	if (got > 0) {
		if (write(t.shareFd, buffer.data(), got) != ssize_t(got)) {
			return Outcome::failed;
		}
		t.hash = hashMore(t.hash, buffer.data(), got);
		t.offset += got;
		return Outcome::more;
	}
	if (t.offset != t.size) {
		return Outcome::changed;
	}
	f_close(&t.card);
	t.cardOpen = false;
	t.flushed = flushLater(t.shareFd); // off the firmware's thread: a disk's flush can take a while
	return Outcome::more;
}

void Sync::State::abandon(Transfer& t) {
	if (t.flushed.valid()) {
		t.flushed.wait();
	}
	if (t.shareFd >= 0) {
		close(t.shareFd);
		t.shareFd = -1;
	}
	if (t.cardOpen) {
		f_close(&t.card);
		t.cardOpen = false;
	}
	if (t.started) {
		std::string const temp = join(parentOf(t.to), kTempName);
		if (t.toCard) {
			f_unlink(temp.c_str());
		}
		else {
			unlink(root(temp).c_str());
		}
	}
	struct stat st{};
	if (!t.movedToBak.empty() && lstat(root(t.to).c_str(), &st) != 0
	    && rename(root(t.movedToBak).c_str(), root(t.to).c_str()) == 0) {
		result.baks--;
		log("put the share's " + t.to + " back from " + nameOf(t.movedToBak));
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

void Sync::State::endAction(Action const& action, Transfer const* done) {
	actionBegun = false;
	acting++;
	if (done != nullptr) { // both sides as the copy left them, and the content they hold
		manifest.put({.path = done->toCard ? done->from : done->to, .hash = done->hash, .shareSize = done->shareSize,
		              .shareMtimeNs = done->shareMtimeNs, .cardSize = done->cardSize,
		              .cardFatTime = done->cardFatTime});
	}
	(void)action;
	transfers.clear();
}

void Sync::State::actPiece() {
	if (acting >= actions.size()) {
		phase = Phase::writing;
		return;
	}
	Action const& action = actions[acting];
	std::string const k = key(action.path);
	if (action.op == Op::skip) {
		static char const* const why[] = {"", "a name the card can't hold", "still being copied in",
		                                  "in use by the loaded song"};
		(action.why == Skip::inUse ? result.skippedInUse
		 : action.why == Skip::busy ? result.skippedBusy
		                            : result.skippedBadName)++;
		log("skipped " + action.path + ": " + why[int(action.why)]);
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
		acting++;
		return;
	}
	if (!actionBegun) {
		actionBegun = true;
		if (!beginAction(action)) {
			endAction(action, nullptr);
		}
		return;
	}
	Transfer& t = transfers.front();
	Outcome const outcome = transferPiece(t);
	if (outcome == Outcome::more) {
		return;
	}
	std::string const where = t.toCard ? "onto the card" : "into the share";
	if (outcome != Outcome::done) {
		abandon(t);
		if (outcome == Outcome::full) {
			result.cardFull++;
			log("not copied " + where + ", the card is full: " + t.from);
		}
		else if (outcome == Outcome::changed) {
			result.skippedChanged++;
			forgetIfSaved(t);
			log("skipped " + action.path + ": changed while syncing (the next sync takes it)");
		}
		else {
			fail("copying " + t.from + " " + where);
		}
		endAction(action, nullptr);
		return;
	}
	if (t.bak) { // the .bak is in place: on to the copy
		result.baks++;
		log("kept the card's old " + t.from + " as " + nameOf(t.to));
		transfers.erase(transfers.begin());
		return;
	}
	result.copied++;
	log("copied " + where + ": " + (t.toCard ? t.from : t.to));
	endAction(action, &t);
}

void Sync::State::writePiece() {
	// Straight into a temporary file, some lines a piece, then flushed to the share's disk and put in place.
	std::string const temp = root(kTempName);
	if (manifestPlaced.valid()) {
		if (!ready(manifestPlaced)) {
			return;
		}
		if (!manifestPlaced.get()) {
			fail(std::string("writing the manifest ") + kManifestName);
		}
		phase = Phase::finishing;
		return;
	}
	if (manifestFd < 0) {
		manifest.cardSerial = serial;
		manifestFd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664);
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
		}
		unlink(temp.c_str());
		fail(std::string("writing the manifest ") + kManifestName);
		phase = Phase::finishing;
		return;
	}
	manifestPlaced = placeManifestLater(std::exchange(manifestFd, -1), temp, options.shareRoot, options.flushCardHere);
}

void Sync::State::finish() {
	if (!result.log.empty()) {
		if (!logWritten.valid()) { // The last of result.log: nothing adds to it from here on
			logWritten = std::async(std::launch::async, [this] {
				addToLog(root(kLogName), result.log);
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
	    & some(toHash) & some(actions) & some(inUse)) {
		phase = Phase::done;
	}
}

} // namespace share_sync
