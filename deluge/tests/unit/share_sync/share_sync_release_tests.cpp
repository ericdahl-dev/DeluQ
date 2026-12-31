// A finished share sync gives back what it worked with a piece at a time (Dex ea1nswib): on the engine's thread, a piece
// is all that may come between two runs of the audio routine. Counted in memory given back, which the time follows and
// no busy machine changes.
#include "CppUTest/TestHarness.h"
#include "ff.h"
#include "share_sync.h"
#include "test_card_image.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {
std::atomic<size_t> givenBack{0};
/// The biggest block of memory this thread has asked for since the test cleared it.
thread_local size_t biggestBlock = 0;
}
// This program's own, so the test can count.
void operator delete(void* p) noexcept {
	givenBack.fetch_add(1, std::memory_order_relaxed);
	std::free(p);
}
void operator delete(void* p, size_t /*size*/) noexcept {
	operator delete(p);
}
void* operator new(size_t size) {
	biggestBlock = std::max(biggestBlock, size);
	if (void* const p = std::malloc(size != 0 ? size : 1)) {
		return p;
	}
	throw std::bad_alloc();
}

namespace {
/// The files this thread put in place since the test cleared it, by name.
thread_local std::vector<std::string> placedHere;
}
namespace share_sync_test {
void beforeRename(char const* name);
void shareRead(int fd);
}
extern "C" int __real_rename(char const* from, char const* to);
extern "C" int __wrap_rename(char const* from, char const* to) {
	placedHere.push_back(fs::path(to).filename().string());
	share_sync_test::beforeRename(placedHere.back().c_str());
	return __real_rename(from, to);
}
extern "C" int __real_renameat(int fromFolder, char const* from, int toFolder, char const* to);
extern "C" int __wrap_renameat(int fromFolder, char const* from, int toFolder, char const* to) {
	placedHere.emplace_back(to);
	share_sync_test::shareRead(-1);
	return __real_renameat(fromFolder, from, toFolder, to);
}

namespace {
/// What this thread has read of files, in bytes.
thread_local size_t bytesRead = 0;
}
extern "C" ssize_t __real_read(int fd, void* buffer, size_t size);
extern "C" ssize_t __wrap_read(int fd, void* buffer, size_t size) {
	share_sync_test::shareRead(fd);
	ssize_t const got = __real_read(fd, buffer, size);
	bytesRead += got > 0 ? size_t(got) : 0;
	return got;
}

TEST_GROUP(ShareSyncRelease) {
	fs::path dir;
	void setup() override {
		char name[] = "/tmp/share-sync-XXXXXX";
		dir = mkdtemp(name);
		std::string const image = (dir / "card.img").string();
		CHECK_EQUAL(0, std::system(("mkfs.fat -C -F 32 " + image + " 65536 > /dev/null 2>&1").c_str()));
		CHECK(test_card::mount(image));
		for (char const* folder : {"SONGS", "SYNTHS", "KITS"}) {
			fs::create_directories(dir / "share" / folder);
			for (int i = 0; i < 400; i++) {
				fs::path const file = dir / "share" / folder / ("FILE" + std::to_string(i) + ".XML");
				std::ofstream(file) << i;
				// Not still being copied in, which the result's log would say of each.
				fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::minutes(1));
			}
		}
	}
	void teardown() override {
		test_card::unmount();
		fs::remove_all(dir);
	}
};

TEST(ShareSyncRelease, NoPieceNorTheSyncsEndGivesBackEverythingAtOnce) {
	// The card's side only, as at start-up's second half when nothing is new: listed, planned, nothing copied.
	auto sync = std::make_unique<share_sync::Sync>(
	    share_sync::Options{.shareRoot = (dir / "share").string(), .writeCard = false});
	size_t most = 0;
	size_t mostOfAny = 0; // a piece of any kind: the audio routine waits for it
	bool finished = false; // its result complete: what is left is giving back
	for (bool done = false; !done;) {
		bool const releasing = sync->result().done;
		size_t const before = givenBack;
		done = sync->step([] { return true; });
		mostOfAny = std::max(mostOfAny, givenBack - before);
		if (releasing) {
			most = std::max(most, givenBack - before);
			finished = true;
		}
	}
	size_t const before = givenBack;
	sync.reset();
	size_t const atEnd = givenBack - before;
	printf("\nshare sync: %zu given back in its longest piece, %zu in one of any kind, %zu at its end\n", most, mostOfAny, atEnd);
	CHECK(finished);
	CHECK(most < 400);
	CHECK(mostOfAny < 400);
	CHECK(atEnd < 100); // 1200 files: thousands, if it held them until then
}

// The manifest is read some lines a piece, however many files it knows: read whole, it was one of the sync's longest pieces.
// Nor is a list of all the files moved to a bigger block as it grows, all in the one piece.
TEST(ShareSyncRelease, NoPieceReadsTheManifestWholeOrMovesAListOfAllFiles) {
	share_sync::Manifest big{.cardSerial = share_sync::cardSerial()};
	for (int i = 0; i < 3000; i++) {
		big.put({.path = "SAMPLES/LIB/FILE" + std::to_string(i) + ".WAV", .hash = uint64_t(i), .shareSize = 1000,
		         .shareMtimeNs = 1, .cardSize = 1000, .cardFatTime = 1});
	}
	std::string const text = big.text();
	std::ofstream(dir / "share" / share_sync::kManifestName) << text;
	share_sync::Sync sync(share_sync::Options{.shareRoot = (dir / "share").string(), .writeCard = false});
	size_t most = 0;
	size_t const atStart = bytesRead;
	biggestBlock = 0;
	for (bool done = false; !done;) {
		size_t const before = bytesRead;
		done = sync.step([] { return true; });
		most = std::max(most, bytesRead - before);
	}
	CHECK(bytesRead - atStart >= text.size());
	CHECK(most <= 4096);
	CHECK_TEXT(biggestBlock <= 40000, ("biggest block " + std::to_string(biggestBlock)).c_str()); // an index of 3000 files
	// All of it read: every file is still known.
	std::ifstream in(dir / "share" / share_sync::kManifestName);
	std::string const back{std::istreambuf_iterator<char>(in), {}};
	CHECK_EQUAL(big.files.size(), share_sync::Manifest::parse(back).files.size());
}

// The manifest and the log replace their old files on a thread of their own: on the UNO Q that takes the engine's thread
// 1 ms, as the song plays.
TEST(ShareSyncRelease, TheManifestAndTheLogArentPutInPlaceOnTheSyncsThread) {
	std::ofstream(dir / "share" / "SONGS" / "STILL-COPYING.XML") << "x"; // just now: skipped, which the log says
	placedHere.clear();
	share_sync::Sync sync(share_sync::Options{.shareRoot = (dir / "share").string(), .writeCard = false});
	while (!sync.step([] { return true; })) {
		std::this_thread::yield();
	}
	CHECK(fs::exists(dir / "share" / share_sync::kManifestName));
	CHECK(fs::exists(dir / "share" / share_sync::kLogName));
	CHECK_EQUAL(0, (int)placedHere.size());
}

// The manifest says what is on the card, so the card's disk has it first: a power cut then never leaves the manifest with a
// copy that isn't there. If the disk fails, the old manifest stays.
TEST(ShareSyncRelease, TheCardIsFlushedBeforeTheManifestIsPutInPlace) {
	fs::path const manifest = dir / "share" / share_sync::kManifestName;
	for (bool const works : {false, true}) {
		int flushes = 0;
		bool thereAlready = false;
		share_sync::Options options{.shareRoot = (dir / "share").string(), .writeCard = false};
		options.flushCardHere = [&] {
			flushes++;
			thereAlready = fs::exists(manifest);
			return works;
		};
		share_sync::Sync sync(options);
		sync.run();
		CHECK_EQUAL(1, flushes);
		CHECK_FALSE(thereAlready);
		CHECK_EQUAL(works, fs::exists(manifest));
		CHECK_EQUAL(!works, sync.result().failed);
	}
}

// Each copy onto the card is on its disk, whole, before it takes a name of its own.
TEST(ShareSyncRelease, ACopyIsFlushedBeforeItGetsItsName) {
	fs::remove_all(dir / "share" / "SYNTHS");
	fs::remove_all(dir / "share" / "KITS");
	int flushes = 0;
	int held = 0;
	bool namedEarly = false;
	unsigned most = 0;
	share_sync::Options options{.shareRoot = (dir / "share").string()};
	auto const named = [] {
		unsigned n = 0;
		DIR songs{};
		FILINFO info{};
		if (f_opendir(&songs, "SONGS") == FR_OK) {
			while (f_readdir(&songs, &info) == FR_OK && info.fname[0] != 0) {
				n += info.fname[0] != '.' ? 1 : 0;
			}
			f_closedir(&songs);
		}
		return n;
	};
	options.flushCard = [&] {
		namedEarly |= named() != (unsigned)flushes;
		flushes++;
		return true;
	};
	options.holdCardFlushes = [&](bool hold) { held += hold ? 1 : -1; };
	share_sync::Sync sync(options);
	sync.run();
	most = named();
	CHECK_FALSE(namedEarly);
	CHECK_EQUAL(400, flushes);
	CHECK_EQUAL(400u, most);
	CHECK_EQUAL(0, held);
}
