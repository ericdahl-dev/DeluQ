#include "share_sync.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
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
/// twice (read whole, at once).
constexpr uint64_t kDedupeBytes = 4 * 1024 * 1024;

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

void listShare(std::string const& root, std::string const& folder, std::vector<ShareFile>& out) {
	std::error_code error;
	std::vector<std::string> names;
	for (auto const& entry : std::filesystem::directory_iterator(join(root, folder), error)) {
		names.push_back(entry.path().filename().string());
	}
	for (auto const& name : names) {
		if (leftOut(name)) {
			continue;
		}
		std::string const path = join(folder, name);
		struct stat st{};
		if (stat(join(root, path).c_str(), &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			listShare(root, path, out);
		}
		else if (S_ISREG(st.st_mode)) {
			out.push_back({.path = path, .size = uint64_t(st.st_size), .mtimeNs = mtimeNs(st)});
		}
	}
}

/// The share's file for this path, case ignored (the share folder's own name for each part), if there is one.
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
			if (key(name) == key(part)) {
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
	if (stat(join(root, folder).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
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

CardFile cardFile(std::string const& path, FILINFO const& info) {
	uint32_t const fatTime = uint32_t(info.fdate) << 16 | info.ftime;
	return {.path = path, .size = info.fsize, .fatTime = fatTime, .mtimeNs = fatTimeNs(fatTime)};
}

void listCard(std::string const& folder, std::vector<CardFile>& out) {
	DIR dir{};
	if (f_opendir(&dir, folder.c_str()) != FR_OK) {
		return;
	}
	std::vector<std::string> folders;
	FILINFO info{};
	while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
		std::string const name = info.fname;
		if (leftOut(name)) {
			continue;
		}
		std::string const path = join(folder, name);
		if ((info.fattrib & AM_DIR) != 0) {
			if (key(name) != "TEMP") { // the firmware's recordings not yet saved with a song
				folders.push_back(path);
			}
		}
		else {
			out.push_back(cardFile(path, info));
		}
	}
	f_closedir(&dir);
	for (auto const& sub : folders) {
		listCard(sub, out);
	}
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

/// A chunk of the card's file at this offset: the bytes read, or -1.
long readCard(std::string const& path, uint64_t offset, void* buffer, size_t size) {
	FIL file{};
	if (f_open(&file, path.c_str(), FA_READ) != FR_OK) {
		return -1;
	}
	UINT got = 0;
	bool const ok = f_lseek(&file, FSIZE_t(offset)) == FR_OK && f_read(&file, buffer, UINT(size), &got) == FR_OK;
	f_close(&file);
	return ok ? long(got) : -1;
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

/// One copy in progress: from one side to the other, a chunk a piece.
struct Transfer {
	bool toCard = false;
	std::string from;          ///< The source's path (the share's, relative to its root, or the card's)
	std::string to;            ///< Where it goes, the same way
	uint64_t size = 0;
	uint64_t offset = 0;
	uint64_t hash = kHashStart;
	int shareFd = -1;          ///< The share's side, open across pieces: its source, or its temporary file
	bool started = false;
};

struct Sync::State {
	Options options;
	bool exportOnly = false;
	std::vector<std::string> exportPaths;
	Result result;

	enum class Phase : uint8_t {
		start,
		loading,  ///< The manifest read, some lines a piece
		listing,  ///< Both sides listed
		hashing,
		planning,
		acting,
		writing,  ///< The manifest written, some lines a piece, then put in place
		finishing,
		done
	} phase = Phase::start;
	Manifest manifest;
	std::string manifestText; ///< The manifest as read, or as it is being written
	size_t manifestAt = 0;    ///< Where in it (loading), or the files written (writing)
	int manifestFd = -1;      ///< Its temporary file, while it is written
	uint32_t serial = 0;
	std::vector<ShareFile> share;
	std::vector<CardFile> card;
	std::set<std::string> inUse;
	// Hashes still to work out: [side (true: card), path]
	std::vector<std::pair<bool, std::string>> toHash;
	size_t hashing = 0;
	uint64_t hashOffset = 0;
	uint64_t hashValue = kHashStart;
	int hashFd = -1;
	std::vector<Action> actions;
	size_t acting = 0;
	std::vector<Transfer> transfers; ///< The current action's, in order (a .bak first, then the copy)
	bool actionBegun = false;
	std::vector<char> buffer;

	std::string root(std::string const& path) const { return join(options.shareRoot, path); }
	int64_t now() const { return options.nowNs ? options.nowNs() : systemNowNs(); }
	void log(std::string const& line) { result.log.push_back(timestamp() + " " + line); }
	void fail(std::string const& line) {
		result.failed = true;
		log("FAILED " + line);
	}

	/// Both sides' files by key (the first, if names clash but for case: the planner skips them).
	std::unordered_map<std::string, size_t> shareAt;
	std::unordered_map<std::string, size_t> cardAt;
	ShareFile* shareOf(std::string const& k) {
		auto const at = shareAt.find(k);
		return at == shareAt.end() ? nullptr : &share[at->second];
	}
	CardFile* cardOf(std::string const& k) {
		auto const at = cardAt.find(k);
		return at == cardAt.end() ? nullptr : &card[at->second];
	}
	void index() {
		shareAt.clear();
		cardAt.clear();
		for (size_t i = 0; i < share.size(); i++) {
			shareAt.try_emplace(key(share[i].path), i);
		}
		for (size_t i = 0; i < card.size(); i++) {
			cardAt.try_emplace(key(card[i].path), i);
		}
	}

	void begin();
	void loadPiece();
	void list();
	void writePiece();
	void hashPiece();
	void plan();
	void actPiece();
	bool beginAction(Action const& action);
	/// One piece of the transfer: whether it is finished (or failed: the action ends).
	bool transferPiece(Transfer& t, bool& failed, bool& full);
	void endAction(Action const& action, bool ok);
	void finish();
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

Sync::~Sync() {
	if (state_->manifestFd >= 0) {
		close(state_->manifestFd);
	}
	if (state_->hashFd >= 0) {
		close(state_->hashFd);
	}
	for (auto& t : state_->transfers) {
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
			s.list();
			break;
		case Phase::writing:
			s.writePiece();
			break;
		case Phase::hashing:
			s.hashPiece();
			break;
		case Phase::planning:
			s.plan();
			break;
		case Phase::acting:
			s.actPiece();
			break;
		case Phase::finishing:
			s.finish();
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
		phase = Phase::listing;
	}
}

void Sync::State::list() {
	serial = cardSerial().value_or(0);
	if (exportOnly) {
		// Only these paths, and the manifest's card serial is kept: an export never decides the card is new.
		serial = manifest.cardSerial.value_or(serial);
		for (auto const& path : exportPaths) {
			FILINFO info{};
			if (f_stat(path.c_str(), &info) == FR_OK && (info.fattrib & AM_DIR) == 0 && !cardOf(key(path))) {
				card.push_back(cardFile(path, info));
				if (auto found = findShare(options.shareRoot, path)) {
					share.push_back(*found);
				}
				index();
			}
		}
	}
	else {
		for (char const* folder : kFolders) {
			listShare(options.shareRoot, folder, share);
			listCard(folder, card);
		}
		if (options.inUse) {
			inUse = options.inUse();
		}
		index();
	}
	Input const input{.manifest = manifest, .share = share, .card = card, .nowNs = now(), .cardSerial = serial,
	                  .inUse = inUse};
	Needed const needed = hashesNeeded(input);
	for (auto const& p : needed.share) {
		toHash.emplace_back(false, p);
	}
	for (auto const& p : needed.card) {
		toHash.emplace_back(true, p);
	}
	phase = Phase::hashing;
}

void Sync::State::hashPiece() {
	if (hashing >= toHash.size()) {
		phase = Phase::planning;
		return;
	}
	auto const& [onCard, path] = toHash[hashing];
	long got = -1;
	if (onCard) {
		got = readCard(path, hashOffset, buffer.data(), buffer.size());
	}
	else {
		if (hashFd < 0) {
			hashFd = open(root(path).c_str(), O_RDONLY | O_CLOEXEC);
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
	hashing++;
	hashOffset = 0;
	hashValue = kHashStart;
}

void Sync::State::plan() {
	Input const input{.manifest = manifest, .share = share, .card = card, .nowNs = now(), .cardSerial = serial,
	                  .inUse = inUse};
	for (auto const& action : share_sync::plan(input)) {
		if ((!options.writeCard && action.op == Op::toCard) || (!options.writeShare && action.op == Op::toShare)) {
			continue; // a later sync takes it
		}
		if (action.op == Op::toCard || action.op == Op::toShare) {
			result.toCopy++;
		}
		actions.push_back(action);
	}
	phase = Phase::acting;
}

std::optional<std::string> Sync::State::bakName(std::string const& path, uint64_t size, std::optional<uint64_t> hash) {
	// The same content kept already: no second .bak.
	bool const compare = hash.has_value() && size <= kDedupeBytes;
	for (int n = 0;; n++) {
		std::string const name = n == 0 ? path + ".bak" : path + "." + std::to_string(n) + ".bak";
		struct stat st{};
		if (stat(root(name).c_str(), &st) != 0) {
			return name;
		}
		if (compare && uint64_t(st.st_size) == size && hashShareFile(root(name)) == hash) {
			return std::nullopt;
		}
	}
}

bool Sync::State::beginAction(Action const& action) {
	std::string const k = key(action.path);
	ShareFile* s = shareOf(k);
	CardFile* c = cardOf(k);
	transfers.clear();
	if (action.op == Op::toCard) {
		if (action.keepBak) { // the card's file, changed too, kept in the share first
			auto hash = c->hash;
			if (auto bak = bakName(s->path, c->size, hash)) {
				transfers.push_back({.toCard = false, .from = c->path, .to = *bak, .size = c->size});
			}
		}
		transfers.push_back(
		    {.toCard = true, .from = s->path, .to = c != nullptr ? c->path : s->path, .size = s->size});
	}
	else {
		std::string const to = s != nullptr ? s->path : c->path;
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
			}
		}
		transfers.push_back({.toCard = false, .from = c->path, .to = to, .size = c->size});
	}
	return true;
}

bool Sync::State::transferPiece(Transfer& t, bool& failed, bool& full) {
	std::string const folder = parentOf(t.to);
	std::string const cardTemp = join(folder, kTempName);
	std::string const shareTemp = root(join(folder, kTempName));
	if (!t.started) {
		t.started = true;
		if (t.toCard) {
			auto const free = cardFreeBytes();
			if (free && *free < t.size + 64 * 1024) { // the copy, and room for its folder's entries
				full = true;
				return true;
			}
			t.shareFd = open(root(t.from).c_str(), O_RDONLY | O_CLOEXEC);
			FIL file{};
			if (t.shareFd < 0 || !makeCardFolders(folder)
			    || f_open(&file, cardTemp.c_str(), FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
				failed = true;
				return true;
			}
			f_close(&file);
		}
		else {
			if (!makeShareFolders(options.shareRoot, folder)) {
				failed = true;
				return true;
			}
			t.shareFd = open(shareTemp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664);
			if (t.shareFd < 0) {
				failed = true;
				return true;
			}
		}
		return false;
	}
	if (t.toCard) {
		ssize_t const got = pread(t.shareFd, buffer.data(), buffer.size(), off_t(t.offset));
		if (got < 0) {
			failed = true;
		}
		else if (got > 0) {
			FIL file{};
			UINT written = 0;
			FRESULT r = f_open(&file, cardTemp.c_str(), FA_OPEN_APPEND | FA_WRITE);
			if (r == FR_OK) {
				r = f_write(&file, buffer.data(), UINT(got), &written);
				FRESULT const closed = f_close(&file);
				r = r == FR_OK ? closed : r;
			}
			if (r != FR_OK || written != UINT(got)) {
				full = r == FR_OK || r == FR_DENIED; // FatFs writes short when the card is full
				failed = !full;
				f_unlink(cardTemp.c_str());
				return true;
			}
			t.hash = hashMore(t.hash, buffer.data(), size_t(got));
			t.offset += uint64_t(got);
			return false;
		}
		close(t.shareFd);
		t.shareFd = -1;
		if (failed) {
			f_unlink(cardTemp.c_str());
			return true;
		}
		// Whole: into place.
		FRESULT const gone = f_unlink(t.to.c_str());
		if ((gone != FR_OK && gone != FR_NO_FILE) || f_rename(cardTemp.c_str(), t.to.c_str()) != FR_OK) {
			f_unlink(cardTemp.c_str());
			failed = true;
		}
		return true;
	}
	long const got = readCard(t.from, t.offset, buffer.data(), buffer.size());
	if (got > 0) {
		if (write(t.shareFd, buffer.data(), size_t(got)) != got) {
			failed = true;
		}
		else {
			t.hash = hashMore(t.hash, buffer.data(), size_t(got));
			t.offset += uint64_t(got);
			return false;
		}
	}
	failed = failed || got < 0;
	bool const closed = close(t.shareFd) == 0;
	t.shareFd = -1;
	if (!failed && closed && rename(shareTemp.c_str(), root(t.to).c_str()) == 0) {
		return true;
	}
	failed = true;
	unlink(shareTemp.c_str());
	return true;
}

void Sync::State::endAction(Action const& action, bool ok) {
	transfers.clear();
	actionBegun = false;
	acting++;
	if (!ok) {
		return;
	}
	// The manifest: both sides as they are now, and the content they hold.
	std::string const k = key(action.path);
	ShareFile* s = shareOf(k);
	CardFile* c = cardOf(k);
	std::string const sharePath = s != nullptr ? s->path : c->path;
	std::string const cardPath = c != nullptr ? c->path : s->path;
	struct stat st{};
	FILINFO info{};
	if (stat(root(sharePath).c_str(), &st) != 0 || f_stat(cardPath.c_str(), &info) != FR_OK) {
		return;
	}
	CardFile const now = cardFile(cardPath, info);
	manifest.put({.path = sharePath, .hash = 0, .shareSize = uint64_t(st.st_size), .shareMtimeNs = mtimeNs(st),
	              .cardSize = now.size, .cardFatTime = now.fatTime});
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
			endAction(action, false);
		}
		return;
	}
	Transfer& t = transfers.front();
	bool failed = false;
	bool full = false;
	if (!transferPiece(t, failed, full)) {
		return;
	}
	std::string const where = t.toCard ? "onto the card" : "into the share";
	if (full) {
		result.cardFull++;
		log("not copied " + where + ", the card is full: " + t.from);
		if (t.shareFd >= 0) {
			close(t.shareFd);
		}
		endAction(action, false);
		return;
	}
	if (failed) {
		if (t.shareFd >= 0) {
			close(t.shareFd);
		}
		fail("copying " + t.from + " " + where);
		endAction(action, false);
		return;
	}
	uint64_t const hash = t.hash;
	bool const bak = transfers.size() > 1;
	if (bak) { // the .bak is in place: on to the copy
		result.baks++;
		log("kept the card's old " + t.from + " as " + nameOf(t.to));
		transfers.erase(transfers.begin());
		return;
	}
	result.copied++;
	log("copied " + where + ": " + (t.toCard ? t.from : t.to));
	endAction(action, true);
	// The content both sides now hold.
	if (Known* known = manifest.find(k)) {
		known->hash = hash;
	}
}

void Sync::State::writePiece() {
	// Straight into a temporary file, some lines a piece, then into place.
	std::string const temp = root(kTempName);
	if (manifestFd < 0) {
		manifest.cardSerial = serial;
		manifestFd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0664);
		manifestText = manifest.header();
	}
	for (size_t n = 0; n < kManifestLinesAPiece && manifestAt < manifest.files.size(); n++) {
		manifestText += Manifest::line(manifest.files[manifestAt++]);
	}
	bool ok = manifestFd >= 0
	          && write(manifestFd, manifestText.data(), manifestText.size()) == ssize_t(manifestText.size());
	manifestText.clear();
	if (ok && manifestAt < manifest.files.size()) {
		return;
	}
	if (manifestFd >= 0) {
		ok = close(manifestFd) == 0 && ok;
		manifestFd = -1;
	}
	if (!ok || rename(temp.c_str(), root(kManifestName).c_str()) != 0) {
		unlink(temp.c_str());
		fail(std::string("writing the manifest ") + kManifestName);
	}
	phase = Phase::finishing;
}

void Sync::State::finish() {
	if (!result.log.empty()) {
		std::string log = readWhole(root(kLogName));
		for (auto const& line : result.log) {
			log += line + "\n";
		}
		if (log.size() > kLogLimit) { // the newest half, from a line's start
			size_t cut = log.size() - kLogLimit / 2;
			size_t const line = log.find('\n', cut);
			cut = line == std::string::npos ? log.size() : line + 1;
			log = log.substr(cut);
		}
		writeWhole(root(kLogName), log);
	}
	result.done = true;
	phase = Phase::done;
}

} // namespace share_sync
