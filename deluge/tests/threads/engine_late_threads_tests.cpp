// The engine-late counters' store (engine_late.h) on three threads, as deluq has it: the firmware's publishing after
// each audio routine call, the player adding late periods, and a reader (the status line's, or the voice benchmark's)
// marking and reading. Under ThreadSanitizer, any data race between them stops the run; each read is whole: every
// field of a publish is from the same one.
#include "CppUTest/TestHarness.h"
#include "engine_late.h"
#include <atomic>
#include <thread>

TEST_GROUP(EngineLateThreads){};

namespace {
/// Every field from n, so a read with fields from two publishes shows.
engine_late::Counts from(uint64_t n) {
	return {.renders = n,
	        .engineUnderruns = n,
	        .nearMisses = n,
	        .direnessRises = n,
	        .culls = {.hard = n, .audioClips = n},
	        .published = n};
}
} // namespace

TEST(EngineLateThreads, ReadsAreWholeWhilePublishingAndCountingLatePeriods) {
	constexpr uint64_t kPublishes = 20000;
	constexpr uint64_t kLate = 5000;
	std::atomic<bool> done{false};
	// The first before anyone reads: until then the store has what another test published (EngineLateStore's), whose fields
	// all differ. A reader that came before the firmware's thread had begun took that for a mixed read.
	engine_late::publish(from(1));
	std::jthread firmware([&] {
		for (uint64_t n = 2; n <= kPublishes; n++) {
			engine_late::publish(from(n));
		}
		done = true;
	});
	std::jthread player([] {
		for (uint64_t n = 0; n < kLate; n++) {
			engine_late::periodPlayedLate();
		}
	});
	uint64_t reads = 0;
	uint64_t last = 0;
	while (!done.load()) {
		engine_late::mark();
		engine_late::Counts counts{};
		if (engine_late::read(counts)) {
			CHECK_EQUAL(counts.published, counts.renders);
			CHECK_EQUAL(counts.published, counts.engineUnderruns);
			CHECK_EQUAL(counts.published, counts.nearMisses);
			CHECK_EQUAL(counts.published, counts.direnessRises);
			CHECK_EQUAL(counts.published, counts.culls.hard);
			CHECK_EQUAL(counts.published, counts.culls.audioClips);
			CHECK(counts.published >= last);
			last = counts.published;
			reads++;
		}
	}
	firmware.join();
	player.join();
	engine_late::Counts counts{};
	CHECK(engine_late::read(counts)); // one read at least, if the publishes were all done before the loop's first
	reads++;
	CHECK_EQUAL(kPublishes, counts.published);
	CHECK(counts.latePeriods >= kLate);
	CHECK(reads > 0);
}
