// The engine-late counters' store (engine_late.h): what the firmware's thread publishes, another thread reads whole,
// with the player's late periods added. Built into InstrumentTests with the other host layer tests, and into
// ThreadTests, whose own test reads it from another thread while it is published.
#include "CppUTest/TestHarness.h"
#include "engine_late.h"

TEST_GROUP(EngineLateStore){};

// What was published is what is read, every field; the player's late periods are added to the published ones.
TEST(EngineLateStore, AReadGivesWhatWasPublishedWithThePlayersLatePeriods) {
	engine_late::Counts read{};
	uint64_t const lateBefore = (engine_late::read(read), read.latePeriods); // whatever earlier tests left
	engine_late::Counts const published{.renders = 0x1'0000'0007,
	                                    .engineUnderruns = 5,
	                                    .nearMisses = 6,
	                                    .fewestQueued = 3,
	                                    .direness = 2,
	                                    .direnessMax = 14,
	                                    .direnessMaxSinceMark = 9,
	                                    .direnessRises = 4,
	                                    .culls = {.hard = 1,
	                                              .soft = 2,
	                                              .underMin = 3,
	                                              .skipped = 4,
	                                              .killed = 5,
	                                              .terminated = 6,
	                                              .released = 7,
	                                              .audioClips = 8},
	                                    .published = 1};
	engine_late::publish(published);
	engine_late::periodPlayedLate();
	engine_late::periodPlayedLate();
	CHECK(engine_late::read(read));
	CHECK_EQUAL(0x1'0000'0007ull, read.renders);
	CHECK_EQUAL(5, (int)read.engineUnderruns);
	CHECK_EQUAL(6, (int)read.nearMisses);
	CHECK_EQUAL(3, (int)read.fewestQueued);
	CHECK_EQUAL(2, read.direness);
	CHECK_EQUAL(14, read.direnessMax);
	CHECK_EQUAL(9, read.direnessMaxSinceMark);
	CHECK_EQUAL(4, (int)read.direnessRises);
	CHECK_EQUAL(1, (int)read.culls.hard);
	CHECK_EQUAL(2, (int)read.culls.soft);
	CHECK_EQUAL(3, (int)read.culls.underMin);
	CHECK_EQUAL(4, (int)read.culls.skipped);
	CHECK_EQUAL(5, (int)read.culls.killed);
	CHECK_EQUAL(6, (int)read.culls.terminated);
	CHECK_EQUAL(7, (int)read.culls.released);
	CHECK_EQUAL(8, (int)read.culls.audioClips);
	CHECK_EQUAL(6, (int)read.culls.all());
	CHECK_EQUAL(18, (int)read.culls.voices());
	CHECK_EQUAL(lateBefore + 2, read.latePeriods);
	CHECK_EQUAL(1, (int)read.published);
}

// Each mark() is counted, for the firmware's thread to see.
TEST(EngineLateStore, EachMarkIsCounted) {
	uint32_t const before = engine_late::marks();
	engine_late::mark();
	engine_late::mark();
	CHECK_EQUAL(before + 2, engine_late::marks());
}
