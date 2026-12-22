// The share sync's planner (share_sync_plan.h): what each case of both sides and the last sync plans, as literal
// actions.
#include "CppUTest/TestHarness.h"
#include "share_sync_plan.h"
#include <string>
#include <vector>

using namespace share_sync;

namespace {
constexpr int64_t kSecond = 1'000'000'000;
constexpr int64_t kNow = 1'800'000'000 * kSecond;
constexpr uint32_t kSerial = 0x1234ABCD;

std::string text(Action const& a) {
	static char const* const ops[] = {"toCard", "toShare", "same", "skip"};
	static char const* const whys[] = {"", " badName", " busy", " inUse"};
	return std::string(ops[int(a.op)]) + " " + a.path + (a.keepBak ? " bak" : "") + whys[int(a.why)];
}
std::string text(std::vector<Action> const& actions) {
	std::string all;
	for (auto const& a : actions) {
		all += text(a) + "\n";
	}
	return all;
}

// A world to plan in: a manifest, both sides, what's in use.
struct World {
	Manifest manifest{.cardSerial = kSerial};
	std::vector<ShareFile> share;
	std::vector<CardFile> card;
	std::set<std::string> inUse;
	uint32_t serial = kSerial;

	Input input() const {
		return {.manifest = manifest, .share = share, .card = card, .nowNs = kNow, .cardSerial = serial, .inUse = inUse};
	}
	std::string planned() const { return text(plan(input())); }
	// A file synced at the last sync, unchanged on both sides since.
	void synced(std::string const& path, uint64_t hash) {
		manifest.put({.path = path, .hash = hash, .shareSize = 10, .shareMtimeNs = kNow - 100 * kSecond, .cardSize = 10,
		              .cardFatTime = 0x5A000000});
		share.push_back({.path = path, .size = 10, .mtimeNs = kNow - 100 * kSecond});
		card.push_back({.path = path, .size = 10, .fatTime = 0x5A000000, .mtimeNs = kNow - 100 * kSecond});
	}
};
} // namespace

TEST_GROUP(SharePlan){};

TEST(SharePlan, AFileOnOneSideOnlyIsCopiedToTheOther) {
	World w;
	w.share.push_back({.path = "SONGS/NEW.XML", .size = 5, .mtimeNs = kNow - 60 * kSecond});
	w.card.push_back({.path = "SYNTHS/SAVED.XML", .size = 7, .fatTime = 1, .mtimeNs = kNow - 60 * kSecond});
	STRCMP_EQUAL("toCard SONGS/NEW.XML\ntoShare SYNTHS/SAVED.XML\n", w.planned().c_str());
}

TEST(SharePlan, BothSidesTheSameWithNoLastSyncIsNothingToCopy) {
	World w;
	w.share.push_back({.path = "SONGS/A.XML", .size = 5, .mtimeNs = kNow - 60 * kSecond, .hash = 7});
	w.card.push_back({.path = "SONGS/A.XML", .size = 5, .fatTime = 1, .mtimeNs = kNow - 9 * kSecond, .hash = 7});
	STRCMP_EQUAL("same SONGS/A.XML\n", w.planned().c_str());
}

TEST(SharePlan, BothSidesDifferentWithNoLastSyncTheNewerWinsAndTheOtherIsKept) {
	World w;
	w.share.push_back({.path = "SONGS/A.XML", .size = 5, .mtimeNs = kNow - 60 * kSecond, .hash = 7});
	w.card.push_back({.path = "SONGS/A.XML", .size = 5, .fatTime = 1, .mtimeNs = kNow - 9 * kSecond, .hash = 8});
	w.share.push_back({.path = "SONGS/B.XML", .size = 5, .mtimeNs = kNow - 6 * kSecond, .hash = 7});
	w.card.push_back({.path = "SONGS/B.XML", .size = 5, .fatTime = 1, .mtimeNs = kNow - 9 * kSecond, .hash = 8});
	STRCMP_EQUAL("toShare SONGS/A.XML bak\ntoCard SONGS/B.XML bak\n", w.planned().c_str());
}

TEST(SharePlan, OnlyTheShareChangedSoItIsCopiedOntoTheCard) {
	World w;
	w.synced("SONGS/A.XML", 1);
	w.share[0].size = 11;
	w.share[0].mtimeNs = kNow - 30 * kSecond;
	w.share[0].hash = 2;
	STRCMP_EQUAL("toCard SONGS/A.XML\n", w.planned().c_str());
}

TEST(SharePlan, OnlyTheCardChangedSoItIsCopiedIntoTheShare) {
	World w;
	w.synced("KITS/K.XML", 1);
	w.card[0].fatTime = 0x5A010000;
	w.card[0].mtimeNs = kNow - 1 * kSecond; // the card's files are never too new to copy
	w.card[0].hash = 2;
	STRCMP_EQUAL("toShare KITS/K.XML\n", w.planned().c_str());
}

TEST(SharePlan, BothChangedTheNewerWinsAndATieGoesToTheShare) {
	World w;
	w.synced("SONGS/A.XML", 1);
	w.synced("SONGS/B.XML", 1);
	for (auto* f : {&w.share[0], &w.share[1]}) {
		f->mtimeNs = kNow - 20 * kSecond;
		f->hash = 2;
	}
	w.card[0].fatTime = w.card[1].fatTime = 0x5A010000;
	w.card[0].hash = w.card[1].hash = 3;
	w.card[0].mtimeNs = kNow - 10 * kSecond;
	w.card[1].mtimeNs = kNow - 20 * kSecond;
	STRCMP_EQUAL("toShare SONGS/A.XML bak\ntoCard SONGS/B.XML bak\n", w.planned().c_str());
}

TEST(SharePlan, ANewTimeWithTheSameContentIsNoChange) {
	World w;
	w.synced("SONGS/A.XML", 1);
	w.card[0].fatTime = 0x5B000000;
	w.card[0].hash = 1;
	w.share[0].mtimeNs = kNow - 50 * kSecond;
	w.share[0].hash = 1;
	STRCMP_EQUAL("same SONGS/A.XML\n", w.planned().c_str());
}

TEST(SharePlan, BothChangedToTheSameContentIsNothingToCopy) {
	World w;
	w.synced("SONGS/A.XML", 1);
	w.card[0].fatTime = 0x5B000000;
	w.card[0].hash = 9;
	w.share[0].mtimeNs = kNow - 50 * kSecond;
	w.share[0].hash = 9;
	STRCMP_EQUAL("same SONGS/A.XML\n", w.planned().c_str());
}

// A deploy rebuilt card.img: every card time is new and its files are the deploy's. What differs comes from the share,
// with no .bak; but the start song is the deploy's choice: it goes into the share, the share's kept. What's the same is
// nothing to copy.
TEST(SharePlan, OnANewCardTheShareWinsButTheStartSongIsTheDeploys) {
	World w;
	w.serial = kSerial + 1;
	w.synced("SONGS/HEADLESS.XML", 1);
	w.synced("SONGS/A.XML", 1);
	w.synced("SONGS/B.XML", 1);
	for (auto& c : w.card) {
		c.fatTime = 0x5C000000;
		c.mtimeNs = kNow - 30 * kSecond;
		c.hash = 5;
	}
	w.card[2].hash = 1;
	STRCMP_EQUAL("toCard SONGS/A.XML\nsame SONGS/B.XML\ntoShare SONGS/HEADLESS.XML bak\n", w.planned().c_str());
}

// Even when the card's file is the newer one.
TEST(SharePlan, ANewCardLosesToAnOlderShareFile) {
	World w;
	w.serial = kSerial + 1;
	w.synced("SONGS/A.XML", 1);
	w.card[0].fatTime = 0x5C000000;
	w.card[0].mtimeNs = kNow - 1 * kSecond;
	w.card[0].hash = 5;
	STRCMP_EQUAL("toCard SONGS/A.XML\n", w.planned().c_str());
}

TEST(SharePlan, AFileDeletedOnTheCardComesBackFromTheShare) {
	World w;
	w.synced("SAMPLES/X.WAV", 1);
	w.card.clear();
	STRCMP_EQUAL("toCard SAMPLES/X.WAV\n", w.planned().c_str());
}

TEST(SharePlan, AFileDeletedInTheShareComesBackFromTheCard) {
	World w;
	w.synced("SAMPLES/X.WAV", 1);
	w.share.clear();
	STRCMP_EQUAL("toShare SAMPLES/X.WAV\n", w.planned().c_str());
}

TEST(SharePlan, NamesFatCantHoldAreSkipped) {
	World w;
	for (char const* name : {"SONGS/WHAT?.XML", "SONGS/A:B.XML", "SONGS/TRAILING.", "SONGS/SPACE /X.XML",
	                         "SONGS/CAF\xC3\xA9.XML", "SONGS/TAB\t.XML", "SONGS/STAR*.XML", "SONGS/PIPE|.XML"}) {
		w.share.push_back({.path = name, .size = 1, .mtimeNs = kNow - 60 * kSecond});
	}
	STRCMP_EQUAL("skip SONGS/A:B.XML badName\nskip SONGS/CAF\xC3\xA9.XML badName\nskip SONGS/PIPE|.XML badName\n"
	             "skip SONGS/SPACE /X.XML badName\nskip SONGS/STAR*.XML badName\nskip SONGS/TAB\t.XML badName\n"
	             "skip SONGS/TRAILING. badName\nskip SONGS/WHAT?.XML badName\n",
	             w.planned().c_str());
}

TEST(SharePlan, ShareNamesThatClashButForCaseAreSkipped) {
	World w;
	w.share.push_back({.path = "SONGS/Beat.XML", .size = 1, .mtimeNs = kNow - 60 * kSecond});
	w.share.push_back({.path = "SONGS/BEAT.XML", .size = 2, .mtimeNs = kNow - 60 * kSecond});
	w.share.push_back({.path = "SONGS/other.xml", .size = 2, .mtimeNs = kNow - 60 * kSecond});
	STRCMP_EQUAL("skip SONGS/BEAT.XML badName\nskip SONGS/Beat.XML badName\ntoCard SONGS/other.xml\n",
	             w.planned().c_str());
}

TEST(SharePlan, AShareFileChangedInTheLastFiveSecondsIsLeftForNextTime) {
	World w;
	w.share.push_back({.path = "SAMPLES/BIG.WAV", .size = 1, .mtimeNs = kNow - 4 * kSecond});
	w.share.push_back({.path = "SAMPLES/DONE.WAV", .size = 1, .mtimeNs = kNow - kSettleNs});
	STRCMP_EQUAL("skip SAMPLES/BIG.WAV busy\ntoCard SAMPLES/DONE.WAV\n", w.planned().c_str());
}

// The engine reads a loaded sample's clusters from where they were: a copy over it would leave it reading stale ones.
// Copying it into the share only reads it.
TEST(SharePlan, ACardFileInUseIsNotCopiedOverButIsCopiedFrom) {
	World w;
	w.inUse = {"SAMPLES/KICK.WAV", "SAMPLES/SNARE.WAV"};
	w.synced("SAMPLES/Kick.wav", 1);
	w.share[0].mtimeNs = kNow - 30 * kSecond;
	w.share[0].hash = 2;
	w.synced("SAMPLES/SNARE.WAV", 1);
	w.card[1].fatTime = 0x5A010000;
	w.card[1].hash = 3;
	STRCMP_EQUAL("skip SAMPLES/Kick.wav inUse\ntoShare SAMPLES/SNARE.WAV\n", w.planned().c_str());
}

TEST(SharePlan, HashesAreNeededWhereATimeOrSizeChangedOrNoLastSyncTells) {
	World w;
	w.synced("A/SAME", 1);
	w.synced("A/SHARE", 1);
	w.share[1].mtimeNs = kNow - 30 * kSecond;
	w.synced("A/CARD", 1);
	w.card[2].size = 11;
	w.share.push_back({.path = "A/BOTH", .size = 1, .mtimeNs = kNow - 60 * kSecond});
	w.card.push_back({.path = "A/BOTH", .size = 1, .fatTime = 1});
	w.share.push_back({.path = "A/SHAREONLY", .size = 1, .mtimeNs = kNow - 60 * kSecond});
	Needed const needed = hashesNeeded(w.input());
	CHECK((std::vector<std::string>{"A/BOTH", "A/SHARE"}) == needed.share);
	CHECK((std::vector<std::string>{"A/BOTH", "A/CARD"}) == needed.card);
}

TEST(SharePlan, OnANewCardEveryCardFileOnBothSidesNeedsItsHash) {
	World w;
	w.serial = kSerial + 1;
	w.synced("A/X", 1);
	Needed const needed = hashesNeeded(w.input());
	CHECK(needed.share.empty());
	CHECK((std::vector<std::string>{"A/X"}) == needed.card);
}

TEST(SharePlan, TheManifestReadsBackAsItWasWritten) {
	Manifest m{.cardSerial = 0xDEADBEEF};
	m.put({.path = "SONGS/A B.XML", .hash = 0xFFFFFFFFFFFFFFFF, .shareSize = 3, .shareMtimeNs = -5, .cardSize = 4,
	       .cardFatTime = 0x5A0B1C2D});
	m.put({.path = "KITS/K.XML", .hash = 1});
	m.put({.path = "SONGS/A B.XML", .hash = 2});
	Manifest const back = Manifest::parse(m.text());
	CHECK(back.cardSerial == 0xDEADBEEF);
	CHECK_EQUAL(2, back.files.size());
	Known const* a = back.find("songs/a b.xml");
	CHECK(a != nullptr);
	CHECK_EQUAL(2, a->hash);
	CHECK(Manifest::parse("garbage\n1\t2\n").files.empty());
	CHECK_FALSE(Manifest::parse("").cardSerial.has_value());
}

// A file the last sync wrote into the share is new by its time, but not a change: not "still being copied".
TEST(SharePlan, AShareFileTheLastSyncLeftIsNotBusy) {
	World w;
	w.synced("SONGS/A.XML", 1);
	w.manifest.files[0].shareMtimeNs = w.share[0].mtimeNs = kNow - 1 * kSecond;
	STRCMP_EQUAL("same SONGS/A.XML\n", w.planned().c_str());
}

// No manifest at all (the first sync ever, or one lost) is no new card: with nothing to tell by, the newer wins.
TEST(SharePlan, NoManifestIsNoNewCardTheNewerWins) {
	World w;
	w.manifest = {};
	w.share.push_back({.path = "SONGS/A.XML", .size = 5, .mtimeNs = kNow - 60 * kSecond, .hash = 7});
	w.card.push_back({.path = "SONGS/A.XML", .size = 5, .fatTime = 1, .mtimeNs = kNow - 9 * kSecond, .hash = 8});
	STRCMP_EQUAL("toShare SONGS/A.XML bak\n", w.planned().c_str());
	CHECK((std::vector<std::string>{"SONGS/A.XML"}) == hashesNeeded(w.input()).card);
}
