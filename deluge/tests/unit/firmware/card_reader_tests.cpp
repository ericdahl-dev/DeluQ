// The card reader (card_reader.h): the SDHI's interrupt-driven reads of sample clusters (sd_async.h), on the host. The
// tests give it a card of their own, in memory, whose sector n is filled with n's low byte, and play the firmware's part:
// the next read to do, and what's done with each. Built into HeadlessTests and into ThreadTests (TSan).
#include "CppUTest/TestHarness.h"
#include "card_reader.h"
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
// read is still going, and it's done only once the card has answered and the firmware next calls in, on its thread.
TEST(CardReader, ASlowReadLeavesTheFirmwaresThreadFree) {
	card.hold();
	here.wanted.push_back({7, 1});
	auto longest = Clock::duration::zero();
	auto const timed = [&longest](auto&& call) {
		auto const start = Clock::now();
		call();
		longest = std::max(longest, Clock::now() - start);
	};
	timed([this] { reader->kick(); });
	auto const until = Clock::now() + std::chrono::milliseconds(100);
	while (Clock::now() < until) {
		timed([this] { CHECK(reader->busy()); });
		timed([this] { reader->checkTimeout(); });
	}
	CHECK(longest < std::chrono::milliseconds(5));
	CHECK_EQUAL(0, here.errors.size());

	card.letGo();
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	CHECK_EQUAL(0, here.errors.size()); // Read, but not done until the firmware calls in
	pollUntilDone(1);
	CHECK_EQUAL(1, here.errors.size());
	CHECK(sectorsRead(here.buffers[0], 7));
	CHECK_FALSE(here.calledElsewhere);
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
