// The latest-value slot (latest_slot.h): one thread puts, any thread reads the last value put, whole. Under ThreadSanitizer,
// any data race stops the run. What a scheduler does only now and then, a thread put off its core in the middle of a copy,
// is made to happen here: the slot tells the test before each word it copies.
#include "CppUTest/TestHarness.h"
#include "latest_slot.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <thread>
#include <utility>

namespace {
/// Every word is the same, so a value with words of two shows.
using Value = std::array<uint32_t, 16>;
Value of(uint32_t n) {
	Value value;
	value.fill(n);
	return value;
}

/// What the test does before a word is copied; only the thread that set it runs it.
struct Held {
	static inline thread_local std::function<void(size_t word)> before;
	static void copying(size_t word) {
		if (before) {
			auto const now = std::exchange(before, nullptr); // what it does to the slot isn't held too
			now(word);
			if (!before) {
				before = now;
			}
		}
	}
};
using HeldSlot = latest::Slot<Value, Held>;

/// Runs this each time a copy has come to its middle.
void inTheMiddle(std::function<void()> then) {
	Held::before = [then = std::move(then)](size_t word) {
		if (word == Value{}.size() / 2) {
			then();
		}
	};
}
} // namespace

TEST_GROUP(LatestSlot) {
	void teardown() override { Held::before = nullptr; }
};

TEST(LatestSlot, SaysNothingBeforeTheFirstPut) {
	latest::Slot<Value> slot;
	CHECK_FALSE(slot.read().has_value());
	CHECK(slot.empty());
}

TEST(LatestSlot, ReadsWhatWasPutLast) {
	latest::Slot<Value> slot;
	for (uint32_t n = 1; n <= 5; n++) {
		slot.put(of(n));
		CHECK(slot.read() == of(n));
	}
	CHECK_FALSE(slot.empty());
}

TEST(LatestSlot, SaysNothingOnceClearedUntilTheNextPut) {
	latest::Slot<Value> slot;
	slot.put(of(1));
	slot.clear();
	CHECK_FALSE(slot.read().has_value());
	CHECK(slot.empty());
	slot.put(of(2));
	CHECK(slot.read() == of(2));
}

// The puts are counted in 31 bits; the count goes round.
TEST(LatestSlot, GoesOnAfterTheCountOfPutsGoesRound) {
	latest::Slot<Value> slot(0x7FFFFFFD);
	for (uint32_t n = 1; n <= 6; n++) {
		slot.put(of(n));
		CHECK(slot.read() == of(n));
	}
}

// Put off its core while it writes, the writer holds up no reader.
TEST(LatestSlot, AReadDuringAPutHasTheValueBefore) {
	HeldSlot slot;
	std::optional<Value> during = of(99);
	inTheMiddle([&] { during = slot.read(); });
	slot.put(of(1));
	CHECK_FALSE(during.has_value());
	slot.put(of(2));
	CHECK(during == of(1));
	slot.put(of(3));
	CHECK(during == of(2));
}

TEST(LatestSlot, AReadThatOnePutOvertakesIsWhole) {
	HeldSlot slot;
	slot.put(of(1));
	inTheMiddle([&] { slot.put(of(2)); });
	CHECK(slot.read() == of(1));
}

TEST(LatestSlot, AReadThatTwoPutsOvertakeStartsAgain) {
	HeldSlot slot;
	slot.put(of(1));
	int times = 0;
	inTheMiddle([&] {
		if (times++ == 0) {
			slot.put(of(2));
			slot.put(of(3));
		}
	});
	CHECK(slot.read() == of(3));
	CHECK_EQUAL(2, times);
}

// It never goes on without end, whatever the writer does.
TEST(LatestSlot, AReadThatIsOvertakenEachTimeGivesUp) {
	HeldSlot slot;
	slot.put(of(1));
	uint32_t n = 1;
	int times = 0;
	inTheMiddle([&] {
		times++;
		slot.put(of(++n));
		slot.put(of(++n));
	});
	CHECK_FALSE(slot.read().has_value());
	CHECK_EQUAL(HeldSlot::kTries, times);
	CHECK_FALSE(slot.empty()); // which tells it from a slot nothing was put in
}

// The same with the writer on a thread of its own.
TEST(LatestSlot, AReaderHeldWhileAnotherThreadPutsReadsAWholeValue) {
	HeldSlot slot;
	slot.put(of(1));
	std::atomic<bool> held{false};
	std::atomic<bool> put{false};
	std::jthread writer([&] {
		while (!held.load()) {}
		for (uint32_t n = 2; n <= 8; n++) {
			slot.put(of(n));
		}
		put = true;
	});
	inTheMiddle([&] {
		held = true;
		while (!put.load()) {}
	});
	CHECK(slot.read() == of(8));
}

TEST(LatestSlot, ManyReadersGetWholeValuesAndNeverAnOlderOne) {
	constexpr uint32_t kPuts = 100'000;
	latest::Slot<Value> slot;
	struct Seen {
		uint32_t newest = 0;
		int torn = 0;
		int older = 0;
	};
	std::array<Seen, 4> seen;
	std::atomic<size_t> reading{0};
	std::atomic<bool> done{false};
	{
		std::array<std::jthread, 4> readers;
		for (size_t i = 0; i < readers.size(); i++) {
			readers[i] = std::jthread([&, &mine = seen[i]] {
				reading++;
				for (bool last = false; !last;) {
					last = done.load(); // then one read more: the last value
					if (auto const value = slot.read()) {
						uint32_t const n = value->front();
						mine.torn += *value == of(n) ? 0 : 1;
						mine.older += n < mine.newest ? 1 : 0;
						mine.newest = n;
					}
				}
			});
		}
		while (reading.load() < readers.size()) {}
		for (uint32_t n = 1; n <= kPuts; n++) {
			slot.put(of(n));
		}
		done = true;
	}
	for (Seen const& each : seen) {
		CHECK_EQUAL(0, each.torn);
		CHECK_EQUAL(0, each.older);
		CHECK_EQUAL(kPuts, each.newest);
	}
}
