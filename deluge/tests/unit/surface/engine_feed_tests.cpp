// The engine's levels read once and shared (engine_feed.h): the HDMI mirror's publisher and the Push's Mix page each
// get everything that came since their own last take, however their takes fall.
#include "CppUTest/TestHarness.h"
#include "engine_feed.h"
#include <deque>

using surface::EngineFeed;
using Reader = EngineFeed::Reader;

namespace {
// Sources that take: each read gives the next value queued, then zeros, as a meter that starts again from silence.
struct Takes {
	std::deque<int32_t> outputPeaks;
	std::deque<int32_t> trackPeaks; ///< Track 3's
	uint64_t underruns = 0;
	double audioSeconds = 0;
	int levelReads = 0;
	static int32_t next(std::deque<int32_t>& queue) {
		int32_t const v = queue.empty() ? 0 : queue.front();
		if (!queue.empty()) {
			queue.pop_front();
		}
		return v;
	}
	EngineFeed feed{[this] {
		                levelReads++;
		                return surface::hdmi::EngineLevels{
		                    .underruns = underruns, .outputPeak = next(outputPeaks), .audioSeconds = audioSeconds};
	                },
	                [this](surface::hdmi::DashboardData& data) {
		                data.peaks[3] = next(trackPeaks);
		                data.status.trackCount = 5;
		                data.statusRead = true;
	                }};
};
} // namespace

TEST_GROUP(EngineFeed){};

// The sources are read ten times a second, however often the feed is ticked.
TEST(EngineFeed, ReadsTheSourcesTenTimesASecond) {
	Takes takes;
	CHECK_TRUE(takes.feed.tick(0));
	CHECK_FALSE(takes.feed.tick(0.05));
	CHECK_TRUE(takes.feed.tick(0.1));
	CHECK_EQUAL(2, takes.levelReads);
}

// Each reader gets the loudest peaks since its own last take: one the other reader took first is not lost to it.
TEST(EngineFeed, EachReaderGetsEveryPeak) {
	Takes takes;
	takes.outputPeaks = {100, 700, 50};
	takes.trackPeaks = {9, 3, 0};
	takes.underruns = 4;
	takes.feed.tick(0);
	CHECK_EQUAL(100, takes.feed.take(Reader::hdmi)->outputPeak);
	takes.feed.tick(0.1);
	auto const hdmi = takes.feed.take(Reader::hdmi);
	CHECK_EQUAL(700, hdmi->outputPeak);
	CHECK_EQUAL(3, hdmi->dashboard.peaks[3]);
	takes.feed.tick(0.2);
	auto const push = takes.feed.take(Reader::push); // all three reads
	CHECK_EQUAL(700, push->outputPeak);
	CHECK_EQUAL(9, push->dashboard.peaks[3]);
	CHECK_EQUAL(4, push->underruns);
	CHECK_EQUAL(5, push->dashboard.status.trackCount);
	CHECK_TRUE(push->dashboard.statusRead);
	CHECK_TRUE(push->hasDashboard);
	CHECK_EQUAL(50, takes.feed.take(Reader::hdmi)->outputPeak);
	CHECK_FALSE(takes.feed.take(Reader::hdmi).has_value()); // nothing new since
}

// The audio load is the audio routine's time over the time between reads, added up over a reader's takes; the first
// read only starts the clock.
TEST(EngineFeed, TheAudioLoadCoversEachReadersOwnTime) {
	Takes takes;
	takes.audioSeconds = 7;
	takes.feed.tick(1.0);
	takes.audioSeconds = 7.0125;
	takes.feed.tick(1.125);
	DOUBLES_EQUAL(10, takes.feed.take(Reader::hdmi)->audioLoad(), 1e-6); // 12.5 ms of 125
	takes.audioSeconds = 7.05;
	takes.feed.tick(1.25);
	auto const push = takes.feed.take(Reader::push);
	DOUBLES_EQUAL(0.25, push->seconds, 1e-9);
	DOUBLES_EQUAL(20, push->audioLoad(), 1e-6); // 50 ms of 250
}

// With no sources: zeros, and no dashboard.
TEST(EngineFeed, WithNoSourcesNothing) {
	EngineFeed feed{{}, {}};
	feed.tick(0);
	auto const read = feed.take(Reader::push);
	CHECK_EQUAL(0, read->outputPeak);
	CHECK_FALSE(read->hasDashboard);
}
