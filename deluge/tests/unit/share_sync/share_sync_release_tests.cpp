// A finished share sync gives back what it worked with a piece at a time (Dex ea1nswib): on the engine's thread, a piece
// is all that may come between two runs of the audio routine. Counted in memory given back, which the time follows and
// no busy machine changes.
#include "CppUTest/TestHarness.h"
#include "share_sync.h"
#include "test_card_image.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {
std::atomic<size_t> givenBack{0};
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
	if (void* const p = std::malloc(size != 0 ? size : 1)) {
		return p;
	}
	throw std::bad_alloc();
}

namespace {
/// The files this thread put in place since the test cleared it, by name.
thread_local std::vector<std::string> placedHere;
}
extern "C" int __real_rename(char const* from, char const* to);
extern "C" int __wrap_rename(char const* from, char const* to) {
	placedHere.push_back(fs::path(to).filename().string());
	return __real_rename(from, to);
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
