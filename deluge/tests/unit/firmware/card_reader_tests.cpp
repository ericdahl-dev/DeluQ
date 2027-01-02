// The card reader (card_reader.h): the SDHI's interrupt-driven reads of sample clusters (sd_async.h), on the host. The
// tests give it a card of their own, in memory, whose sector n is filled with n's low byte, and play the firmware's part:
// the next read to do, and what's done with each. Built into HeadlessTests and into ThreadTests (TSan).
#include "CppUTest/TestHarness.h"
#include "card_reader.h"
#include "read_times.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr long kSectorSize = 512;
constexpr unsigned long kCardSectors = 64;

/// The tests' card: sector n reads as 512 bytes of n's low byte. A read can be held until the test lets it go.
struct TestCard {
	std::mutex mutex;
	std::condition_variable changed;
	bool holding = false;
	int readsInFlight = 0;
	int mostInFlight = 0;
	int error = 0; ///< What each read answers (0: SD_OK)

	int read(unsigned char* buff, unsigned long sector, long count) {
		std::unique_lock lock(mutex);
		readsInFlight++;
		mostInFlight = std::max(mostInFlight, readsInFlight);
		changed.wait(lock, [this] { return !holding; });
		for (long i = 0; i < count; i++) {
			std::memset(buff + i * kSectorSize, static_cast<int>((sector + i) & 0xFF), kSectorSize);
		}
		readsInFlight--;
		return error;
	}
	void hold() {
		std::lock_guard lock(mutex);
		holding = true;
	}
	void letGo() {
		{
			std::lock_guard lock(mutex);
			holding = false;
		}
		changed.notify_all();
	}
};

/// The firmware's part: the reads it wants, in order, and the ones done. Only the test's thread may touch it.
struct Firmware {
	struct Wanted {
		unsigned long sector;
		long count;
	};
	std::deque<Wanted> wanted;
	std::vector<std::vector<unsigned char>> buffers;
	std::vector<int> errors;   ///< Each done read's, in order
	int nextCalls = 0;
	std::thread::id calledOn{};
	bool calledElsewhere = false;

	void calledHere() {
		if (std::this_thread::get_id() != calledOn) {
			calledElsewhere = true;
		}
	}
};
Firmware* firmware = nullptr;

bool nextRead(SdAsyncRead* read) {
	firmware->calledHere();
	firmware->nextCalls++;
	if (firmware->wanted.empty()) {
		return false;
	}
	auto [sector, count] = firmware->wanted.front();
	firmware->wanted.pop_front();
	firmware->buffers.emplace_back(count * kSectorSize, 0xEE);
	*read = {.buff = firmware->buffers.back().data(),
	         .sector = sector,
	         .count = count,
	         .user = reinterpret_cast<void*>(firmware->buffers.size())};
	return true;
}
void readDone(void* user, int error) {
	firmware->calledHere();
	CHECK_EQUAL(firmware->errors.size() + 1, reinterpret_cast<size_t>(user));
	firmware->errors.push_back(error);
}

bool sectorsRead(std::vector<unsigned char> const& buffer, unsigned long sector) {
	for (size_t i = 0; i < buffer.size(); i++) {
		if (buffer[i] != ((sector + i / kSectorSize) & 0xFF)) {
			return false;
		}
	}
	return true;
}
} // namespace

TEST_GROUP(CardReader) {
	TestCard card;
	Firmware here;
	host_card::CardReader* reader = nullptr;

	void setup() override {
		here.calledOn = std::this_thread::get_id();
		firmware = &here;
		reader = new host_card::CardReader(
		    [this](unsigned char* buff, unsigned long sector, long count) { return card.read(buff, sector, count); });
		reader->init(nextRead, readDone);
	}
	void teardown() override {
		card.letGo();
		delete reader;
		firmware = nullptr;
	}
	/// Polls as the firmware does (sd_async_check_timeout()) until `done` reads are done, or a second has gone.
	void pollUntilDone(size_t done) {
		auto const until = Clock::now() + std::chrono::seconds(1);
		while (here.errors.size() < done && Clock::now() < until) {
			reader->checkTimeout();
			std::this_thread::yield();
		}
	}
};

// Its thread is there from the firmware's start-up on, and not made at the first read, which may be asked for as a song plays.
TEST(CardReader, ItsThreadStartsBeforeAnyRead) {
	std::atomic<bool> started{false};
	host_card::CardReader reader([](unsigned char*, unsigned long, long) { return 0; }, [&started] { started = true; });
	reader.init([](SdAsyncRead*) { return false; }, [](void*, int) {});
	auto const until = Clock::now() + std::chrono::seconds(2);
	while (!started && Clock::now() < until) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(started);
}

// A read the firmware hands over when it kicks the reader is read from the card into its buffer, and done with SD_OK.
TEST(CardReader, AKickedReadLandsInItsBufferAndIsDone) {
	here.wanted.push_back({5, 2});
	reader->kick();
	pollUntilDone(1);
	CHECK_EQUAL(1, here.errors.size());
	CHECK_EQUAL(0, here.errors[0]);
	CHECK(sectorsRead(here.buffers[0], 5));
	CHECK_FALSE(reader->busy());
}

// While the card takes its time over a read, the firmware's thread doesn't wait for it: each call returns at once, the
// read is still going, and it's done only once the card has answered and the firmware next calls in, on its thread. A
// busy machine can hold the thread off in the middle of a call, so what counts is the quickest kick of five, and that
// the polls that took long are few: a call that waits, waits every time.
TEST(CardReader, ASlowReadLeavesTheFirmwaresThreadFree) {
	constexpr auto kLong = std::chrono::milliseconds(5);
	auto quickestKick = Clock::duration::max();
	int polls = 0;
	int longPolls = 0;
	for (size_t read = 0; read < 5; read++) {
		card.hold();
		here.wanted.push_back({7 + read, 1});
		auto const kicked = Clock::now();
		reader->kick();
		quickestKick = std::min(quickestKick, Clock::now() - kicked);
		auto const until = Clock::now() + std::chrono::milliseconds(20);
		for (auto from = Clock::now(); from < until;) {
			CHECK(reader->busy());
			reader->checkTimeout();
			auto const to = Clock::now();
			polls++;
			longPolls += to - from >= kLong ? 1 : 0;
			from = to;
		}
		CHECK_EQUAL(read, here.errors.size());

		card.letGo();
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		CHECK_EQUAL(read, here.errors.size()); // Read, but not done until the firmware calls in
		pollUntilDone(read + 1);
		CHECK_EQUAL(read + 1, here.errors.size());
		CHECK(sectorsRead(here.buffers[read], 7 + read));
	}
	CHECK(quickestKick < kLong);
	CHECK(longPolls * 10 < polls); // tens of thousands of polls, unless they wait
	CHECK_FALSE(here.calledElsewhere);
}

// The reader's thread is put off its core as it goes to sleep after a read, until the firmware has gone on: that one has the
// read done, hands over the next and looks 20 times. The next read isn't lost, and the order is kept. (The limit only ends a
// run that fails.)
TEST(CardReader, TheNextReadIsHandedOverWhileTheReadersThreadIsHeld) {
	static std::atomic<int> looks;
	static std::atomic<int> held;
	static std::atomic<bool> inTime;
	looks = 0;
	held = 0;
	inTime = false;
	auto const limit = [] { return Clock::now() + std::chrono::seconds(20); };
	here.wanted = {{1, 1}, {9, 4}, {30, 2}};
	card.hold();
	reader->kick();
	reader->setAsItGoesToSleep([] {
		if (held++ != 0) {
			return;
		}
		auto const until = Clock::now() + std::chrono::seconds(20);
		while (looks < 20 && Clock::now() < until) {
			std::this_thread::yield();
		}
		inTime = looks >= 20;
	});
	card.letGo();
	auto const until = limit();
	while (held == 0 && Clock::now() < until) {
		std::this_thread::yield(); // the first read is done now, and not delivered
	}
	CHECK_EQUAL(0, here.errors.size());
	while (looks < 20) {
		CHECK(reader->busy());
		looks++;
	}
	CHECK_EQUAL(1, here.errors.size()); // the second waits for the held thread
	auto const end = limit();
	while (here.errors.size() < 3 && Clock::now() < end) {
		reader->checkTimeout();
		std::this_thread::yield();
	}
	CHECK_TRUE_TEXT(inTime, "the firmware's thread waited for the held one");
	CHECK_EQUAL(3, here.errors.size());
	CHECK(sectorsRead(here.buffers[0], 1));
	CHECK(sectorsRead(here.buffers[1], 9));
	CHECK(sectorsRead(here.buffers[2], 30));
	CHECK_EQUAL(1, card.mostInFlight);
	CHECK_FALSE(here.calledElsewhere);
}

// One after another from one kick: none is lost, read twice or mixed up with the one before.
TEST(CardReader, EachOfManyReadsIsDoneOnceWithItsOwnSectors) {
	constexpr size_t kReads = 20000;
	for (size_t i = 0; i < kReads; i++) {
		here.wanted.push_back({i, 1});
	}
	here.buffers.reserve(kReads);
	reader->kick();
	auto const until = Clock::now() + std::chrono::seconds(60);
	while (reader->busy() && Clock::now() < until) {
	}
	CHECK_EQUAL(kReads, here.errors.size());
	for (size_t i = 0; i < kReads; i++) {
		CHECK(sectorsRead(here.buffers[i], i));
	}
	CHECK_EQUAL(1, card.mostInFlight);
}

// Reads go one at a time, each handed out only once the one before is done, in the order the firmware wants them, and
// all of them from one kick, as the interrupt goes straight on to the next.
TEST(CardReader, ReadsFollowOneAnotherFromOneKick) {
	here.wanted = {{1, 1}, {9, 4}, {30, 2}};
	reader->kick();
	pollUntilDone(3);
	CHECK_EQUAL(3, here.errors.size());
	CHECK(sectorsRead(here.buffers[0], 1));
	CHECK(sectorsRead(here.buffers[1], 9));
	CHECK(sectorsRead(here.buffers[2], 30));
	CHECK_EQUAL(1, card.mostInFlight);
	CHECK_EQUAL(4, here.nextCalls); // The last one found nothing more
	CHECK_FALSE(reader->busy());
	CHECK_FALSE(here.calledElsewhere);
}

// Paused, the reader starts nothing, kicked or not; the read it was on still finishes. Resumed, the next kick starts.
TEST(CardReader, PausedItStartsNoRead) {
	here.wanted = {{2, 1}, {3, 1}};
	card.hold();
	reader->kick();
	reader->pause();
	card.letGo();
	pollUntilDone(1);
	CHECK_EQUAL(1, here.errors.size());
	reader->kick();
	reader->checkTimeout();
	CHECK_FALSE(reader->busy());
	CHECK_EQUAL(1, here.nextCalls);

	reader->resume();
	reader->kick();
	pollUntilDone(2);
	CHECK_EQUAL(2, here.errors.size());
	CHECK(sectorsRead(here.buffers[1], 3));
}

// A read that fails is done with the card's error, and the reader starts nothing more until recover(), as on the
// Deluge, where the firmware puts the SDHI right first.
TEST(CardReader, AFailedReadStopsItTilRecovered) {
	here.wanted = {{4, 1}, {5, 1}};
	card.error = -1; // SD_ERR
	reader->kick();
	pollUntilDone(1);
	CHECK_EQUAL(1, here.errors.size());
	CHECK_EQUAL(-1, here.errors[0]);
	CHECK_FALSE(reader->busy());
	reader->kick();
	reader->checkTimeout();
	CHECK_EQUAL(1, here.nextCalls);

	card.error = 0;
	reader->recover();
	reader->kick();
	pollUntilDone(2);
	CHECK_EQUAL(0, here.errors[1]);
	CHECK(sectorsRead(here.buffers[1], 5));
}

// Its thread starts once, as its owner says (host_card.cpp makes it real-time there), on the thread that then reads.
TEST(CardReader, ItsThreadStartsAsItsOwnerSays) {
	std::atomic<int> starts{0};
	std::atomic<bool> startedElsewhere{false};
	std::thread::id const test = std::this_thread::get_id();
	delete reader;
	reader = new host_card::CardReader(
	    [this](unsigned char* buff, unsigned long sector, long count) { return card.read(buff, sector, count); },
	    [&] {
		    starts++;
		    startedElsewhere = std::this_thread::get_id() != test;
	    });
	reader->init(nextRead, readDone);
	here.wanted = {{1, 1}, {2, 1}};
	reader->kick();
	pollUntilDone(2);
	here.wanted = {{3, 1}};
	reader->kick();
	pollUntilDone(3);
	CHECK_EQUAL(3, here.errors.size());
	CHECK_EQUAL(1, starts.load());
	CHECK(startedElsewhere.load());
}

// Destroyed with a read handed over that its thread hasn't started, it ends without reading it: the firmware that
// handed it over is going.
TEST(CardReader, DestroyedItDoesntStartAReadItWasHanded) {
	std::mutex gate;
	std::unique_lock held(gate);
	delete reader;
	std::atomic<int> reads{0};
	reader = new host_card::CardReader(
	    [&reads](unsigned char* /*buff*/, unsigned long /*sector*/, long /*count*/) {
		    reads++;
		    return 0;
	    },
	    [&gate] { std::lock_guard wait(gate); }); // Its thread waits here, before it looks for a read
	reader->init(nextRead, readDone);
	here.wanted.push_back({1, 1});
	reader->kick(); // Handed over; the thread is held before it can start it
	std::thread destroying([this] {
		delete reader;
		reader = nullptr;
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // The destructor is waiting for the thread by now
	held.unlock();
	destroying.join();
	CHECK_EQUAL(0, reads.load());
}

// The firmware waits for a read by looking again and again, and nothing between (AudioFileManager::forgetClusterRead(),
// loadEnqueuedClusterNow()): that read is waited for, and said to be once, however long it takes.
TEST(CardReader, AReadLookedForAgainAndAgainIsWaitedForOnce) {
	card.hold();
	here.wanted = {{1, 1}, {2, 1}};
	reader->kick();
	CHECK_FALSE(reader->checkTimeout()); // it may only be looking in
	CHECK(reader->checkTimeout());
	CHECK_FALSE(reader->checkTimeout());
	CHECK_FALSE(reader->checkTimeout());
	card.letGo();
	pollUntilDone(2);

	// The next that is waited for counts again.
	card.hold();
	here.wanted = {{3, 1}};
	reader->kick();
	CHECK_FALSE(reader->checkTimeout());
	CHECK(reader->checkTimeout());
}

// Its "load clusters" task looks once and then kicks, each time it runs: however often that is, it waits for nothing.
// Nor is there anything to wait for with no read under way.
TEST(CardReader, AReadTheLoadingTaskLooksInOnIsNotWaitedFor) {
	CHECK_FALSE(reader->checkTimeout());
	CHECK_FALSE(reader->checkTimeout());
	card.hold();
	here.wanted = {{1, 1}};
	reader->kick();
	for (int i = 0; i < 5; i++) {
		CHECK_FALSE(reader->checkTimeout());
		reader->kick();
	}
}

// How long the reads took (read_times.h), worked by hand: 80, 100, 101, 3000 and 60000 us are 63281 us.
TEST(CardReader, TheReadTimesAreCountedUntilTheyAreTaken) {
	host_card::ReadTimes times;
	CHECK_FALSE(times.take().has_value()); // off unless asked for
	times.setOn(true);
	for (uint32_t const us : {80u, 100u, 101u, 3000u, 60000u}) {
		times.took(us);
	}
	times.waitedFor();
	auto const taken = times.take();
	CHECK(taken.has_value());
	CHECK_EQUAL(5u, taken->count);
	CHECK_EQUAL(63281u, taken->totalUs);
	CHECK_EQUAL(60000u, taken->longestUs);
	CHECK_EQUAL(1u, taken->waitedFor);
	// Up to 0.1 ms, 0.25, 0.5, 1, 2, 5, 10, 50, and over.
	std::array<uint32_t, 9> const spread{2, 1, 0, 0, 0, 1, 0, 0, 1};
	CHECK(spread == taken->spread);

	CHECK_EQUAL(0u, times.take()->count); // they start again
	CHECK_EQUAL(0u, times.take()->longestUs);
	times.setOn(false);
	CHECK_FALSE(times.take().has_value());
}

// Taken on one thread while the card reader counts on its own, none is lost or counted twice.
TEST(CardReader, TheReadTimesAreTakenWhileTheReaderCounts) {
	constexpr uint32_t kReads = 20000;
	host_card::ReadTimes times;
	times.setOn(true);
	std::atomic<bool> ended{false};
	std::thread counting([&] {
		for (uint32_t i = 0; i < kReads; i++) {
			times.took(300);
		}
		ended = true;
	});
	uint32_t count = 0;
	uint32_t spread = 0;
	uint32_t total = 0;
	for (bool last = false; !last;) {
		last = ended;
		auto const taken = times.take();
		count += taken->count;
		spread += taken->spread[2];
		total += taken->totalUs;
	}
	counting.join();
	CHECK_EQUAL(kReads, count);
	CHECK_EQUAL(kReads, spread);
	CHECK_EQUAL(kReads * 300, total);
}
