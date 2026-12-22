// The engine-late counters collected from the engine's own state (engine_late_engine.cpp, collect()), on the firmware's
// thread, as the timed audio routine collects them after each call: here the test sets the engine's figures by hand
// and collects. The counters run on from earlier tests, so each check is of a difference.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "engine_late.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>

namespace {
engine_late::Counts now() {
	engine_late::Counts counts{};
	CHECK(engine_late::read(counts));
	return counts;
}
} // namespace

TEST_GROUP(EngineLateCollect) {
	// The engine's headroom counts are left as the test leaves them (reset, then counting on): put back, they would read
	// to the collector as one more reset.
	int32_t savedDireness = 0;
	void setup() override {
		bootOnce();
		savedDireness = AudioEngine::cpuDireness;
	}
	void teardown() override {
		AudioEngine::cpuDireness = savedDireness;
		engine_late::collect();
	}
};

// The engine's headroom counts are added as they rise; a reset of them (the Deluge's render headroom menu) takes
// nothing back: what they count after it is added on. The fewest queued is the fewest ever seen.
TEST(EngineLateCollect, TheEnginesLateCountsAddUpAcrossAReset) {
	engine_late::collect();
	engine_late::Counts const before = now();
	AudioEngine::renderHeadroom.renders += 10;
	AudioEngine::renderHeadroom.underruns += 2;
	AudioEngine::renderHeadroom.nearMisses += 3;
	AudioEngine::renderHeadroom.minQueued = 5;
	engine_late::collect();
	engine_late::Counts after = now();
	CHECK_EQUAL(before.renders + 10, after.renders);
	CHECK_EQUAL(before.engineUnderruns + 2, after.engineUnderruns);
	CHECK_EQUAL(before.nearMisses + 3, after.nearMisses);
	CHECK_EQUAL(std::min(before.fewestQueued, 5u), after.fewestQueued); // earlier tests may have seen fewer
	CHECK(after.published > before.published);
	AudioEngine::resetRenderHeadroom();
	AudioEngine::renderHeadroom.renders = 4;
	AudioEngine::renderHeadroom.underruns = 1;
	AudioEngine::renderHeadroom.minQueued = 90;
	engine_late::collect();
	after = now();
	CHECK_EQUAL(before.renders + 14, after.renders);
	CHECK_EQUAL(before.engineUnderruns + 3, after.engineUnderruns);
	CHECK_EQUAL(before.nearMisses + 3, after.nearMisses);
	CHECK_EQUAL(std::min(before.fewestQueued, 5u), after.fewestQueued);
}

// Direness: as it is now, the highest since mark() and since the start, and each rise from 0 counted once.
TEST(EngineLateCollect, DirenessHighestSinceTheMarkAndItsRises) {
	AudioEngine::cpuDireness = 0;
	engine_late::collect();
	engine_late::mark();
	engine_late::Counts const before = now();
	for (int32_t direness : {0, 4, 6, 3, 0, 0, 2, 0}) {
		AudioEngine::cpuDireness = direness;
		engine_late::collect();
	}
	engine_late::Counts const after = now();
	CHECK_EQUAL(0, after.direness);
	CHECK_EQUAL(6, after.direnessMaxSinceMark);
	CHECK(after.direnessMax >= 6);
	CHECK_EQUAL(before.direnessRises + 2, after.direnessRises);
	engine_late::mark();
	AudioEngine::cpuDireness = 1;
	engine_late::collect();
	CHECK_EQUAL(1, now().direnessMaxSinceMark);
}

// The routine runs thousands of times a second, most of them rendering nothing: a collect with nothing moved since the
// last publishes nothing. A render, a direness change or a mark publishes again.
TEST(EngineLateCollect, NothingMovedNothingPublished) {
	engine_late::collect();
	engine_late::Counts const before = now();
	engine_late::collect();
	engine_late::collect();
	CHECK_EQUAL(before.published, now().published);
	AudioEngine::renderHeadroom.renders += 1;
	engine_late::collect();
	CHECK_EQUAL(before.published + 1, now().published);
	AudioEngine::cpuDireness = AudioEngine::cpuDireness + 1;
	engine_late::collect();
	CHECK_EQUAL(before.published + 2, now().published);
	engine_late::mark();
	engine_late::collect();
	CHECK_EQUAL(before.published + 3, now().published);
	AudioEngine::cullCounts.skipped += 1;
	engine_late::collect();
	CHECK_EQUAL(before.published + 4, now().published);
}
