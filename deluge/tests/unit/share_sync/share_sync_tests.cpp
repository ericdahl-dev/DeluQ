// The share sync's executor end to end (share_sync.h): a temp share folder and a temp FAT image (mkfs.fat), the card
// through the firmware's FatFs (test_card_image.h), the result read back with mtools and from the share folder.
#include "CppUTest/TestHarness.h"
#include "share_sync.h"
#include "test_card_image.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>

namespace fs = std::filesystem;
using share_sync::Sync;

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
		test_card::unmount();
		fs::remove_all(dir);
	}
	// Another image (a deploy rebuilding card.img): a new volume serial.
	void newCard(unsigned kib = 33 * 1024) {
		test_card::unmount();
		fs::remove(image);
		run("mkfs.fat -C -F 32 -n DELUGE " + image + " " + std::to_string(kib) + " > /dev/null 2>&1");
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
	CHECK_FALSE(fs::exists(sides.share / "SYNTHS/.deluq-sync.tmp"));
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
	while (!s.step([] { return true; })) {
		steps++;
		CHECK(steps < 10000);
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
	double worst = 0;
	unsigned pieces = 0;
	while (true) {
		auto const start = std::chrono::steady_clock::now();
		bool const done = s.step([] { return true; });
		double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		worst = std::max(worst, took);
		pieces++;
		if (done) {
			break;
		}
	}
	CHECK_EQUAL(1, s.result().copied);
	CHECK(readFile(sides.share / "SONGS/SAVED.XML") == std::string(20000, 's'));
	// Under 0.5 ms on a PC, as measured; a work-per-piece that grows with the library (a scan of the manifest for each
	// file, say) takes tens of ms here. The bound leaves room for a busy CI runner.
	CHECK_TEXT(worst < 0.003, ("worst piece " + std::to_string(worst * 1e3) + " ms").c_str());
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
