// The share sync's executor end to end (share_sync.h): a temp share folder and a temp FAT image (mkfs.fat), the card
// through the firmware's FatFs (test_card_image.h), the result read back with mtools and from the share folder.
#include "CppUTest/TestHarness.h"
#include "share_sync.h"
#include "ff.h"
#include "sample_files.h"
#include "test_card_image.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace fs = std::filesystem;
using share_sync::Sync;

namespace {
std::atomic<ino_t> failDirectorySync{0};
std::atomic<bool> directorySyncFailed{false};
thread_local fs::path replaceAtRename;
thread_local fs::path clientFile;
thread_local bool clientRenamed = false;
thread_local fs::path openAtRename; ///< Opened for writing as beforeRename() is told of its name: clientWriter
thread_local int clientWriter = -1;
}

namespace {
// The share's disk, as slow as a test says, or hanging. The card's image isn't on it.
std::atomic<unsigned> shareCallTakesUs{0};
std::atomic<bool> shareHangs{false};
std::atomic<ino_t> slowBut{0}; ///< The card's image
std::atomic<unsigned> shareCalls{0};
thread_local unsigned shareCallsHere = 0;
void shareCall(int fd) {
	struct stat st{};
	if (slowBut == 0 || (fd >= 0 && fstat(fd, &st) == 0 && st.st_ino == slowBut)) {
		return;
	}
	shareCalls++;
	shareCallsHere++;
	usleep(shareCallTakesUs);
	while (shareHangs) {
		usleep(1000);
	}
}
} // namespace

extern "C" int __real_fsync(int fd);
extern "C" int __wrap_fsync(int fd) {
	shareCall(fd);
	struct stat st{};
	ino_t const failInode = failDirectorySync.load();
	if (failInode != 0 && fstat(fd, &st) == 0 && S_ISDIR(st.st_mode) && st.st_ino == failInode) {
		directorySyncFailed = true;
		errno = EIO;
		return -1;
	}
	return __real_fsync(fd);
}

namespace {
thread_local std::string lastWords; ///< What clientWriter writes, before it closes, as the sync asks who writes the file
thread_local unsigned reads = 0; ///< Of files, but for the card's image
thread_local ino_t cardImage = 0;
void countRead(int fd) {
	struct stat st{};
	reads += fstat(fd, &st) == 0 && st.st_ino != cardImage ? 1 : 0;
}
thread_local unsigned names = 0; ///< Tried for a file in the share
void clientFinishes(int fd, int command) {
	shareCall(fd);
	struct stat asked{}, open{};
	if (command == F_SETLEASE && !lastWords.empty() && clientWriter >= 0 && fstat(fd, &asked) == 0
	    && fstat(clientWriter, &open) == 0 && asked.st_ino == open.st_ino) {
		std::string const words = std::exchange(lastWords, "");
		CHECK_EQUAL(ssize_t(words.size()), write(clientWriter, words.data(), words.size()));
		close(std::exchange(clientWriter, -1));
	}
}
} // namespace
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
int __real_fcntl(int fd, int command, ...);
int __real_fcntl64(int fd, int command, ...);
__attribute__((weak)) int __real___fcntl_time64(int fd, int command, ...); // not in every C library
int __wrap___fcntl_time64(int fd, int command, long value) {
	clientFinishes(fd, command);
	return __real___fcntl_time64(fd, command, value);
}
int __wrap_fcntl(int fd, int command, long value) {
	clientFinishes(fd, command);
	return __real_fcntl(fd, command, value);
}
int __wrap_fcntl64(int fd, int command, long value) {
	clientFinishes(fd, command);
	return __real_fcntl64(fd, command, value);
}
ssize_t __real_pread(int fd, void* to, size_t size, off_t offset);
ssize_t __real_pread64(int fd, void* to, size_t size, off64_t offset);
ssize_t __wrap_pread(int fd, void* to, size_t size, off_t offset) {
	shareCall(fd);
	countRead(fd);
	return __real_pread(fd, to, size, offset);
}
ssize_t __wrap_pread64(int fd, void* to, size_t size, off64_t offset) {
	shareCall(fd);
	countRead(fd);
	return __real_pread64(fd, to, size, offset);
}
ssize_t __real_write(int fd, void const* from, size_t size);
ssize_t __wrap_write(int fd, void const* from, size_t size) {
	shareCall(fd);
	return __real_write(fd, from, size);
}
int __real_openat(int folder, char const* name, int flags, mode_t mode);
int __real_openat64(int folder, char const* name, int flags, mode_t mode);
int __wrap_openat(int folder, char const* name, int flags, mode_t mode) {
	shareCall(-1);
	return __real_openat(folder, name, flags, mode);
}
int __wrap_openat64(int folder, char const* name, int flags, mode_t mode) {
	shareCall(-1);
	return __real_openat64(folder, name, flags, mode);
}
}
// NOLINTEND(readability-identifier-naming)

extern "C" int __real_rename(char const* from, char const* to);
namespace share_sync_test {
void shareRead(int fd) {
	shareCall(fd);
}
// After the sync has checked the destination, just before the kernel moves the files.
void beforeRename(char const* name) {
	if (!replaceAtRename.empty() && replaceAtRename.filename() == name) {
		fs::path const to = std::exchange(replaceAtRename, fs::path{});
		clientRenamed = __real_rename(clientFile.c_str(), to.c_str()) == 0;
	}
	if (!openAtRename.empty() && openAtRename.filename() == name) {
		clientWriter = open(std::exchange(openAtRename, fs::path{}).c_str(), O_WRONLY | O_CLOEXEC);
	}
}
} // namespace share_sync_test

namespace {
int stopAtChange = 0; ///< The process ends just before it changes a name in the share for the nth time; 0: never
void stopHere() {
	if (stopAtChange > 0 && --stopAtChange == 0) {
		_exit(0);
	}
}
} // namespace

extern "C" int __real_unlinkat(int folder, char const* name, int flags);
extern "C" int __wrap_unlinkat(int folder, char const* name, int flags) {
	shareCall(-1);
	stopHere();
	return __real_unlinkat(folder, name, flags);
}

extern "C" int __real_renameat2(int fromFolder, char const* from, int toFolder, char const* to, unsigned flags);
extern "C" int __wrap_renameat2(int fromFolder, char const* from, int toFolder, char const* to, unsigned flags) {
	shareCall(-1);
	names++;
	stopHere();
	share_sync_test::beforeRename(to);
	return __real_renameat2(fromFolder, from, toFolder, to, flags);
}

namespace {
constexpr int64_t kSecond = 1'000'000'000;

int64_t realNow() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch())
	    .count();
}

std::string run(std::string const& command) {
	std::string out;
	FILE* pipe = popen(command.c_str(), "r");
	if (pipe == nullptr) {
		return out;
	}
	char buffer[4096];
	for (size_t n; (n = fread(buffer, 1, sizeof(buffer), pipe)) > 0;) {
		out.append(buffer, n);
	}
	pclose(pipe);
	return out;
}

std::string readFile(fs::path const& path) {
	std::ifstream in(path, std::ios::binary);
	std::stringstream all;
	all << in.rdbuf();
	return all.str();
}

void writeFile(fs::path const& path, std::string const& content, int64_t ageSeconds = 60) {
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << content;
	// Old enough to copy: a share file changed in the last 5 s is still being copied in.
	auto const when = fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds);
	fs::last_write_time(path, when);
}

// The bound on a sync run a step at a time. Steps that only look whether the share's disk has flushed (in the
// background) do no work, so their count follows the disk's speed, not the sync's: a busy disk's flush takes hundreds
// of thousands of them. So the bound is time, far more than any flush takes: it ends a sync that never would.
class EndsInTime {
public:
	void check() const {
		if (std::chrono::steady_clock::now() - started_ > std::chrono::seconds(60)) {
			FAIL("the sync didn't end within 60 s");
		}
	}

private:
	std::chrono::steady_clock::time_point const started_ = std::chrono::steady_clock::now();
};

/// The files of one of the share's folders, hidden ones too.
std::set<std::string> namesIn(fs::path const& folder) {
	std::set<std::string> names;
	for (auto const& entry : fs::directory_iterator(folder)) {
		names.insert(entry.path().filename().string());
	}
	return names;
}

// A temp share folder and a temp card image, made fresh for each test.
struct Sides {
	fs::path dir;
	fs::path share;
	std::string image;

	explicit Sides(unsigned kib = 33 * 1024) {
		char name[] = "/tmp/share-sync-XXXXXX";
		dir = mkdtemp(name);
		share = dir / "share";
		fs::create_directories(share);
		image = (dir / "card.img").string();
		newCard(kib);
	}
	~Sides() {
		test_card::holdTime(0);
		test_card::unmount();
		fs::remove_all(dir);
	}
	// Another image (a deploy rebuilding card.img): a new volume serial.
	void newCard(unsigned kib = 33 * 1024, std::string const& format = "-F 32") {
		test_card::unmount();
		fs::remove(image);
		run("mkfs.fat -C " + format + " -n DELUGE " + image + " " + std::to_string(kib) + " > /dev/null 2>&1");
		run("mmd -i " + image + " ::SONGS ::SAMPLES ::KITS ::SYNTHS 2> /dev/null");
		CHECK(test_card::mount(image));
	}
	// A file put on the card from outside, as the run scripts make card.img (FatFs unmounted around it).
	void onCard(std::string const& path, std::string const& content) {
		test_card::unmount();
		fs::path const local = dir / "put";
		std::ofstream(local, std::ios::binary) << content;
		run("mcopy -o -i " + image + " " + local.string() + " ::" + path);
		CHECK(test_card::mount(image));
	}
	// A file on the card as mtools reads it ("" if not there).
	std::string card(std::string const& path) {
		test_card::unmount();
		std::string const out = run("mtype -i " + image + " ::" + path + " 2> /dev/null");
		CHECK(test_card::mount(image));
		return out;
	}
	// The names in one card folder, as mtools lists them (long names).
	std::string cardDir(std::string const& folder) {
		test_card::unmount();
		std::string const out = run("mdir -b -i " + image + " ::" + folder + " 2> /dev/null");
		CHECK(test_card::mount(image));
		return out;
	}
	share_sync::Options options() const { return {.shareRoot = share.string(), .nowNs = realNow}; }
	share_sync::Result sync(std::set<std::string> inUse = {}) {
		auto o = options();
		o.inUse = [inUse] { return inUse; };
		Sync s(o);
		s.run();
		CHECK(s.done());
		return s.result();
	}
};
} // namespace

TEST_GROUP(ShareSync){};

TEST(ShareSync, CopiesEachSidesNewFilesToTheOther) {
	Sides sides;
	writeFile(sides.share / "SONGS/FROMSHARE.XML", "<song>share</song>");
	writeFile(sides.share / "SAMPLES/DRUMS/KICK.WAV", std::string(100000, 'k'));
	sides.onCard("SYNTHS/FROMCARD.XML", "<sound>card</sound>");
	auto const r = sides.sync();
	CHECK(!r.failed);
	CHECK_EQUAL(3, r.copied);
	STRCMP_EQUAL("<song>share</song>", sides.card("SONGS/FROMSHARE.XML").c_str());
	CHECK(sides.card("SAMPLES/DRUMS/KICK.WAV") == std::string(100000, 'k'));
	STRCMP_EQUAL("<sound>card</sound>", readFile(sides.share / "SYNTHS/FROMCARD.XML").c_str());
	CHECK(fs::exists(sides.share / ".deluq-sync"));
	CHECK(readFile(sides.share / "SYNC-LOG.TXT").find("SONGS/FROMSHARE.XML") != std::string::npos);
	// No temporary file left on either side.
	CHECK(sides.cardDir("SONGS").find(".deluq-sync.tmp") == std::string::npos);
	CHECK((std::set<std::string>{"FROMCARD.XML"}) == namesIn(sides.share / "SYNTHS"));
}

TEST(ShareSync, ASecondSyncFindsNothingNew) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "a");
	sides.onCard("KITS/K.XML", "k");
	sides.sync();
	auto const r = sides.sync();
	CHECK_EQUAL(0, r.copied);
	CHECK_EQUAL(0, r.toCopy);
	CHECK_EQUAL(0, r.skipped());
}

TEST(ShareSync, AChangeInTheShareGoesOntoTheCard) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "one");
	sides.sync();
	writeFile(sides.share / "SONGS/A.XML", "two, longer", 30);
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.copied);
	CHECK_EQUAL(0, r.baks);
	STRCMP_EQUAL("two, longer", sides.card("SONGS/A.XML").c_str());
}

// Both changed since the last sync: the newer wins, the other is kept in the share as .bak.
TEST(ShareSync, BothChangedTheNewerWinsAndTheOldIsKeptAsBak) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "base");
	sides.sync();
	writeFile(sides.share / "SONGS/A.XML", "share edit", 600); // ten minutes ago
	sides.onCard("SONGS/A.XML", "card edit, newer");           // now
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.copied);
	CHECK_EQUAL(1, r.baks);
	STRCMP_EQUAL("card edit, newer", readFile(sides.share / "SONGS/A.XML").c_str());
	STRCMP_EQUAL("share edit", readFile(sides.share / "SONGS/A.XML.bak").c_str());
	STRCMP_EQUAL("card edit, newer", sides.card("SONGS/A.XML").c_str());
	// The .bak stays in the share: it never goes onto the card.
	CHECK(sides.cardDir("SONGS").find(".bak") == std::string::npos);
}

TEST(ShareSync, ABakNameTakenGetsANumber) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "base");
	writeFile(sides.share / "SONGS/A.XML.bak", "an older one");
	sides.sync();
	writeFile(sides.share / "SONGS/A.XML", "share edit", 600);
	sides.onCard("SONGS/A.XML", "card edit");
	sides.sync();
	STRCMP_EQUAL("an older one", readFile(sides.share / "SONGS/A.XML.bak").c_str());
	STRCMP_EQUAL("share edit", readFile(sides.share / "SONGS/A.XML.1.bak").c_str());
}

// The card's share of room runs out: what doesn't fit is reported and leaves nothing behind; what fits is copied.
TEST(ShareSync, ACardThatFillsUpLeavesNoPartialFile) {
	Sides sides(33 * 1024); // the smallest FAT32 mkfs.fat makes: about 32 MB
	writeFile(sides.share / "SAMPLES/HUGE.WAV", std::string(40 * 1024 * 1024, 'h'));
	writeFile(sides.share / "SONGS/SMALL.XML", "small");
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.cardFull);
	CHECK_EQUAL(1, r.copied);
	CHECK_EQUAL(2, r.toCopy);
	CHECK_FALSE(r.failed);
	STRCMP_EQUAL("small", sides.card("SONGS/SMALL.XML").c_str());
	std::string const samples = sides.cardDir("SAMPLES");
	CHECK(samples.find("HUGE") == std::string::npos);
	CHECK(samples.find(".deluq-sync.tmp") == std::string::npos);
}

// The deploy that changes the card from FAT32 to FAT16 with 32 KiB clusters (scripts/card-image.sh, Dex 6es2yqh8), then
// syncs on the new card: what the share has comes back onto it, and new files go both ways.
TEST(ShareSync, ACardChangedToFat16GetsTheShareBackAndSyncsBothWays) {
	Sides sides;
	sides.onCard("SONGS/SAVED1.XML", "saved on the old card");
	writeFile(sides.share / "SAMPLES/DRUMS/KICK.WAV", std::string(100000, 'k')); // over four clusters
	CHECK_EQUAL(2, sides.sync().copied);
	sides.newCard(192 * 1024, "-F 16 -s 64");
	CHECK_FALSE(sides.sync().failed);
	STRCMP_EQUAL("saved on the old card", sides.card("SONGS/SAVED1.XML").c_str());
	CHECK(sides.card("SAMPLES/DRUMS/KICK.WAV") == std::string(100000, 'k'));
	writeFile(sides.share / "KITS/A LONG NAME FROM THE SHARE.XML", "share");
	sides.onCard("SYNTHS/FROMCARD.XML", "card");
	CHECK_EQUAL(2, sides.sync().copied);
	CHECK(sides.cardDir("KITS").find("A LONG NAME FROM THE SHARE.XML") != std::string::npos);
	STRCMP_EQUAL("card", readFile(sides.share / "SYNTHS/FROMCARD.XML").c_str());
	CHECK_EQUAL(0, sides.sync().copied);
	test_card::unmount();
	STRCMP_EQUAL("sound\n", ::run("fsck.fat -n " + sides.image + " > /dev/null 2>&1 && echo sound").c_str());
	CHECK(test_card::mount(sides.image));
}

// Free space that the size check passes but the write runs out of (another file took it): no partial file either.
TEST(ShareSync, AWriteThatRunsOutOfRoomLeavesNoPartialFile) {
	Sides sides(33 * 1024);
	writeFile(sides.share / "SAMPLES/A.WAV", std::string(20 * 1024 * 1024, 'a'));
	writeFile(sides.share / "SAMPLES/B.WAV", std::string(20 * 1024 * 1024, 'b'));
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.copied);
	CHECK_EQUAL(1, r.cardFull);
	CHECK(sides.cardDir("SAMPLES").find(".deluq-sync.tmp") == std::string::npos);
}

TEST(ShareSync, AFileTheEngineHasLoadedIsNotCopiedOver) {
	Sides sides;
	writeFile(sides.share / "SAMPLES/KICK.WAV", "old kick");
	sides.sync();
	writeFile(sides.share / "SAMPLES/KICK.WAV", "new kick", 30);
	auto const r = sides.sync({"SAMPLES/KICK.WAV"});
	CHECK_EQUAL(1, r.skippedInUse);
	CHECK_EQUAL(0, r.copied);
	STRCMP_EQUAL("old kick", sides.card("SAMPLES/KICK.WAV").c_str());
	// Next time, no longer loaded, it goes.
	sides.sync();
	STRCMP_EQUAL("new kick", sides.card("SAMPLES/KICK.WAV").c_str());
}

TEST(ShareSync, BadNamesAndFilesStillBeingCopiedAreSkippedHiddenOnesLeftOut) {
	Sides sides;
	writeFile(sides.share / "SONGS/WHAT?.XML", "q");
	writeFile(sides.share / "SONGS/COPYING.XML", "c", 1);
	writeFile(sides.share / "SONGS/.DS_Store", "junk");
	writeFile(sides.share / "SONGS/._A.XML", "junk");
	writeFile(sides.share / "RECORDINGS/MASTER.WAV", "the share's own");
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.skippedBadName);
	CHECK_EQUAL(1, r.skippedBusy);
	CHECK_EQUAL(0, r.copied);
	CHECK(sides.cardDir("").find("RECORDINGS") == std::string::npos);
}

// A deploy rebuilt card.img (a new volume serial): the share's edits go back onto it, but the deploy's start song goes
// into the share, the share's kept as .bak.
TEST(ShareSync, ANewCardTakesTheSharesFilesButGivesItsStartSong) {
	Sides sides;
	writeFile(sides.share / "SONGS/HEADLESS.XML", "my start song");
	writeFile(sides.share / "SONGS/MINE.XML", "my edit");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/HEADLESS.XML", "the deploy's start song");
	sides.onCard("SONGS/MINE.XML", "the repo's version");
	sides.onCard("KITS/REPO.XML", "a repo kit");
	auto const r = sides.sync();
	CHECK_FALSE(r.failed);
	STRCMP_EQUAL("my edit", sides.card("SONGS/MINE.XML").c_str());
	STRCMP_EQUAL("my edit", readFile(sides.share / "SONGS/MINE.XML").c_str());
	STRCMP_EQUAL("the deploy's start song", readFile(sides.share / "SONGS/HEADLESS.XML").c_str());
	STRCMP_EQUAL("my start song", readFile(sides.share / "SONGS/HEADLESS.XML.bak").c_str());
	STRCMP_EQUAL("a repo kit", readFile(sides.share / "KITS/REPO.XML").c_str());
	CHECK_EQUAL(1, r.baks);
	CHECK_FALSE(fs::exists(sides.share / "SONGS/MINE.XML.bak"));
}

// The same start song again on the next deploy: one .bak of it is enough.
TEST(ShareSync, ANewCardKeepsNoSecondBakOfTheSameStartSong) {
	Sides sides;
	writeFile(sides.share / "SONGS/HEADLESS.XML", "my start song");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/HEADLESS.XML", "the deploy's start song");
	sides.sync();
	writeFile(sides.share / "SONGS/HEADLESS.XML", "my start song", 30);
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/HEADLESS.XML", "the deploy's start song");
	auto const r = sides.sync();
	CHECK_EQUAL(0, r.baks);
	CHECK_FALSE(fs::exists(sides.share / "SONGS/HEADLESS.XML.1.bak"));
	STRCMP_EQUAL("the deploy's start song", readFile(sides.share / "SONGS/HEADLESS.XML").c_str());
}

// In steps of one piece each, as between the main loop's slices: the same result as all at once.
TEST(ShareSync, StepByStepEndsAsAllAtOnce) {
	Sides sides;
	writeFile(sides.share / "SAMPLES/BIG.WAV", std::string(300000, 'b'));
	sides.onCard("SONGS/C.XML", "c");
	auto o = sides.options();
	o.chunkBytes = 4096;
	Sync s(o);
	unsigned steps = 0;
	EndsInTime const inTime;
	while (!s.step([] { return true; })) {
		steps++;
		inTime.check();
	}
	CHECK(steps > 70); // at least a piece a chunk
	CHECK_EQUAL(2, s.result().copied);
	CHECK(sides.card("SAMPLES/BIG.WAV") == std::string(300000, 'b'));
	STRCMP_EQUAL("c", readFile(sides.share / "SONGS/C.XML").c_str());
}

// An export: only what the engine saved goes into the share; nothing is written to the card.
TEST(ShareSync, AnExportCopiesOnlyThePathsSavedIntoTheShare) {
	Sides sides;
	sides.onCard("SONGS/SAVED.XML", "saved");
	sides.onCard("SONGS/OTHER.XML", "other");
	writeFile(sides.share / "SONGS/NEW.XML", "share only");
	unsigned const writesBefore = test_card::writes();
	Sync s(sides.options(), {"SONGS/SAVED.XML"});
	s.run();
	CHECK_EQUAL(1, s.result().copied);
	STRCMP_EQUAL("saved", readFile(sides.share / "SONGS/SAVED.XML").c_str());
	CHECK_FALSE(fs::exists(sides.share / "SONGS/OTHER.XML"));
	CHECK_EQUAL(writesBefore, test_card::writes());
	// The manifest knows it: the next whole sync doesn't copy it again.
	auto const r = sides.sync();
	CHECK_EQUAL(2, r.copied); // OTHER.XML out, NEW.XML in
}

TEST(ShareSync, NoShareFolderDoesNothing) {
	Sides sides;
	fs::remove_all(sides.share);
	auto const r = sides.sync();
	CHECK(r.noShare);
	CHECK_EQUAL(0, r.copied);
}

TEST(ShareSync, TheLogIsCutBackWhenItGrows) {
	Sides sides;
	writeFile(sides.share / "SYNC-LOG.TXT", std::string(share_sync::kLogLimit + 100, 'x') + "\n");
	writeFile(sides.share / "SONGS/A.XML", "a");
	sides.sync();
	auto const log = readFile(sides.share / "SYNC-LOG.TXT");
	CHECK(log.size() <= share_sync::kLogLimit);
	CHECK(log.find("SONGS/A.XML") != std::string::npos);
}

TEST(ShareSync, LeftoverTemporaryFilesAreRemovedFromTheCard) {
	Sides sides;
	sides.onCard("SONGS/.deluq-sync.tmp", "cut short");
	share_sync::removeCardLeftovers();
	CHECK(sides.cardDir("SONGS").find(".deluq-sync.tmp") == std::string::npos);
}

// A save exported while the song plays: every piece of the work is short, however big the library (the manifest of a
// card with the factory sounds and samples, about 900 files, and more). The codec's ring is 2.9 ms; the board is
// several times slower than a PC.
TEST(ShareSync, AnExportOfOneSaveIsShortPiecesWithABigLibrary) {
	Sides sides;
	share_sync::Manifest big{.cardSerial = share_sync::cardSerial()};
	for (int i = 0; i < 3000; i++) {
		big.put({.path = "SAMPLES/LIB/FILE" + std::to_string(i) + ".WAV", .hash = uint64_t(i), .shareSize = 1000,
		         .shareMtimeNs = 1, .cardSize = 1000, .cardFatTime = 1});
	}
	std::ofstream(sides.share / ".deluq-sync") << big.text();
	sides.onCard("SONGS/SAVED.XML", std::string(20000, 's'));
	Sync s(sides.options(), {"SONGS/SAVED.XML"});
	double worst = 0; // the thread's own time (a test machine busy with other work doesn't count)
	unsigned pieces = 0;
	while (true) {
		timespec start{};
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &start);
		bool const done = s.step([] { return true; });
		timespec end{};
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &end);
		worst = std::max(worst, double(end.tv_sec - start.tv_sec) + double(end.tv_nsec - start.tv_nsec) / 1e9);
		pieces++;
		if (done) {
			break;
		}
	}
	CHECK_EQUAL(1, s.result().copied);
	CHECK(readFile(sides.share / "SONGS/SAVED.XML") == std::string(20000, 's'));
	// The manifest read and written some lines a piece, on any machine.
	CHECK(pieces > 2 * 3000 / share_sync::kManifestLinesAPiece);
	// Under 0.5 ms on a PC, as measured; a work-per-piece that grows with the library (a scan of the manifest for each
	// file, say) takes tens of ms here. On a PC only: under qemu, or on the board, it takes many times as long.
#if defined(__i386__) || defined(__x86_64__)
	CHECK_TEXT(worst < 0.003, ("worst piece " + std::to_string(worst * 1e3) + " ms").c_str());
#endif
	// The manifest kept every file it knew, and the one saved.
	auto const back = share_sync::Manifest::parse(readFile(sides.share / ".deluq-sync"));
	CHECK_EQUAL(3001, back.files.size());
}

// The start-up sync writes only the card (the song loads from it next); what goes into the share waits for the sync
// after the load, which writes only the share (it runs while the song plays).
TEST(ShareSync, StartUpWritesTheCardAndTheSyncAfterTheLoadTheShare) {
	Sides sides;
	writeFile(sides.share / "SONGS/IN.XML", "in");
	sides.onCard("KITS/OUT.XML", "out");
	auto o = sides.options();
	o.writeShare = false;
	Sync first(o);
	first.run();
	CHECK_EQUAL(1, first.result().copied);
	CHECK_EQUAL(1, first.result().toCopy);
	STRCMP_EQUAL("in", sides.card("SONGS/IN.XML").c_str());
	CHECK_FALSE(fs::exists(sides.share / "KITS/OUT.XML"));
	o.writeShare = true;
	o.writeCard = false;
	writeFile(sides.share / "SONGS/LATER.XML", "later");
	Sync after(o);
	after.run();
	CHECK_EQUAL(1, after.result().copied);
	STRCMP_EQUAL("out", readFile(sides.share / "KITS/OUT.XML").c_str());
	STRCMP_EQUAL("", sides.card("SONGS/LATER.XML").c_str());
}

namespace {
// A file written on the card through FatFs, as the engine writes while the sync runs.
void engineWrites(std::string const& path, std::string const& content) {
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, path.c_str(), FA_CREATE_ALWAYS | FA_WRITE));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, content.data(), UINT(content.size()), &written));
	CHECK_EQUAL(FR_OK, f_close(&file));
}

std::string logOf(share_sync::Result const& r) {
	std::string all;
	for (auto const& line : r.log) {
		all += line + "\n";
	}
	return all;
}

// Runs a sync a piece at a time; after the first piece when `when()` holds, `between()` runs, once.
share_sync::Result stepWith(Sync& s, std::function<bool()> const& when, std::function<void()> const& between) {
	bool ran = false;
	EndsInTime const inTime;
	while (!s.step([] { return true; })) {
		if (!ran && when()) {
			between();
			ran = true;
		}
		inTime.check();
	}
	CHECK(ran);
	return s.result();
}

// The card's temporary copy, with something in it: a copy onto the card under way.
bool copyingOntoTheCard(std::string const& folder) {
	FILINFO info{};
	return f_stat((folder + "/.deluq-sync.tmp").c_str(), &info) == FR_OK && info.fsize > 0;
}

// A sync's pieces one at a time: the most card sectors one read or wrote, and the most time one took (the thread's own
// time: a test machine busy with other work doesn't count).
struct Pieces {
	unsigned long sectors = 0;
	double seconds = 0;
	unsigned count = 0;
};
Pieces measure(Sync& s) {
	Pieces worst;
	while (true) {
		unsigned long const before = test_card::sectors();
		timespec start{};
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &start);
		bool const done = s.step([] { return true; });
		timespec end{};
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &end);
		double const took = double(end.tv_sec - start.tv_sec) + double(end.tv_nsec - start.tv_nsec) / 1e9;
		worst.sectors = std::max(worst.sectors, test_card::sectors() - before);
		worst.seconds = std::max(worst.seconds, took);
		worst.count++;
		if (done) {
			return worst;
		}
	}
}

// The time bound, on a PC only (the same code under qemu, or on the board, takes many times as long: there the sector
// bound holds alone). Under a millisecond as measured; work that grows with the library (a lookup in a list for each
// file, a whole folder listed at once) takes 5 to 15 ms here.
bool shortEnough(Pieces const& p) {
#if defined(__i386__) || defined(__x86_64__)
	return p.seconds < 0.003;
#else
	(void)p;
	return true;
#endif
}
} // namespace

// The start-up sync of a new card keeps the share's old start song as .bak itself (the one copy into the share before
// the song loads), and the card is no longer new to the manifest after it: the sync after the load adds no second .bak
// (B1).
TEST(ShareSync, ANewCardsStartSongIsKeptAsBakByTheStartUpHalf) {
	Sides sides;
	writeFile(sides.share / "SONGS/HEADLESS.XML", "my start song");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/HEADLESS.XML", "the deploy's start song");
	auto o = sides.options();
	o.writeShare = false;
	Sync(o).run();
	STRCMP_EQUAL("the deploy's start song", readFile(sides.share / "SONGS/HEADLESS.XML").c_str());
	STRCMP_EQUAL("my start song", readFile(sides.share / "SONGS/HEADLESS.XML.bak").c_str());
	CHECK(share_sync::Manifest::parse(readFile(sides.share / ".deluq-sync")).cardSerial == share_sync::cardSerial());
	o.writeShare = true;
	o.writeCard = false;
	Sync after(o);
	after.run();
	CHECK_EQUAL(0, after.result().baks);
	CHECK_FALSE(fs::exists(sides.share / "SONGS/HEADLESS.XML.1.bak"));
}

// The share's old start song was being written as the new card started: it is left, and the deploy's choice stands at the
// next sync, whatever the share's date.
TEST(ShareSync, ANewCardsStartSongLeftAtStartUpStillGoesIntoTheShare) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/HEADLESS.XML";
	writeFile(shared, "my start song");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/HEADLESS.XML", "the deploy's start song");
	writeFile(shared, "my start song, edited", 1);
	auto o = sides.options();
	o.writeShare = false;
	Sync first(o);
	first.run();
	CHECK_EQUAL(1, first.result().skippedBusy);
	writeFile(shared, "my start song, edited", -60); // newer than the card's
	CHECK_EQUAL(1, sides.sync().baks);
	STRCMP_EQUAL("the deploy's start song", sides.card("SONGS/HEADLESS.XML").c_str());
	STRCMP_EQUAL("the deploy's start song", readFile(shared).c_str());
	STRCMP_EQUAL("my start song, edited", readFile(sides.share / "SONGS/HEADLESS.XML.bak").c_str());
	CHECK_EQUAL(0, sides.sync().copied);
}

// The share's file didn't fit on a new card: what the card has is the repo's, not a change of the player's. The sync after
// the load copied it over the share's, with no .bak.
TEST(ShareSync, AShareFileThatDoesntFitOnANewCardIsNotReplacedByTheCards) {
	Sides sides;
	std::string const mine(3 * 1024 * 1024, 'm');
	fs::path const shared = sides.share / "SAMPLES/A.WAV";
	writeFile(shared, mine);
	sides.sync();
	sides.newCard();
	sides.onCard("SAMPLES/A.WAV", "the repo's");
	sides.onCard("SAMPLES/FULL.BIN", std::string(31 * 1024 * 1024, 'f'));
	auto o = sides.options();
	o.writeShare = false;
	Sync first(o);
	first.run();
	CHECK_EQUAL(1, first.result().cardFull);
	o.writeShare = true;
	o.writeCard = false;
	Sync(o).run();
	CHECK(readFile(shared) == mine);
	STRCMP_EQUAL("the repo's", sides.card("SAMPLES/A.WAV").c_str());
	CHECK_EQUAL(FR_OK, f_unlink("SAMPLES/FULL.BIN"));
	fs::remove(sides.share / "SAMPLES/FULL.BIN");
	CHECK_EQUAL(1, sides.sync().copied); // with room it goes onto the card
	CHECK(sides.card("SAMPLES/A.WAV") == mine);
}

// A file left on a new card is a change once the player saves over it: both are kept.
TEST(ShareSync, ASaveOverAFileLeftOnANewCardIsKeptAndSoIsTheShares) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "mine");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/A.XML", "the repo's");
	writeFile(shared, "mine, edited", 1);
	CHECK_EQUAL(1, sides.sync().skippedBusy);
	writeFile(shared, "mine, edited");
	engineWrites("SONGS/A.XML", "box save");
	CHECK_EQUAL(1, sides.sync().baks);
	STRCMP_EQUAL("box save", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("box save", readFile(shared).c_str());
	STRCMP_EQUAL("mine, edited", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// A save on the box after a new card's start-up is not taken for the new card's: the next whole sync leaves it (B1).
TEST(ShareSync, ASaveAfterANewCardsStartUpIsNotOverwritten) {
	Sides sides;
	writeFile(sides.share / "SONGS/HEADLESS.XML", "my start song");
	writeFile(sides.share / "SONGS/A.XML", "a");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/HEADLESS.XML", "the deploy's start song");
	sides.onCard("SONGS/A.XML", "a");
	auto o = sides.options();
	o.writeShare = false;
	Sync(o).run();
	engineWrites("SONGS/A.XML", "box save");
	sides.sync();
	STRCMP_EQUAL("box save", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("box save", readFile(sides.share / "SONGS/A.XML").c_str());
}

// A share file changed while it is copied onto the card: not put in place, not marked the same; the next sync copies
// what it is now (B2).
TEST(ShareSync, AShareFileChangedWhileCopiedOntoTheCardIsLeftForTheNextSync) {
	Sides sides;
	writeFile(sides.share / "SAMPLES/BIG.WAV", std::string(64 * 1024, 'a'));
	auto o = sides.options();
	o.chunkBytes = 4096;
	Sync s(o);
	auto const r = stepWith(s, [] { return copyingOntoTheCard("SAMPLES"); },
	                        [&] { writeFile(sides.share / "SAMPLES/BIG.WAV", std::string(50000, 'b')); });
	CHECK_EQUAL(0, r.copied);
	CHECK(logOf(r).find("changed while syncing") != std::string::npos);
	STRCMP_EQUAL("", sides.card("SAMPLES/BIG.WAV").c_str());
	sides.sync();
	CHECK(sides.card("SAMPLES/BIG.WAV") == std::string(50000, 'b'));
}

// Written over in place as it is copied, at the same size and with its time put back, as a copy that keeps times does (Play
// pauses a copy for as long as the song plays): the card never gets the start of one version and the end of the other.
TEST(ShareSync, AShareFileWrittenOverAsItIsCopiedNeverMixesTwoVersions) {
	Sides sides;
	fs::path const shared = sides.share / "SAMPLES/BIG.WAV";
	std::string const first(64 * 1024, 'a');
	std::string const second(64 * 1024, 'b');
	writeFile(shared, first);
	auto o = sides.options();
	o.chunkBytes = 4096;
	Sync s(o);
	auto const r = stepWith(s, [] { return copyingOntoTheCard("SAMPLES"); },
	                        [&] {
		                        auto const time = fs::last_write_time(shared);
		                        std::fstream(shared, std::ios::binary | std::ios::in | std::ios::out) << second;
		                        fs::last_write_time(shared, time);
	                        });
	CHECK_EQUAL(0, r.copied);
	CHECK_EQUAL(1, r.skippedChanged);
	STRCMP_EQUAL("", sides.card("SAMPLES/BIG.WAV").c_str());
	CHECK_EQUAL(1, sides.sync().copied);
	CHECK(sides.card("SAMPLES/BIG.WAV") == second);
}

// A card file the engine saves again while it is copied into the share: the share keeps no torn copy marked the same
// (B2).
TEST(ShareSync, ACardFileSavedWhileCopiedIntoTheShareIsLeftForTheNextSync) {
	Sides sides;
	sides.onCard("SAMPLES/BIG.WAV", std::string(64 * 1024, 'a'));
	auto o = sides.options();
	o.chunkBytes = 4096;
	Sync s(o);
	fs::path const temp = sides.share / "SAMPLES/.deluq-sync.new";
	auto const r = stepWith(s, [&] { return fs::exists(temp) && fs::file_size(temp) > 0; },
	                        [&] { engineWrites("SAMPLES/BIG.WAV", std::string(50000, 'b')); });
	CHECK_EQUAL(0, r.copied);
	CHECK(logOf(r).find("changed while syncing") != std::string::npos);
	CHECK_FALSE(fs::exists(sides.share / "SAMPLES/BIG.WAV"));
	sides.sync();
	CHECK(readFile(sides.share / "SAMPLES/BIG.WAV") == std::string(50000, 'b'));
}

// The card's file saved over after the plan chose to copy the share's onto it: the save is never overwritten (S1).
TEST(ShareSync, ACardFileSavedAfterThePlanIsNotCopiedOver) {
	Sides sides;
	writeFile(sides.share / "SAMPLES/A.WAV", std::string(40000, 'a'));
	sides.sync();
	writeFile(sides.share / "SAMPLES/A.WAV", std::string(40000, 'b'), 30);
	auto o = sides.options();
	o.chunkBytes = 4096;
	Sync s(o);
	auto const r = stepWith(s, [] { return copyingOntoTheCard("SAMPLES"); },
	                        [&] { engineWrites("SAMPLES/A.WAV", "saved on the box"); });
	CHECK_EQUAL(0, r.copied);
	STRCMP_EQUAL("saved on the box", sides.card("SAMPLES/A.WAV").c_str());
	CHECK(readFile(sides.share / "SAMPLES/A.WAV") == std::string(40000, 'b'));
}

// The same with a save FAT can't tell from the file listed: the same size, in the same two seconds. The engine's count of
// its writes tells (Options::cardWrites). The save stays on the card, and the next sync takes it as a change of the
// card's: with the share's changed too, both are kept.
TEST(ShareSync, ASaveTheSameSizeInTheSameTwoSecondsIsNotCopiedOver) {
	Sides sides;
	test_card::holdTime(time(nullptr));
	engineWrites("SONGS/A.XML", std::string(40000, 'a'));
	sides.sync(); // the share has it: both sides known
	std::string const theirs(40000, 'c');
	writeFile(sides.share / "SONGS/A.XML", theirs, 30);
	std::string const saved(40000, 'S');
	uint64_t writes = 0;
	auto o = sides.options();
	o.chunkBytes = 4096;
	o.cardWrites = [&](std::string const& path) { return path == "SONGS/A.XML" ? writes : 0; };
	Sync s(o);
	auto const r = stepWith(s, [] { return copyingOntoTheCard("SONGS"); },
	                        [&] {
		                        engineWrites("SONGS/A.XML", saved);
		                        writes++;
	                        });
	CHECK_EQUAL(0, r.copied);
	CHECK(logOf(r).find("changed while syncing") != std::string::npos);
	CHECK(sides.card("SONGS/A.XML") == saved);
	auto const next = sides.sync();
	CHECK_EQUAL(1, next.baks);
	CHECK(sides.card("SONGS/A.XML") == saved);
	CHECK(readFile(sides.share / "SONGS/A.XML") == saved);
	CHECK(readFile(sides.share / "SONGS/A.XML.bak") == theirs);
}

// A file the engine loads after the sync listed the card: checked again before it is copied over (S2).
TEST(ShareSync, AFileLoadedAfterTheListingIsNotCopiedOver) {
	Sides sides;
	writeFile(sides.share / "KITS/K.XML", "old");
	sides.sync();
	writeFile(sides.share / "KITS/K.XML", "new", 30);
	unsigned asked = 0; // loaded after the sync first asks (at its listing)
	auto o = sides.options();
	o.inUse = [&] { return ++asked == 1 ? std::set<std::string>{} : std::set<std::string>{"KITS/K.XML"}; };
	Sync s(o);
	s.run();
	auto const r = s.result();
	CHECK_EQUAL(1, r.skippedInUse);
	STRCMP_EQUAL("old", sides.card("KITS/K.XML").c_str());
}

// The same for one loaded while it is being copied over (a sync asked for waits while a browser is open): looked at again as
// the copy is to take its place.
TEST(ShareSync, AFileLoadedWhileItIsCopiedOverStays) {
	Sides sides;
	std::string const old(40000, 'o');
	writeFile(sides.share / "SAMPLES/A.WAV", old);
	sides.sync();
	writeFile(sides.share / "SAMPLES/A.WAV", std::string(40000, 'n'), 30);
	bool loaded = false;
	auto o = sides.options();
	o.chunkBytes = 4096;
	o.inUse = [&] { return loaded ? std::set<std::string>{"SAMPLES/A.WAV"} : std::set<std::string>{}; };
	Sync s(o);
	auto const r = stepWith(s, [] { return copyingOntoTheCard("SAMPLES"); }, [&] { loaded = true; });
	CHECK(sides.card("SAMPLES/A.WAV") == old);
	CHECK_EQUAL(1, r.skippedInUse);
	CHECK_EQUAL(0, r.copied);
	CHECK(sides.cardDir("SAMPLES").find(".deluq-sync.tmp") == std::string::npos);
	CHECK_EQUAL(1, sides.sync().copied); // no longer loaded
}

// A folder link in the share (a loop, say) is not followed (S7).
TEST(ShareSync, LinksInTheShareAreNotFollowed) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "a");
	fs::create_directory_symlink("..", sides.share / "SONGS/LOOP");
	fs::create_symlink("A.XML", sides.share / "SONGS/LINK.XML");
	auto const r = sides.sync();
	CHECK_FALSE(r.failed);
	CHECK_EQUAL(1, r.copied);
	STRCMP_EQUAL("a", sides.card("SONGS/A.XML").c_str());
	CHECK(sides.cardDir("SONGS").find("LOOP") == std::string::npos);
}

// A second save in the same two seconds, the same size: FAT's time can't tell, the export still copies it (S9).
TEST(ShareSync, AnExportCopiesASecondSaveTheSameSizeInTheSameTwoSeconds) {
	Sides sides;
	engineWrites("SONGS/S.XML", "aaaa");
	Sync(sides.options(), {"SONGS/S.XML"}).run();
	STRCMP_EQUAL("aaaa", readFile(sides.share / "SONGS/S.XML").c_str());
	engineWrites("SONGS/S.XML", "bbbb");
	Sync(sides.options(), {"SONGS/S.XML"}).run();
	STRCMP_EQUAL("bbbb", readFile(sides.share / "SONGS/S.XML").c_str());
}

TEST(ShareSync, AnOverwriteChecksTheOtherSidesContentEvenWhenItsStampMatches) {
	Sides sides;
	test_card::holdTime(time(nullptr));
	char const* const path = "SONGS/A.XML";
	fs::path const shared = sides.share / path;
	engineWrites(path, "base");
	sides.sync();
	auto const stamp = fs::last_write_time(shared);
	writeFile(shared, "edit");
	fs::last_write_time(shared, stamp);
	engineWrites(path, "save");
	auto options = sides.options();
	options.chunkBytes = 2;
	Sync exported(options, {path});
	exported.run();
	CHECK_EQUAL(1, exported.result().baks);
	STRCMP_EQUAL("save", readFile(shared).c_str());
	STRCMP_EQUAL("edit", readFile(sides.share / "SONGS/A.XML.bak").c_str());

	engineWrites(path, "card"); // same size and same FAT time, with no write count since the last sync
	writeFile(shared, "a new share edit", -60);
	Sync imported(options);
	imported.run();
	CHECK_EQUAL(1, imported.result().baks);
	STRCMP_EQUAL("a new share edit", sides.card(path).c_str());
	STRCMP_EQUAL("card", readFile(sides.share / "SONGS/A.XML.1.bak").c_str());
}

// A save that FAT can't tell from the version the last sync left (the same size, in the same two seconds, or on a board
// whose clock isn't set) is a change of the card's like any other (Dex h6ftq0l0). No count of the engine's writes here: the
// engine may have started again since the save.
TEST(ShareSync, ASaveThatLooksUnchangedWinsOverAnOlderEditInTheShare) {
	Sides sides;
	test_card::holdTime(time(nullptr));
	fs::path const shared = sides.share / "SONGS/A.XML";
	engineWrites("SONGS/A.XML", "base");
	sides.sync();
	engineWrites("SONGS/A.XML", "save");
	writeFile(shared, "an older edit", 600);
	CHECK_EQUAL(1, sides.sync().baks);
	STRCMP_EQUAL("save", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("save", readFile(shared).c_str());
	STRCMP_EQUAL("an older edit", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// The same save with no export after it (the power went): the start-up's two halves bring it into the share.
TEST(ShareSync, ASaveThatLooksUnchangedReachesTheShareAfterARestart) {
	Sides sides;
	test_card::holdTime(time(nullptr));
	engineWrites("SONGS/A.XML", "base");
	sides.sync();
	engineWrites("SONGS/A.XML", "save");
	auto o = sides.options();
	o.writeShare = false;
	Sync(o).run();
	o.writeShare = true;
	o.writeCard = false;
	Sync(o).run();
	STRCMP_EQUAL("save", readFile(sides.share / "SONGS/A.XML").c_str());
	STRCMP_EQUAL("save", sides.card("SONGS/A.XML").c_str());
}

// A sync cut short after it copied the save, before its manifest: the save is still a change to the next one, which has only
// the older manifest to go by.
TEST(ShareSync, ASaveThatLooksUnchangedIsStillOneAfterASyncCutShort) {
	Sides sides;
	test_card::holdTime(time(nullptr));
	fs::path const shared = sides.share / "SONGS/A.XML";
	engineWrites("SONGS/A.XML", "base");
	sides.sync();
	engineWrites("SONGS/A.XML", "save");
	std::string const manifest = readFile(sides.share / ".deluq-sync");
	{
		Sync cut(sides.options());
		EndsInTime const inTime;
		while (cut.result().copied == 0) {
			CHECK_FALSE(cut.step([] { return true; }));
			inTime.check();
		}
	}
	CHECK(readFile(sides.share / ".deluq-sync") == manifest);
	writeFile(shared, "an older edit", 600);
	sides.sync();
	STRCMP_EQUAL("save", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("save", readFile(shared).c_str());
}

// A save that comes as the sync ends, its manifest already written, is the next sync's.
TEST(ShareSync, ASaveThatLooksUnchangedAsASyncEndsIsTheNextOnes) {
	Sides sides;
	test_card::holdTime(time(nullptr));
	engineWrites("SONGS/A.XML", "base");
	uint64_t writes = 0;
	auto o = sides.options();
	o.cardWrites = [&](std::string const&) { return writes; };
	Sync s(o);
	stepWith(s, [&] { return fs::exists(sides.share / ".deluq-sync"); },
	         [&] {
		         engineWrites("SONGS/A.XML", "save");
		         writes++;
	         });
	STRCMP_EQUAL("base", readFile(sides.share / "SONGS/A.XML").c_str());
	sides.sync();
	STRCMP_EQUAL("save", readFile(sides.share / "SONGS/A.XML").c_str());
}

// What it costs: a file is read again only if it was written since the last sync, and not while the song waits to load.
TEST(ShareSync, OnlyFilesWrittenSinceTheLastSyncAreReadAgain) {
	Sides sides;
	constexpr unsigned long kFileSectors = 2000;
	std::string const sample(kFileSectors * 512, 's');
	auto const sectorsOf = [](share_sync::Options const& o) {
		unsigned long const before = test_card::sectors();
		Sync(o).run();
		return test_card::sectors() - before;
	};
	engineWrites("SAMPLES/A.WAV", sample);
	sides.sync();
	CHECK(sectorsOf(sides.options()) < kFileSectors); // the lists and the FAT, no contents
	engineWrites("SAMPLES/A.WAV", sample);
	auto o = sides.options();
	o.writeShare = false;
	CHECK(sectorsOf(o) < kFileSectors);
	CHECK(sectorsOf(sides.options()) >= kFileSectors);
	CHECK(sectorsOf(sides.options()) < kFileSectors);
}

TEST(ShareSync, ACardConflictWaitsForTheBackupFolderAndItsParentToBeSynced) {
	Sides sides;
	char const* const path = "SONGS/NESTED/A.XML";
	writeFile(sides.share / path, "base");
	sides.sync();
	engineWrites(path, "the card's edit");
	writeFile(sides.share / path, "the share's newer edit", -60);

	for (char const* const folder : {"SONGS/NESTED", "SONGS"}) {
		struct stat st{};
		CHECK_EQUAL(0, stat((sides.share / folder).c_str(), &st));
		directorySyncFailed = false;
		failDirectorySync = st.st_ino;
		auto const r = sides.sync();
		failDirectorySync = 0;
		CHECK(directorySyncFailed.load());
		CHECK(r.failed);
		CHECK_EQUAL(0, r.copied);
		CHECK(logOf(r).find("couldn't sync SONGS/NESTED/A.XML.bak to disk") != std::string::npos);
		STRCMP_EQUAL("the card's edit", sides.card(path).c_str());
		STRCMP_EQUAL("the card's edit", readFile(sides.share / "SONGS/NESTED/A.XML.bak").c_str());
	}
	CHECK_EQUAL(1, sides.sync().copied); // the existing .bak is safe to reuse once its folder is synced
	STRCMP_EQUAL("the share's newer edit", sides.card(path).c_str());
}

TEST(ShareSync, ExportStagesAndParentFoldersDoNotFollowLinks) {
	Sides sides;
	fs::path const outside = sides.dir / "outside";
	fs::path const original = outside / "OLD.XML";
	writeFile(original, "leave this alone");
	fs::create_directories(sides.share / "SONGS");
	fs::create_directories(sides.share / "KITS");
	fs::path const stage = sides.share / "SONGS" / share_sync::kStageName;
	fs::path const rootStage = sides.share / share_sync::kStageName;
	fs::create_symlink(original, stage);
	fs::create_symlink(original, rootStage);
	fs::create_directory_symlink(outside, sides.share / "KITS/LINK");
	CHECK_EQUAL(FR_OK, f_mkdir("KITS/LINK"));
	engineWrites("SONGS/NEW.XML", "saved");
	engineWrites("KITS/LINK/NEW.XML", "not outside");
	Sync exported(sides.options(), {"SONGS/NEW.XML", "KITS/LINK/NEW.XML"});
	exported.run();
	CHECK_EQUAL(1, exported.result().copied);
	CHECK(exported.result().failed);
	STRCMP_EQUAL("leave this alone", readFile(original).c_str());
	STRCMP_EQUAL("saved", readFile(sides.share / "SONGS/NEW.XML").c_str());
	CHECK(fs::is_symlink(stage));
	CHECK(fs::is_symlink(rootStage));
	CHECK_FALSE(fs::exists(outside / "NEW.XML"));
}

TEST(ShareSync, BothSyncAndExportSkipCaseClashesAtEveryLevel) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "first root");
	writeFile(sides.share / "Songs/B.XML", "second root");
	writeFile(sides.share / "SAMPLES/Drums/A.WAV", "first folder");
	writeFile(sides.share / "SAMPLES/DRUMS/B.WAV", "second folder");
	writeFile(sides.share / "KITS/K.XML", "uppercase");
	writeFile(sides.share / "KITS/k.xml", "lowercase");
	writeFile(sides.share / "SYNTHS/Folder/A.XML", "folder");
	writeFile(sides.share / "SYNTHS/FOLDER", "plain file");
	CHECK_EQUAL(FR_OK, f_mkdir("SAMPLES/DRUMS"));
	CHECK_EQUAL(FR_OK, f_mkdir("SYNTHS/FOLDER"));
	std::vector<std::string> const paths = {"SONGS/A.XML", "SAMPLES/DRUMS/NEW.WAV", "KITS/K.XML", "SYNTHS/FOLDER/A.XML"};
	for (auto const& path : paths) {
		engineWrites(path, "saved on the card");
	}
	auto const check = [](share_sync::Result const& r) {
		CHECK_FALSE(r.failed);
		CHECK_EQUAL(0, r.copied);
		CHECK_EQUAL(4, r.skippedBadName);
		for (char const* const name : {"Songs", "Drums", "k.xml", "Folder"}) {
			CHECK(logOf(r).find(name) != std::string::npos);
		}
	};
	check(sides.sync());
	Sync exported(sides.options(), paths);
	exported.run();
	check(exported.result());
	STRCMP_EQUAL("saved on the card", sides.card("KITS/K.XML").c_str());
	STRCMP_EQUAL("uppercase", readFile(sides.share / "KITS/K.XML").c_str());
	STRCMP_EQUAL("lowercase", readFile(sides.share / "KITS/k.xml").c_str());
	CHECK_FALSE(fs::exists(sides.share / "SAMPLES/DRUMS/NEW.WAV"));
}

TEST(ShareSync, AClientReplacementAtTheExportRenameIsNotLost) {
	Sides sides;
	char const* const path = "SONGS/A.XML";
	fs::path const shared = sides.share / path;
	engineWrites(path, "base");
	sides.sync();
	engineWrites(path, "a longer save");
	clientFile = sides.dir / "client";
	writeFile(clientFile, "late");
	fs::last_write_time(clientFile, fs::last_write_time(shared));
	clientRenamed = false;
	replaceAtRename = shared;
	Sync exported(sides.options(), {path});
	exported.run();
	replaceAtRename.clear();
	CHECK(clientRenamed);
	CHECK_EQUAL(1, exported.result().copied);
	CHECK_EQUAL(1, exported.result().baks);
	STRCMP_EQUAL("a longer save", readFile(shared).c_str());
	STRCMP_EQUAL("late", readFile(sides.share / "SONGS/A.XML.bak").c_str());
	CHECK((std::set<std::string>{"A.XML", "A.XML.bak"}) == namesIn(sides.share / "SONGS"));

	// A client that takes a name listed as missing stays at that name, without the export replacing it.
	engineWrites("SONGS/NEW.XML", "new save");
	writeFile(clientFile, "first here");
	clientRenamed = false;
	replaceAtRename = sides.share / "SONGS/NEW.XML";
	Sync newFile(sides.options(), {"SONGS/NEW.XML"});
	newFile.run();
	replaceAtRename.clear();
	CHECK(clientRenamed);
	CHECK_EQUAL(0, newFile.result().copied);
	CHECK_EQUAL(1, newFile.result().skippedChanged);
	STRCMP_EQUAL("first here", readFile(sides.share / "SONGS/NEW.XML").c_str());
}

// A share file dated in the future (a clock wrong at boot) is not "still being copied in" for ever (S11).
TEST(ShareSync, AFileDatedInTheFutureIsCopied) {
	Sides sides;
	writeFile(sides.share / "SONGS/F.XML", "future", -3600);
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.copied);
	STRCMP_EQUAL("future", sides.card("SONGS/F.XML").c_str());
}

// A computer still writing a file over the network can stop for longer than the 5 s, and its date can be in the future: the
// piece there isn't taken while the computer has it open to write. It went over the card's, the last whole one.
TEST(ShareSync, AFileStillOpenForWritingIsLeftHoweverLongTheWriterPauses) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "the whole old song");
	sides.sync();
	for (int64_t const ageSeconds : {60, -3600}) {
		std::ofstream writer(shared, std::ios::binary | std::ios::trunc);
		writer << "half a" << std::flush;
		fs::last_write_time(shared, fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds));
		auto const r = sides.sync();
		STRCMP_EQUAL("the whole old song", sides.card("SONGS/A.XML").c_str());
		CHECK_EQUAL(1, r.skippedBusy);
		CHECK_EQUAL(0, r.copied);
	}
	writeFile(shared, "the whole new song");
	CHECK_EQUAL(1, sides.sync().copied);
	STRCMP_EQUAL("the whole new song", sides.card("SONGS/A.XML").c_str());
}

// A copy that broke off, as the computer went away in the middle of it: nobody has the file open any more, and its time is
// long past. It went over the card's good one, and no copy of that was kept.
TEST(ShareSync, ACopyThatBrokeOffNeverReplacesTheCardsGoodOne) {
	Sides sides;
	for (auto const& [path, element] : {std::pair<char const*, char const*>{"SONGS/A.XML", "song"},
	                                    {"KITS/A.XML", "kit"}, {"SYNTHS/A.XML", "sound"}}) {
		std::string const name = element;
		std::string const good = "<?xml version=\"1.0\"?>\n<" + name + "\n\ta=\"1\">\n\t<b />\n</" + name + ">\n";
		std::string const newer = "<?xml version=\"1.0\"?>\n<" + name + "\n\ta=\"2\">\n\t<b />\n\t<c />\n</" + name + ">\n";
		fs::path const shared = sides.share / path;
		writeFile(shared, good, 120);
		sides.sync();
		STRCMP_EQUAL(good.c_str(), sides.card(path).c_str());

		std::string const half = newer.substr(0, newer.size() / 2);
		writeFile(shared, half);
		auto const r = sides.sync();
		STRCMP_EQUAL(good.c_str(), sides.card(path).c_str());
		STRCMP_EQUAL(half.c_str(), readFile(shared).c_str()); // left as it is
		CHECK_EQUAL(0, r.copied);
		CHECK_EQUAL(1, r.skippedCutOff);
		CHECK_EQUAL(1, r.skipped());
		CHECK(r.log.back().find(std::string("skipped ") + path + ": cut off") != std::string::npos);
		CHECK_EQUAL(1, sides.sync().skippedCutOff); // and so at the next, until it is copied again

		writeFile(shared, newer, 30);
		CHECK_EQUAL(1, sides.sync().copied);
		STRCMP_EQUAL(newer.c_str(), sides.card(path).c_str());
	}
}

// One the card doesn't have isn't put there either: the start would load it, or the next song.
TEST(ShareSync, ACopyThatBrokeOffDoesntComeOntoTheCard) {
	Sides sides;
	writeFile(sides.share / "SONGS/NEW.XML", "<song\n\ta=\"1\">\n\t<b");
	CHECK_EQUAL(1, sides.sync().skippedCutOff);
	CHECK(sides.cardDir("SONGS").find("NEW.XML") == std::string::npos);
}

// The same of a sample: the lengths in its header say how long the whole file is.
TEST(ShareSync, ASampleWhoseCopyBrokeOffStaysInTheShare) {
	using namespace sample_files;
	Sides sides;
	for (std::string const path : {"SAMPLES/A.WAV", "SAMPLES/B.AIF", "SAMPLES/C.AIFF", "SONGS/D.wav"}) {
		auto const sample = [&path](char const* sound, size_t size) {
			std::string const body(size, sound[0]);
			return path.find(".AIF") == std::string::npos
			           ? wav(kFormat + chunk("data", body))
			           : aiff(kCommon + aiffChunk("SSND", std::string(8, '\0') + body));
		};
		std::string const good = sample("good", 40000);
		std::string const newer = sample("newer", 50000);
		fs::path const shared = sides.share / path;
		writeFile(shared, newer.substr(0, 30000), 120);
		auto r = sides.sync();
		CHECK_EQUAL(1, r.skippedCutOff);
		CHECK_EQUAL(0, r.copied);
		CHECK(r.log.back().find("skipped " + path + ": cut off") != std::string::npos);
		CHECK(sides.card(path).empty()); // not put on the card,

		writeFile(shared, good, 90);
		CHECK_EQUAL(1, sides.sync().copied);
		CHECK(sides.card(path) == good);

		writeFile(shared, newer.substr(0, 30000));
		r = sides.sync();
		CHECK_EQUAL(1, r.skippedCutOff);
		CHECK_EQUAL(1, r.skipped());
		CHECK_EQUAL(0, r.copied);
		CHECK(sides.card(path) == good); // nor over the one that is there
		CHECK(readFile(shared) == newer.substr(0, 30000));

		writeFile(shared, newer, 30);
		CHECK_EQUAL(1, sides.sync().copied);
		CHECK(sides.card(path) == newer);
	}
}

// A copy that broke off before its first byte leaves an empty file.
TEST(ShareSync, AnEmptySampleNeverReplacesTheCards) {
	using namespace sample_files;
	Sides sides;
	std::string const good = wav(kFormat + chunk("data", std::string(4000, 's')));
	writeFile(sides.share / "SAMPLES/A.WAV", good, 120);
	sides.sync();
	writeFile(sides.share / "SAMPLES/A.WAV", "");
	CHECK_EQUAL(1, sides.sync().skippedCutOff);
	CHECK(sides.card("SAMPLES/A.WAV") == good);
}

// Odd as its lengths are, a whole sample goes onto the card.
TEST(ShareSync, SamplesWithOddHeadersAreCopied) {
	using namespace sample_files;
	Sides sides;
	std::string const sound(30001, 's');
	std::string never = wav(kFormat + chunk("data", sound));
	never.replace(4, 4, le32(0)).replace(never.find("data") + 4, 4, le32(0));
	std::string streamed = never;
	streamed.replace(4, 4, le32(0xFFFFFFFF)).replace(streamed.find("data") + 4, 4, le32(0xFFFFFFFF));
	std::string const whole = wav(kFormat + chunk("data", sound));
	writeFile(sides.share / "SAMPLES/NEVER.WAV", never);
	writeFile(sides.share / "SAMPLES/STREAMED.WAV", streamed);
	writeFile(sides.share / "SAMPLES/BARE.WAV", whole.substr(0, whole.size() - 1));
	writeFile(sides.share / "SAMPLES/TAGGED.WAV", wav(kFormat + chunk("data", sound) + chunk("LIST", "INFOISFT")));
	auto const r = sides.sync();
	CHECK_EQUAL(0, r.skipped());
	CHECK_EQUAL(4, r.copied);
	CHECK(sides.card("SAMPLES/NEVER.WAV") == never);
}

// Note patterns, MIDI track presets, MIDI device definitions and DX7 banks (zrpaae49) go both ways as songs do, whatever
// is in them: a DX7 bank is a binary file, with zeros, line ends and bytes over 127 in it.
TEST(ShareSync, PatternsMidiPresetsDeviceDefinitionsAndDx7BanksGoBothWays) {
	Sides sides;
	std::string bank("\xF0\x43\x00\x09\x20\x00", 6);
	for (int i = 0; i < 4096; i++) {
		bank += char(i * 7);
	}
	bank += "\r\n\x1A\xF7";
	std::string const paths[] = {"PATTERNS/MELODIC/RIFF.XML", "PATTERNS/RHYTHMIC/KIT/BEAT.XML", "MIDI/STRINGS.XML",
	                             "MIDI_DEVICES/DEFINITION/JX8P.XML", "DX7/ROM1A.SYX", "DX7/JX-8P/bank 1.syx"};
	unsigned files = 0;
	for (auto const& path : paths) {
		writeFile(sides.share / path, bank);
		std::string folder;
		for (size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1)) {
			folder = path.substr(0, slash);
			f_mkdir(folder.c_str());
		}
		sides.onCard("\"" + folder + "/FROMCARD.SYX\"", bank);
		files += 2;
	}
	auto const r = sides.sync();
	CHECK_FALSE(r.failed);
	CHECK_EQUAL(files, r.copied);
	for (auto const& path : paths) {
		CHECK_TEXT(sides.card("\"" + path + "\"") == bank, path.c_str());
		CHECK_TEXT(readFile((sides.share / path).parent_path() / "FROMCARD.SYX") == bank, path.c_str());
	}
}

// The same rules as a song's: both changed, the newer wins and the other stays in the share as .bak.
TEST(ShareSync, ADx7BankChangedOnBothSidesKeepsTheOldOneAsBak) {
	Sides sides;
	writeFile(sides.share / "DX7/MINE.SYX", "base");
	sides.sync();
	writeFile(sides.share / "DX7/MINE.SYX", "share edit", 600);
	sides.onCard("DX7/MINE.SYX", "card edit, newer");
	auto const r = sides.sync();
	CHECK_EQUAL(1, r.baks);
	STRCMP_EQUAL("card edit, newer", readFile(sides.share / "DX7/MINE.SYX").c_str());
	STRCMP_EQUAL("share edit", readFile(sides.share / "DX7/MINE.SYX.bak").c_str());
}

// The share shows a folder for each kind of file it takes, so there is somewhere to drop the first DX7 bank. An export
// makes none.
TEST(ShareSync, AWholeSyncMakesTheSharesMissingFolders) {
	Sides sides;
	engineWrites("SONGS/S.XML", "s");
	Sync(sides.options(), {"SONGS/S.XML"}).run();
	CHECK_FALSE(fs::exists(sides.share / "DX7"));
	fs::create_directories(sides.share / "Patterns");
	auto const r = sides.sync();
	CHECK_FALSE(r.failed);
	for (char const* folder : {"SONGS", "SAMPLES", "KITS", "SYNTHS", "MIDI", "MIDI_DEVICES", "DX7"}) {
		CHECK_TEXT(fs::is_directory(sides.share / folder), folder);
	}
	CHECK_FALSE(fs::exists(sides.share / "PATTERNS")); // there already, as Patterns
}

// The share's folders named in any case (Windows makes "Songs"): the card's files go into them, no second folder.
TEST(ShareSync, TheSharesFoldersInAnyCase) {
	Sides sides;
	writeFile(sides.share / "Songs/X.XML", "x");
	fs::create_directories(sides.share / "kits");
	sides.onCard("KITS/K.XML", "k");
	auto const r = sides.sync();
	CHECK_EQUAL(2, r.copied);
	STRCMP_EQUAL("x", sides.card("SONGS/X.XML").c_str());
	STRCMP_EQUAL("k", readFile(sides.share / "kits/K.XML").c_str());
	CHECK_FALSE(fs::exists(sides.share / "KITS"));
}

namespace {
/// A whole sync with a big library on both sides, on a card and a share made for it: its longest pieces. 3000 files in
/// folders of 300 (a lookup in a FAT folder reads it from the start: a piece does a few).
Pieces bigLibrarySync() {
	Sides sides(64 * 1024);
	fs::path const lib = sides.dir / "lib";
	for (int f = 0; f < 10; f++) {
		std::string const folder = "LIB" + std::to_string(f);
		fs::create_directories(lib / folder);
		for (int i = 0; i < 150; i++) {
			std::ofstream(lib / folder / ("C" + std::to_string(i) + ".WAV")) << "card " << i;
			writeFile(sides.share / "SAMPLES" / folder / ("S" + std::to_string(i) + ".WAV"), "share " + std::to_string(i));
		}
	}
	test_card::unmount();
	::run("mcopy -s -i " + sides.image + " " + lib.string() + "/* ::SAMPLES/");
	CHECK(test_card::mount(sides.image));
	Sync s(sides.options());
	Pieces const worst = measure(s);
	CHECK_EQUAL(3000, s.result().copied);
	CHECK_FALSE(s.result().failed);
	return worst;
}
} // namespace

// Every piece of a whole sync is short, as the sync after the load runs it while the song plays (S3). A piece's time is
// the best of up to five such syncs: a busy machine slows a piece now and then, even in the thread's own time (a CPU
// shared with other work does less in it), but a piece that is long by its work is long in every one.
TEST(ShareSync, AWholeSyncIsShortPiecesWithABigLibrary) {
	Pieces best = bigLibrarySync();
	// A few lookups in a folder of 300, or a chunk: 131 sectors at most, as measured. A copy that seeks from the file's
	// start each chunk, or a card listed whole, reads thousands. The same on any machine: the first sync's.
	CHECK_TEXT(best.sectors <= 150, ("worst piece " + std::to_string(best.sectors) + " sectors").c_str());
	for (int more = 0; more < 4 && !shortEnough(best); more++) {
		best.seconds = std::min(best.seconds, bigLibrarySync().seconds);
	}
	CHECK_TEXT(shortEnough(best), ("worst piece " + std::to_string(best.seconds * 1e3) + " ms").c_str());
}

// ---- What the player made is never lost by a sync (Dex m753jqrj).

namespace {
/// The start-up's two halves, as the engine runs them (share_sync_engine.cpp), one after the other.
struct Start {
	share_sync::Result card, share;
};
Start startUp(share_sync::Options o) {
	o.writeShare = false;
	Sync card(o);
	card.run();
	o.writeShare = true;
	o.writeCard = false;
	Sync shared(o);
	shared.run();
	return {card.result(), shared.result()};
}
/// Options with which no manifest reaches the share's disk, as when that is full.
share_sync::Options noManifest(Sides const& sides) {
	auto o = sides.options();
	o.flushCardHere = [] { return false; };
	return o;
}
std::string songOf(std::string const& inside) {
	return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n\tfirmwareVersion=\"1.3.0\">\n" + inside + "</song>\n";
}
std::string const kNote = "\t<note\n\t\tname=\"KICK\" />\n";
} // namespace

// The start-up of a new card couldn't write its manifest, so the manifest still names the old card at the next start. What
// was saved in between is no file of the deploy's.
TEST(ShareSync, ASaveOnANewCardWhoseManifestWasNeverWrittenIsKept) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "mine");
	sides.sync();
	sides.newCard();
	sides.onCard("SONGS/A.XML", "the repo's");
	Start const first = startUp(noManifest(sides));
	CHECK(first.card.failed);
	CHECK(first.share.failed);
	STRCMP_EQUAL("mine", sides.card("SONGS/A.XML").c_str());
	engineWrites("SONGS/A.XML", "box save"); // and the power goes before its export
	startUp(sides.options());
	STRCMP_EQUAL("box save", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("box save", readFile(shared).c_str());
	STRCMP_EQUAL("mine", readFile(sides.share / "SONGS/A.XML.bak").c_str());
	CHECK_EQUAL(0, sides.sync().copied);
}

// The same with the board's clock behind, so that the save looks older than the start: it isn't lost either.
TEST(ShareSync, ASaveDatedBeforeTheNewCardsFirstStartIsKeptAsBak) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "mine");
	sides.sync();
	sides.newCard();
	startUp(noManifest(sides));
	test_card::holdTime(time(nullptr) - 86400);
	engineWrites("SONGS/A.XML", "box save");
	startUp(sides.options());
	STRCMP_EQUAL("mine", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("box save", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// Nor is it if that start has to leave the file, as a song that is open: both are still there after the next one.
TEST(ShareSync, ASaveLeftByTheStartAfterAMissingManifestIsKept) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "mine");
	sides.sync();
	sides.newCard();
	startUp(noManifest(sides));
	test_card::holdTime(time(nullptr) - 86400);
	engineWrites("SONGS/A.XML", "box save");
	auto o = sides.options();
	o.inUse = [] { return std::set<std::string>{"SONGS/A.XML"}; };
	CHECK_EQUAL(1, startUp(o).card.skippedInUse);
	sides.sync();
	STRCMP_EQUAL("mine", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("box save", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// The first start of a new card found no share folder at all (a disk that wasn't there yet, say).
TEST(ShareSync, ASaveOnANewCardFirstStartedWithoutTheShareIsKept) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "mine");
	sides.sync();
	sides.newCard();
	fs::rename(sides.share, sides.dir / "away");
	CHECK(startUp(sides.options()).card.noShare);
	fs::rename(sides.dir / "away", sides.share);
	engineWrites("SONGS/A.XML", "box save");
	startUp(sides.options());
	STRCMP_EQUAL("box save", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("mine", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// With the old card's manifest, an export can't tell that the share's file was never on this card.
TEST(ShareSync, AnExportWithAnotherCardsManifestKeepsTheSharesFile) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "mine");
	sides.sync();
	sides.newCard();
	test_card::holdTime(time(nullptr) - 600); // the deploy, before the board started
	engineWrites("SONGS/A.XML", "the repo's");
	test_card::holdTime(0);
	auto o = noManifest(sides);
	o.inUse = [] { return std::set<std::string>{"SONGS/A.XML"}; }; // left at the start
	startUp(o);
	engineWrites("SONGS/A.XML", "the repo's, saved again");
	Sync(sides.options(), {"SONGS/A.XML"}).run();
	STRCMP_EQUAL("the repo's, saved again", readFile(shared).c_str());
	STRCMP_EQUAL("mine", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// A copy into the folder that broke off before its first byte, or before anything that tells what it is.
TEST(ShareSync, AnEmptySongNeverReplacesTheCards) {
	Sides sides;
	std::string const good = songOf(kNote);
	for (std::string const path : {"SONGS/A.XML", "KITS/A.XML", "SYNTHS/A.JSON", "MIDI/A.XML"}) {
		f_mkdir("MIDI");
		for (std::string const& broken : {std::string(), std::string("\r\n"), good.substr(0, 20), good.substr(0, 39)}) {
			writeFile(sides.share / path, good, 120);
			sides.sync();
			writeFile(sides.share / path, broken);
			auto const r = sides.sync();
			CHECK(sides.card(path) == good);
			CHECK_EQUAL(1, r.skippedCutOff);
			CHECK_EQUAL(0, r.copied);
			CHECK(readFile(sides.share / path) == broken);
		}
		fs::remove(sides.share / path);
	}
}

// Zeros where text was: damaged for certain (damaged_text.h). It isn't put on the card, over a good one or as a new one.
TEST(ShareSync, ADamagedSongNeverReplacesTheCards) {
	Sides sides;
	std::string const good = songOf(kNote + kNote + kNote);
	std::string holed = good;
	holed.replace(90, 20, 20, '\0');
	for (std::string const& broken : {holed, std::string(5000, '\0')}) {
		writeFile(sides.share / "SONGS/A.XML", good, 120);
		sides.sync();
		writeFile(sides.share / "SONGS/A.XML", broken);
		auto const r = sides.sync();
		CHECK(sides.card("SONGS/A.XML") == good);
		CHECK_EQUAL(0, r.copied);
		CHECK_EQUAL(1, r.skippedDamaged);
		CHECK_EQUAL(1, r.skipped());
		CHECK(r.log.back().find("skipped SONGS/A.XML: damaged") != std::string::npos);
		CHECK(sides.cardDir("SONGS").find(".deluq-sync.tmp") == std::string::npos);
	}
	writeFile(sides.share / "SONGS/NEW.XML", holed);
	CHECK_EQUAL(2, sides.sync().skippedDamaged);
	CHECK(sides.cardDir("SONGS").find("NEW.XML") == std::string::npos);
	writeFile(sides.share / "SONGS/A.XML", songOf(kNote), 30); // copied in again
	CHECK_EQUAL(1, sides.sync().copied);
	CHECK(sides.card("SONGS/A.XML") == songOf(kNote));
}

// What only looks wrong may be meant: it goes onto the card, and the good one it replaces is kept. One that looked no better
// isn't: a song with a quote in a name looks wrong each time it is saved.
TEST(ShareSync, AGoodSongReplacedByOneThatMayBeDamagedIsKeptAsBak) {
	Sides sides;
	std::string const good = songOf(kNote);
	std::string const doubtful = songOf("\t<note\n\t\tname=\"12\" TOM\" />\n");
	for (std::string const& broken : {doubtful, "q8#" + good, std::string(600, '\0') + good}) {
		writeFile(sides.share / "SONGS/A.XML", good, 120);
		sides.sync();
		fs::remove(sides.share / "SONGS/A.XML.bak");
		writeFile(sides.share / "SONGS/A.XML", broken);
		auto r = sides.sync();
		CHECK_EQUAL(1, r.copied);
		CHECK_EQUAL(1, r.baks);
		CHECK(sides.card("SONGS/A.XML") == broken);
		CHECK(readFile(sides.share / "SONGS/A.XML") == broken);
		CHECK(readFile(sides.share / "SONGS/A.XML.bak") == good);
		writeFile(sides.share / "SONGS/A.XML", doubtful + "\n", 30);
		r = sides.sync();
		CHECK_EQUAL(1, r.copied);
		CHECK_EQUAL(0, r.baks);
	}
	// The same way for a save, and only the first time.
	writeFile(sides.share / "SONGS/B.XML", good, 120);
	sides.sync();
	for (unsigned const baks : {1u, 0u, 0u}) {
		engineWrites("SONGS/B.XML", doubtful + std::string(baks, '\n'));
		Sync saved(sides.options(), {"SONGS/B.XML"});
		saved.run();
		CHECK_EQUAL(baks, saved.result().baks);
	}
	CHECK(readFile(sides.share / "SONGS/B.XML") == doubtful);
	CHECK(readFile(sides.share / "SONGS/B.XML.bak") == good);
}

// The other way: a file damaged on the card doesn't go over the folder's good one. It is kept beside it, as there may be a
// newer song in it, and the folder's goes onto the card at the next sync.
TEST(ShareSync, AFileDamagedOnTheCardNeverReplacesTheSharesGoodOne) {
	Sides sides;
	std::string const good = songOf(kNote + kNote + kNote);
	std::string holed = good;
	holed.replace(90, 20, 20, '\0');
	fs::path const shared = sides.share / "SONGS/A.XML";
	for (std::string const& broken : {holed, good.substr(0, 90)}) {
		fs::remove(sides.share / "SONGS/A.XML.bak");
		writeFile(shared, good, 120);
		sides.sync();
		engineWrites("SONGS/A.XML", broken);
		Start const r = startUp(sides.options());
		CHECK_EQUAL(0, r.share.copied);
		CHECK_EQUAL(1, r.share.skippedDamaged);
		CHECK(readFile(shared) == good);
		CHECK(readFile(sides.share / "SONGS/A.XML.bak") == broken);
		CHECK_EQUAL(1, startUp(sides.options()).card.copied);
		CHECK(sides.card("SONGS/A.XML") == good);
		CHECK_EQUAL(0, sides.sync().copied);
	}
	// With none in the folder, a damaged one is better than nothing.
	engineWrites("SONGS/ONLY.XML", holed);
	CHECK_EQUAL(1, sides.sync().copied);
	CHECK(readFile(sides.share / "SONGS/ONLY.XML") == holed);
}

// The power goes between an export's exchange of the two files and the old one's getting its .bak name.
TEST(ShareSync, AnExchangeCutShortBringsTheSharesFileBackAsBak) {
	Sides sides;
	std::string const longName(240, 'L');
	for (std::string const& name : {std::string("A.XML"), longName}) {
		fs::path const shared = sides.share / "SONGS" / name;
		std::string const path = "SONGS/" + name;
		writeFile(shared, "base");
		sides.sync();
		writeFile(shared, "the share's edit", 600);
		engineWrites(path, "the card's edit");
		{
			Sync cut(sides.options(), {path});
			EndsInTime const inTime;
			while (readFile(shared) != "the card's edit") {
				CHECK_FALSE(cut.step([] { return true; }));
				inTime.check();
			}
			CHECK_FALSE(fs::exists(shared.string() + ".bak"));
		}
		CHECK_EQUAL(1, sides.sync().baks);
		STRCMP_EQUAL("the card's edit", readFile(shared).c_str());
		fs::path const kept = name == longName ? sides.share / "SONGS/RECOVERED.bak" : fs::path(shared.string() + ".bak");
		STRCMP_EQUAL("the share's edit", readFile(kept).c_str());
		CHECK_EQUAL(0, sides.sync().baks);
	}
	for (auto const& name : namesIn(sides.share / "SONGS")) {
		CHECK_FALSE(name.starts_with(".deluq"));
	}
}

// What an earlier version left the same way, under a name that doesn't say what it was: nobody knows what is in it. A copy of
// a card's file that was cut short is of no use.
TEST(ShareSync, AnUnknownTemporaryFileIsBroughtBackAndACopyCutShortRemoved) {
	Sides sides;
	fs::path const songs = sides.share / "SONGS";
	writeFile(songs / ".deluq-sync.tmp", "someone's edit");
	writeFile(songs / ".deluq-sync.tmp.123.4", "another");
	writeFile(songs / ".deluq-sync.new", "half of a card's fi");
	writeFile(songs / "RECOVERED.bak", "an older one");
	auto const r = sides.sync();
	CHECK_EQUAL(2, r.baks);
	CHECK((std::set<std::string>{"RECOVERED.bak", "RECOVERED.1.bak", "RECOVERED.2.bak"}) == namesIn(songs));
	STRCMP_EQUAL("an older one", readFile(songs / "RECOVERED.bak").c_str());
	std::set<std::string> const back{readFile(songs / "RECOVERED.1.bak"), readFile(songs / "RECOVERED.2.bak")};
	CHECK((std::set<std::string>{"someone's edit", "another"}) == back);
	CHECK(logOf(r).find("RECOVERED.1.bak") != std::string::npos);
}

// A computer has the folder's file open to write as the instrument saves the same song. What it writes later through that
// handle went into a file with no name.
TEST(ShareSync, AnExportLeavesAFileThatAComputerHasOpenForWriting) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "base");
	sides.sync();
	int const writer = open(shared.c_str(), O_WRONLY | O_CLOEXEC);
	engineWrites("SONGS/A.XML", "box save");
	Sync exported(sides.options(), {"SONGS/A.XML"});
	exported.run();
	CHECK_EQUAL(1, exported.result().skippedBusy);
	CHECK_EQUAL(0, exported.result().copied);
	CHECK(logOf(exported.result()).find("open for writing") != std::string::npos);
	std::string const edit = "the computer's edit";
	CHECK_EQUAL(ssize_t(edit.size()), write(writer, edit.data(), edit.size()));
	close(writer);
	fs::last_write_time(shared, fs::file_time_type::clock::now() - std::chrono::seconds(600));
	CHECK_EQUAL(1, sides.sync().baks);
	STRCMP_EQUAL("box save", readFile(shared).c_str());
	STRCMP_EQUAL("the computer's edit", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// Opened at the last moment, as the two files change places: what is written goes into the .bak.
TEST(ShareSync, AFileOpenedForWritingAsTheExportReplacesItIsKeptAsBak) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "base");
	sides.sync();
	engineWrites("SONGS/A.XML", "box save");
	clientWriter = -1;
	openAtRename = shared;
	Sync exported(sides.options(), {"SONGS/A.XML"});
	exported.run();
	openAtRename.clear();
	CHECK(clientWriter >= 0);
	CHECK_EQUAL(4, write(clientWriter, "edit", 4));
	close(std::exchange(clientWriter, -1));
	STRCMP_EQUAL("box save", readFile(shared).c_str());
	STRCMP_EQUAL("edit", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// A card and a manifest as the versions before this one left them: the first start copies nothing, keeps nothing as .bak and
// reads no file's content.
TEST(ShareSync, AnEarlierVersionsManifestIsReadAsBefore) {
	Sides sides;
	constexpr unsigned kFiles = 20;
	constexpr unsigned long kFileSectors = 200;
	std::string manifest;
	char line[200];
	snprintf(line, sizeof(line), "deluq-sync 1 %08X\n", *share_sync::cardSerial());
	manifest = line;
	for (unsigned i = 0; i < kFiles; i++) {
		std::string const path = "SONGS/S" + std::to_string(i) + ".XML";
		std::string const text = songOf(std::string(kFileSectors * 512, '\n'));
		writeFile(sides.share / path, text);
		engineWrites(path, text);
		CHECK_EQUAL(FR_OK, f_chmod(path.c_str(), 0, AM_ARC));
		FILINFO info{};
		CHECK_EQUAL(FR_OK, f_stat(path.c_str(), &info));
		struct stat st{};
		CHECK_EQUAL(0, stat((sides.share / path).c_str(), &st));
		snprintf(line, sizeof(line), "%016llX\t%llu\t%lld\t%llu\t%04X%04X\t%s\n",
		         (unsigned long long)share_sync::hashMore(share_sync::kHashStart, text.data(), text.size()),
		         (unsigned long long)st.st_size, (long long)st.st_mtim.tv_sec * kSecond + st.st_mtim.tv_nsec,
		         (unsigned long long)info.fsize, unsigned(info.fdate), unsigned(info.ftime), path.c_str());
		manifest += line;
	}
	std::ofstream(sides.share / ".deluq-sync") << manifest;
	unsigned long const before = test_card::sectors();
	Start const r = startUp(sides.options());
	CHECK(test_card::sectors() - before < kFileSectors);
	for (auto const* half : {&r.card, &r.share}) {
		CHECK_EQUAL(0, half->copied);
		CHECK_EQUAL(0, half->toCopy);
		CHECK_EQUAL(0, half->baks);
		CHECK_EQUAL(0, half->skipped());
		CHECK_FALSE(half->failed);
	}
	CHECK_EQUAL(kFiles, namesIn(sides.share / "SONGS").size());
	STRCMP_EQUAL(manifest.c_str(), readFile(sides.share / ".deluq-sync").c_str());
}

// A copy that had its whole length before its bytes came, and broke off: the header, then zeros. And zeros in the middle of
// the texts whose element damaged_text.h doesn't know.
TEST(ShareSync, AFileWithZerosForItsTextNeverReplacesTheCards) {
	Sides sides;
	std::string const header = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
	std::string const zeros(4000, '\0');
	f_mkdir("PATTERNS");
	f_mkdir("MIDI_DEVICES");
	for (auto const& [path, root] : {std::pair<std::string, std::string>{"SONGS/A.XML", "song"},
	                                 {"PATTERNS/A.XML", "pattern"}, {"MIDI_DEVICES/A.XML", "midiDevice"}}) {
		auto const text = [&](std::string const& inside) {
			return header + "<" + root + ">\n" + kNote + inside + kNote + "</" + root + ">\n";
		};
		for (std::string const& broken : {header + zeros, text(zeros), header.substr(0, 38) + zeros + text("")}) {
			writeFile(sides.share / path, text(""), 120);
			sides.sync();
			writeFile(sides.share / path, broken);
			auto const r = sides.sync();
			CHECK_EQUAL(1, r.skippedCutOff + r.skippedDamaged);
			CHECK_EQUAL(0, r.copied);
			CHECK_TEXT(sides.card(path) == text(""), path.c_str());
		}
		// Meant, or harmless
		for (std::string const& good : {text("<!-- " + zeros + " -->"), text("") + zeros}) {
			writeFile(sides.share / path, good, 30);
			CHECK_EQUAL(1, sides.sync().copied);
			CHECK_TEXT(sides.card(path) == good, path.c_str());
		}
	}
}

// The musician goes back to the version that the old card's manifest knows, on the new card: it is a save all the same.
TEST(ShareSync, ASaveThatEqualsTheOldCardsVersionIsKept) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "version a");
	sides.sync();
	sides.newCard();
	writeFile(shared, "the computer's version b", 600);
	startUp(noManifest(sides));
	STRCMP_EQUAL("the computer's version b", sides.card("SONGS/A.XML").c_str());
	engineWrites("SONGS/A.XML", "version a");
	startUp(sides.options());
	STRCMP_EQUAL("version a", readFile(shared).c_str());
	STRCMP_EQUAL("version a", sides.card("SONGS/A.XML").c_str());
	STRCMP_EQUAL("the computer's version b", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// A card that can't take its mark (its root is full, say): the log says so.
TEST(ShareSync, ACardThatCantBeMarkedAsStartedOnIsLogged) {
	Sides sides;
	CHECK(logOf(sides.sync()).find("mark") == std::string::npos);
	CHECK_EQUAL(FR_OK, f_unlink(share_sync::kStartedName));
	sides.newCard(4096, "-F 16 -s 1 -r 16"); // 16 entries in its root: the label, four folders, and 11 more
	for (char const* name : {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K"}) {
		f_mkdir(name);
	}
	CHECK(logOf(sides.sync()).find("couldn't mark the card") != std::string::npos);
}

// A computer that writes its last and closes the file just as the export asks who has it open.
TEST(ShareSync, AWriterThatFinishesAsTheExportLooksIsNotLost) {
	Sides sides;
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "base");
	sides.sync();
	engineWrites("SONGS/A.XML", "box save");
	openAtRename = shared;
	lastWords = "the computer's last";
	Sync exported(sides.options(), {"SONGS/A.XML"});
	exported.run();
	openAtRename.clear();
	CHECK_EQUAL(-1, clientWriter);
	STRCMP_EQUAL("box save", readFile(shared).c_str());
	STRCMP_EQUAL("the computer's last", readFile(sides.share / "SONGS/A.XML.bak").c_str());
}

// A sample cut off on the card, as a song is. One with odd lengths in its header is whole, and copied.
TEST(ShareSync, ASampleCutOffOnTheCardNeverReplacesTheSharesGoodOne) {
	using namespace sample_files;
	Sides sides;
	std::string const good = wav(kFormat + chunk("data", std::string(40000, 's')));
	fs::path const shared = sides.share / "SAMPLES/A.WAV";
	for (std::string const& broken : {std::string(), good.substr(0, 20000)}) {
		fs::remove(sides.share / "SAMPLES/A.WAV.bak");
		writeFile(shared, good, 120);
		sides.sync();
		engineWrites("SAMPLES/A.WAV", broken);
		Start const r = startUp(sides.options());
		CHECK_EQUAL(0, r.share.copied);
		CHECK(readFile(shared) == good);
		CHECK(readFile(sides.share / "SAMPLES/A.WAV.bak") == broken);
		CHECK_EQUAL(1, startUp(sides.options()).card.copied);
		CHECK(sides.card("SAMPLES/A.WAV") == good);
	}
	std::string never = good;
	never.replace(4, 4, le32(0)).replace(never.find("data") + 4, 4, le32(0));
	std::string const bare = wav(kFormat + chunk("data", std::string(30001, 'b')));
	for (std::string const& odd : {never, bare.substr(0, bare.size() - 1)}) {
		engineWrites("SAMPLES/A.WAV", odd);
		CHECK_EQUAL(1, startUp(sides.options()).share.copied);
		CHECK(readFile(shared) == odd);
	}
}

// Work that follows a file's size, or how many .bak files there are, comes in pieces too: a handful of reads each.
TEST(ShareSync, NoPieceReadsManyTimesOrTriesManyNames) {
	Sides sides;
	std::string const padded = songOf(kNote) + std::string(1024 * 1024, '\0');
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, "base");
	sides.sync();
	constexpr int kBaks = 300;
	writeFile(shared.string() + ".bak", "older");
	for (int i = 1; i < kBaks; i++) {
		writeFile(shared.string() + "." + std::to_string(i) + ".bak", "older");
	}
	writeFile(sides.share / "SONGS/.deluq-sync.old.A.XML", "left over");
	engineWrites("SONGS/A.XML", padded);
	struct stat image{};
	CHECK_EQUAL(0, stat(sides.image.c_str(), &image));
	cardImage = image.st_ino;
	Sync s(sides.options(), {"SONGS/A.XML"});
	unsigned most = 0, mostNames = 0;
	EndsInTime const inTime;
	for (bool done = false; !done;) {
		reads = names = 0;
		done = s.step([] { return true; });
		most = std::max(most, reads);
		mostNames = std::max(mostNames, names);
		inTime.check();
	}
	CHECK_EQUAL(1, s.result().copied);
	STRCMP_EQUAL("left over", readFile(shared.string() + ".300.bak").c_str());
	CHECK_TEXT(most <= 3, ("reads in a piece: " + std::to_string(most)).c_str());
	CHECK_TEXT(mostNames <= 2, ("names tried in a piece: " + std::to_string(mostNames)).c_str());
}

// A text whose outermost element the loaders' looks don't know, cut off right behind something that closes: the outermost
// element's end tells. As the firmware writes note patterns, device definitions and MIDI presets.
TEST(ShareSync, APatternOrDefinitionThatBrokeOffNeverReplacesTheCards) {
	Sides sides;
	std::string const header = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
	std::string const rows = "\t<attributes\n\t\tpatternVersion=\"0.0.1\" />\n\t<noteRows>\n\t\t<noteRow\n\t\t\ty=\"1\" />\n"
	                         "\t\t<noteRow\n\t\t\ty=\"2\" />\n\t</noteRows>\n\t<name>A</name>\n";
	for (auto const& [path, root] : {std::pair<std::string, std::string>{"PATTERNS/A.XML", "pattern"},
	                                 {"MIDI_DEVICES/A.XML", "midiDevice"}, {"MIDI/A.XML", "midi"}, {"KITS/A.XML", "kit"}}) {
		f_mkdir(path.substr(0, path.find('/')).c_str());
		std::string const good = header + "<" + root + ">\n" + rows + "</" + root + ">\n";
		for (std::string const after : {"0.0.1\" />\n", "y=\"1\" />", "y=\"1", "y=\"2\" />\n", "</noteRows>", "</name>\n", "<name>A"}) {
			writeFile(sides.share / path, good, 120);
			sides.sync();
			writeFile(sides.share / path, good.substr(0, good.find(after) + after.size()));
			auto const r = sides.sync();
			std::string const what = path + " cut after " + after;
			CHECK_TEXT(sides.card(path) == good, what.c_str());
			CHECK_TEXT(r.skippedCutOff == 1 && r.copied == 0 && r.baks == 0, what.c_str());
		}
		// Whole ones, however their outermost element is closed
		for (std::string const& whole : {header + "<" + root + " name=\"A\" />\n", header + "<" + root + "/>", good + "<!-- by hand -->"}) {
			writeFile(sides.share / path, good, 120);
			sides.sync();
			writeFile(sides.share / path, whole);
			auto const r = sides.sync();
			CHECK_TEXT(sides.card(path) == whole, whole.c_str());
			CHECK_EQUAL(0, r.baks);
		}
	}
}

// The computer puts another version there while the card's is being backed up: the one copied before that isn't put in place.
TEST(ShareSync, AShareFileChangedWhileTheCardsIsBackedUpIsLeftForTheNextSync) {
	for (bool const stillWriting : {false, true}) {
		Sides sides;
		fs::path const shared = sides.share / "SAMPLES/A.WAV";
		std::string const saved(300000, 's');
		writeFile(shared, "base");
		sides.sync();
		engineWrites("SAMPLES/A.WAV", saved);
		writeFile(shared, std::string(300000, 'e'), -60);
		std::string const corrected(200000, 'c');
		std::ofstream computer;
		auto o = sides.options();
		o.chunkBytes = 4096;
		Sync s(o);
		fs::path const stage = sides.share / "SAMPLES" / share_sync::kStageName;
		auto const r = stepWith(s, [&] { return fs::exists(stage) && fs::file_size(stage) > 0; },
		                        [&] {
			                        if (stillWriting) { // opened, and nothing written yet
				                        computer.open(shared, std::ios::binary | std::ios::app);
			                        }
			                        else {
				                        writeFile(shared, corrected, -90);
			                        }
		                        });
		CHECK_EQUAL(0, r.copied);
		CHECK_EQUAL(1, r.skippedChanged + r.skippedBusy);
		CHECK(sides.card("SAMPLES/A.WAV") == saved);
		if (stillWriting) {
			computer.close();
			writeFile(shared, corrected, -90);
		}
		CHECK_EQUAL(1, sides.sync().copied);
		CHECK(sides.card("SAMPLES/A.WAV") == corrected);
		CHECK((std::set<std::string>{"A.WAV", "A.WAV.bak"}) == namesIn(sides.share / "SAMPLES"));
		CHECK(readFile(sides.share / "SAMPLES/A.WAV.bak") == saved);
	}
}

// The card before the last deploy put in place again (hdmi-kiosk.sh back), and then today's once more: each comes with its
// own start song. The share's is kept.
TEST(ShareSync, ACardPutBackStartsWithItsOwnStartSong) {
	for (bool const left : {false, true}) { // whether the first start has to leave it, as a computer writes it
		Sides sides;
		char const* const path = "SONGS/HEADLESS.XML";
		fs::path const shared = sides.share / path;
		std::string const before = (sides.dir / "before.img").string();
		std::string const after = (sides.dir / "after.img").string();
		auto const swap = [&](std::string const& away, std::string const& in) {
			test_card::unmount();
			fs::rename(sides.image, away);
			if (!in.empty()) {
				fs::rename(in, sides.image);
				CHECK(test_card::mount(sides.image));
			}
		};
		sides.onCard(path, "the first deploy's");
		startUp(sides.options());
		engineWrites(path, "saved on the first card");
		Sync(sides.options(), {path}).run();
		swap(before, "");
		sides.newCard();
		test_card::holdTime(time(nullptr) + 600);
		engineWrites(path, "the second deploy's");
		startUp(sides.options());
		STRCMP_EQUAL("the second deploy's", readFile(shared).c_str());
		swap(after, before);
		auto later = sides.options(); // the share's isn't one that a computer has just written
		later.nowNs = [] { return realNow() + 3600 * kSecond; };
		if (left) {
			std::ofstream const computer(shared, std::ios::binary | std::ios::app);
			CHECK(startUp(later).card.skippedBusy > 0);
			STRCMP_EQUAL("saved on the first card", sides.card(path).c_str());
		}
		startUp(later);
		STRCMP_EQUAL("saved on the first card", sides.card(path).c_str());
		STRCMP_EQUAL("saved on the first card", readFile(shared).c_str());
		bool kept = false;
		for (auto const& name : namesIn(sides.share / "SONGS")) {
			kept = kept || (name != "HEADLESS.XML" && readFile(sides.share / "SONGS" / name) == "the second deploy's");
		}
		CHECK(kept);
		swap(before, after);
		startUp(later);
		STRCMP_EQUAL("the second deploy's", sides.card(path).c_str());
		STRCMP_EQUAL("the second deploy's", readFile(shared).c_str());
		CHECK_EQUAL(0, sides.sync().copied);
	}
}

// A conflict whose newer side is damaged stays one until it is copied in again. It costs no .bak a start, however big.
TEST(ShareSync, ADamagedSongInAConflictMakesNoBakAtEachStart) {
	Sides sides;
	std::string const base = songOf(std::string(400 * 1024, ' '));
	std::string holed = songOf(kNote + std::string(400 * 1024, ' '));
	holed.replace(200000, 700, 700, '\0');
	std::string const save = songOf(kNote + kNote + std::string(400 * 1024, ' '));
	fs::path const shared = sides.share / "SONGS/A.XML";
	writeFile(shared, base);
	sides.sync();
	engineWrites("SONGS/A.XML", save);
	writeFile(shared, holed, -60); // the newer
	for (int start = 0; start < 3; start++) {
		CHECK_EQUAL(1, startUp(sides.options()).card.skippedDamaged);
		CHECK((std::set<std::string>{"A.XML"}) == namesIn(sides.share / "SONGS"));
		CHECK(sides.card("SONGS/A.XML") == save);
	}
}

namespace {
/// One file that both sides know, then changed on either or both, for a sync to be stopped at.
struct Cut {
	char const* what;
	std::string share, card;       ///< The versions there are (as "base" was synced)
	int shareAge;                  ///< Seconds
	std::vector<std::string> keep; ///< What the musician made: never lost
	bool exported;                 ///< The sync is a save's export; else the start-up's
};

std::string bigSong(std::string const& name) {
	return songOf("\t<sound name=\"" + name + "\" />\n" + std::string(9000, ' '));
}

/// Does work in a process of its own, which then ends at once, as when the power goes: nothing is tidied up.
void inAProcess(std::string const& image, std::function<void()> const& work) {
	test_card::unmount();
	pid_t const child = fork();
	if (child == 0) {
		if (test_card::mount(image)) {
			work();
		}
		_exit(0);
	}
	int status = 0;
	CHECK_EQUAL(child, waitpid(child, &status, 0));
	CHECK_EQUAL(0, status);
	CHECK(test_card::mount(image));
}
} // namespace

// A sync stopped after each of its steps in turn, by the power or by the engine's end, and the next two starts: what the
// musician made is still there, no .bak repeats the file beside it, and the third sync has nothing to do.
static void stoppedAtAnyStep(bool stopOwnThread) {
	std::string const base = bigSong("base");
	std::string const mine = bigSong("the computer's");
	std::string const saved = bigSong("the instrument's");
	std::string const doubtful = songOf("\t<sound name=\"12\" TOM\" />\n" + std::string(9000, ' '));
	std::string holed = saved;
	holed.replace(5000, 600, 600, '\0');
	std::vector<Cut> const cuts = {
	    {"a save exported", base, saved, 600, {saved}, true},
	    {"a save exported over an edit", mine, saved, 600, {mine, saved}, true},
	    {"a doubtful save exported", base, doubtful, 600, {base, doubtful}, true},
	    {"a damaged file on the card", base, holed, 600, {base, holed}, true},
	    {"an edit brought in", mine, base, 60, {mine}, false},
	    {"an edit brought in over a save", mine, saved, -60, {mine, saved}, false},
	    {"a doubtful edit brought in", doubtful, base, 60, {base, doubtful}, false},
	    {"a save copied by the start-up", mine, saved, 600, {mine, saved}, false},
	};
	for (Cut const& cut : cuts) {
		Sides sides;
		sides.newCard(4096, "-F 16 -s 1"); // small, to be copied often
		fs::path const shared = sides.share / "SONGS/A.XML";
		writeFile(shared, base, 900);
		sides.sync();
		if (cut.card != base) {
			engineWrites("SONGS/A.XML", cut.card);
		}
		if (cut.share != base) {
			writeFile(shared, cut.share, cut.shareAge);
		}
		test_card::unmount();
		std::string const at = sides.dir.string();
		::run("cp -a " + at + "/share " + at + "/share0 && cp -a " + sides.image + " " + at + "/card0");
		auto o = sides.options();
		o.chunkBytes = 4096;
		o.ownShareThread = stopOwnThread;
		auto const run1 = [&](unsigned steps, bool tidy) { // whether it was done by then
			auto stepped = [&](std::unique_ptr<Sync> s) {
				bool done = false;
				while (steps > 0 && !(done = s->step([] { return true; }))) {
					steps--;
					usleep(20); // the share's flushes, on their own thread
				}
				if (!tidy) {
					(void)s.release();
				}
				return done;
			};
			if (cut.exported) {
				return stepped(std::make_unique<Sync>(o, std::vector<std::string>{"SONGS/A.XML"}));
			}
			auto half = o;
			half.writeShare = false;
			if (!stepped(std::make_unique<Sync>(half))) {
				return false;
			}
			half.writeShare = true;
			half.writeCard = false;
			return stepped(std::make_unique<Sync>(half));
		};
		// Stopped by the power after a step, by the engine's end after a step, or by the power before a change of a name, of
		// which a step may make several.
		enum class Stop : uint8_t { cut, ended, inAStep };
		// Under qemu, where this took 5 minutes, one step in seven: the steps are the same ones.
#if defined(__i386__) || defined(__x86_64__)
		constexpr unsigned kEvery = 1;
#else
		constexpr unsigned kEvery = 7;
#endif
		for (Stop const stop : {Stop::cut, Stop::ended, Stop::inAStep}) {
			if (stopOwnThread && stop != Stop::inAStep) {
				continue; // its steps are as many as the wait for the thread takes
			}
			static char const* const kinds[] = {"cut after step ", "ended after step ", "cut before change "};
			bool ended = false;
			unsigned point = 1;
			for (; !ended; point += stop == Stop::inAStep ? 1 : kEvery) {
				CHECK(point < 2000);
				std::string const where = std::string(cut.what) + ", " + kinds[int(stop)] + std::to_string(point) + ": ";
				test_card::unmount();
				::run("rm -rf " + at + "/share && cp -a " + at + "/share0 " + at + "/share && cp -a " + at + "/card0 " + sides.image);
				fs::path const doneMark = sides.dir / "done";
				fs::remove(doneMark);
				inAProcess(sides.image, [&] {
					stopAtChange = stop == Stop::inAStep ? int(point) : 0;
					if (run1(stop == Stop::inAStep ? 100000 : point, stop == Stop::ended)) {
						std::ofstream(doneMark) << "done";
					}
				});
				ended = fs::exists(doneMark);
				auto later = sides.options();
				later.nowNs = [] { return realNow() + 3600 * kSecond; };
				for (int start = 0; start < 2; start++) {
					share_sync::removeCardLeftovers();
					Start const r = startUp(later);
					CHECK_TEXT(!r.card.failed && !r.share.failed, (where + logOf(r.card) + logOf(r.share)).c_str());
				}
				std::string const beside = readFile(shared);
				std::vector<std::string> there{beside, sides.card("SONGS/A.XML")};
				for (auto const& name : namesIn(sides.share / "SONGS")) {
					CHECK_TEXT(!name.starts_with("."), (where + "left " + name).c_str());
					there.push_back(readFile(sides.share / "SONGS" / name));
					CHECK_TEXT(name == "A.XML" || there.back() != beside, (where + name + " repeats A.XML").c_str());
				}
				for (auto const& version : cut.keep) {
					CHECK_TEXT(std::find(there.begin(), there.end(), version) != there.end(), (where + "a version is lost").c_str());
				}
				CHECK_TEXT(there[0] == there[1], (where + "the sides differ").c_str());
				CHECK_TEXT(there.size() <= 4, (where + "more than one .bak").c_str());
				CHECK_TEXT(sides.cardDir("SONGS").find(".deluq") == std::string::npos, (where + "left on the card").c_str());
				Start const third = startUp(later);
				for (auto const* half : {&third.card, &third.share}) {
					CHECK_TEXT(half->toCopy + half->baks + half->skipped() == 0, (where + logOf(*half)).c_str());
				}
			}
			printf("\n%s: %s1 to about %u", cut.what, kinds[int(stop)], point - 1);
		}
	}
	printf("\n");
}

TEST(ShareSync, StoppedAtAnyStepASyncLosesNothingAndTheNextTwoStartsPutItRight) {
	stoppedAtAnyStep(false);
}

TEST(ShareSync, StoppedAtAnyChangeOfItsOwnThreadASyncLosesNothing) {
	stoppedAtAnyStep(true);
}

namespace {
/// While one lives, each of the share's file calls takes this long.
struct SlowShare {
	SlowShare(Sides const& sides, unsigned callUs) {
		struct stat st{};
		CHECK_EQUAL(0, stat(sides.image.c_str(), &st));
		shareCallTakesUs = callUs;
		slowBut = st.st_ino;
		shareCalls = shareCallsHere = 0;
	}
	~SlowShare() {
		shareHangs = false;
		CHECK(Sync::waitForShare(std::chrono::seconds(60)));
		slowBut = 0;
		shareCallTakesUs = 0;
	}
};
/// Steps a sync to its end, as the engine does. The longest that one step held this thread up, in ms.
double stepped(Sync& sync) {
	double longest = 0;
	EndsInTime const ends;
	for (bool done = false; !done;) {
		auto const from = std::chrono::steady_clock::now();
		done = sync.step([from] { return std::chrono::steady_clock::now() - from >= std::chrono::milliseconds(1); });
		longest = std::max(longest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
		ends.check();
	}
	return longest;
}
/// Something of everything a sync does.
void makeWork(Sides& sides) {
	sides.newCard(4096, "-F 16 -s 1");
	for (char const* name : {"EDITED", "SAVED", "BOTH", "HOLED"}) {
		writeFile(sides.share / "SONGS" / (std::string(name) + ".XML"), bigSong("base"), 900);
	}
	sides.sync();
	engineWrites("SONGS/SAVED.XML", bigSong("saved"));
	engineWrites("SONGS/BOTH.XML", bigSong("the instrument's"));
	engineWrites("SONGS/NEW.XML", bigSong("new on the card"));
	std::string holed = bigSong("base");
	holed.replace(5000, 600, 600, '\0');
	writeFile(sides.share / "SONGS/HOLED.XML", holed);
	writeFile(sides.share / "SONGS/EDITED.XML", bigSong("edited"));
	writeFile(sides.share / "SONGS/BOTH.XML", bigSong("the computer's"), -60);
	writeFile(sides.share / "KITS/PACK/K.XML", songOf(kNote));
	writeFile(sides.share / "SONGS/.deluq-sync.old.GONE.XML", bigSong("hidden"));
	writeFile(sides.share / "SONGS/.deluq-sync.old.SAVED.XML", bigSong("saved")); // the card's has the same in it
}
void checkWork(Sides& sides) {
	for (char const* name : {"EDITED", "SAVED", "BOTH", "NEW"}) {
		std::string const file = std::string("SONGS/") + name + ".XML";
		CHECK_TEXT(sides.card(file) == readFile(sides.share / file), name);
	}
	CHECK(sides.card("SONGS/EDITED.XML") == bigSong("edited"));
	CHECK(sides.card("SONGS/SAVED.XML") == bigSong("saved"));
	CHECK(sides.card("SONGS/BOTH.XML") == bigSong("the computer's"));
	CHECK(sides.card("SONGS/HOLED.XML") == bigSong("base"));
	CHECK(sides.card("KITS/PACK/K.XML") == songOf(kNote));
	CHECK(readFile(sides.share / "SONGS/BOTH.XML.bak") == bigSong("the instrument's"));
	CHECK(readFile(sides.share / "SONGS/GONE.XML.bak") == bigSong("hidden"));
	CHECK(!fs::exists(sides.share / "SONGS/SAVED.XML.bak"));
	for (auto const& name : namesIn(sides.share / "SONGS")) {
		CHECK_TEXT(!name.starts_with("."), name.c_str());
	}
}
} // namespace

// Each of the share's file calls takes 3 ms, a slow card reader's or a network's. The thread that steps the sync, the
// firmware's, makes none of them. Measured the other way too: what a step held it up before.
TEST(ShareSync, ASlowShareDoesntHoldTheThreadUpThatStepsTheSync) {
	for (bool const own : {false, true}) {
		Sides sides;
		makeWork(sides);
		auto o = sides.options();
		o.chunkBytes = 4096;
		o.ownShareThread = own;
		double whole = 0;
		double exported = 0;
		unsigned here = 0;
		unsigned all = 0;
		{
			SlowShare const slow(sides, 3000);
			{
				Sync sync(o);
				whole = stepped(sync);
				CHECK_TEXT(!sync.result().failed, logOf(sync.result()).c_str());
			}
			engineWrites("SONGS/NEW.XML", bigSong("saved again"));
			Sync sync(o, {"SONGS/NEW.XML"});
			exported = stepped(sync);
			CHECK_EQUAL(1, sync.result().copied);
			here = shareCallsHere;
			all = shareCalls;
		}
		printf("\nshare calls of 3 ms, %s: %u of %u on the sync's thread, longest step %.1f ms, of an export %.1f ms\n",
		       own ? "a thread of their own" : "the sync's thread", here, all, whole, exported);
		checkWork(sides);
		CHECK(all > 50);
		if (own) {
			CHECK_EQUAL(0, here);
		}
	}
}

// A share that hangs at any call: the steps go on, the sync can be dropped, and the next one waits its turn. Nothing is lost.
TEST(ShareSync, AShareThatHangsHoldsNobodyUp) {
	for (unsigned after = 0; after < 400; after += 13) {
		Sides sides;
		makeWork(sides);
		auto o = sides.options();
		o.chunkBytes = 4096;
		o.ownShareThread = true;
		{
			SlowShare const slow(sides, 0);
			auto sync = std::make_unique<Sync>(o);
			bool done = false;
			while (!done && shareCalls < after) {
				done = sync->step([] { return true; });
			}
			shareHangs = true;
			for (int i = 0; i < 20; i++) {
				done = sync->step([] { return true; }) || done;
			}
			sync.reset();
			Sync next(o);
			for (int i = 0; i < 20; i++) {
				CHECK(!next.step([] { return true; }));
			}
			CHECK_EQUAL(0, shareCallsHere);
			shareHangs = false;
			stepped(next);
			CHECK_TEXT(!next.result().failed, logOf(next.result()).c_str());
		}
		sides.sync();
		checkWork(sides);
	}
}

// The engine's stop with a share that hangs for good: it gives the export up and goes on. The thread may outlive the wait.
TEST(ShareSync, AShareThatHangsForGoodIsGivenUp) {
	using namespace std::chrono_literals;
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "base");
	sides.sync();
	engineWrites("SONGS/A.XML", "box save");
	auto o = sides.options();
	o.ownShareThread = true;
	{
		SlowShare const slow(sides, 0);
		shareHangs = true;
		auto const from = std::chrono::steady_clock::now();
		auto exported = std::make_unique<Sync>(o, std::vector<std::string>{"SONGS/A.XML"});
		CHECK_FALSE(exported->run(100ms, 60s)); // one call too long
		CHECK_FALSE(exported->run(60s, 100ms)); // all of it too long
		exported.reset();
		CHECK_FALSE(Sync::waitForShare(100ms));
		CHECK(std::chrono::steady_clock::now() - from < 30s);
	}
	STRCMP_EQUAL("base", readFile(sides.share / "SONGS/A.XML").c_str());
	Sync again(o, {"SONGS/A.XML"}); // and one that has the time is done
	CHECK(again.run(60s, 60s));
	STRCMP_EQUAL("box save", readFile(sides.share / "SONGS/A.XML").c_str());
}

// Saved as the export's copy is put into the share, on the other thread: the save is the next export's, and a whole sync
// sees it even if it has the size and time of the one before.
TEST(ShareSync, ASaveMadeWhileTheShareIsWrittenIsTheNextSyncs) {
	Sides sides;
	writeFile(sides.share / "SONGS/A.XML", "base");
	sides.sync();
	test_card::holdTime(time(nullptr));
	engineWrites("SONGS/A.XML", "one");
	auto o = sides.options();
	o.ownShareThread = true;
	uint64_t writes = 1;
	o.cardWrites = [&writes](std::string const&) { return writes; };
	{
		SlowShare const slow(sides, 2000);
		Sync exported(o, {"SONGS/A.XML"});
		while (!exported.step([] { return true; })) {
			if (writes == 1 && readFile(sides.share / "SONGS/A.XML") == "one") {
				engineWrites("SONGS/A.XML", "two");
				writes++;
			}
		}
	}
	CHECK_EQUAL(2, writes);
	sides.sync();
	STRCMP_EQUAL("two", readFile(sides.share / "SONGS/A.XML").c_str());
	STRCMP_EQUAL("two", sides.card("SONGS/A.XML").c_str());
}
