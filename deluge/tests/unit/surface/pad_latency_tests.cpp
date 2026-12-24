// The pad latency probe (../firmware/pad_latency.h) on a clock the test moves, its three threads' calls made by hand.
#include "CppUTest/TestHarness.h"
#include "pad_latency.h"
#include <algorithm>
#include <array>
#include <string>
#include <vector>

using namespace pad_latency;

namespace {
constexpr Nanos kMs = 1'000'000;
Nanos theTime = 0;
Nanos theClock() {
	return theTime;
}

/// The engine as the probe sees it: a pump every 5 ms, and what the test says happens after each hit.
struct Bench {
	explicit Bench(unsigned hits) : probe(hits, &theClock) { theTime = 0; }
	Probe probe;
	std::array<uint8_t, 256> bytes{};

	void period(int firstLoud = -1, long queued = -1) {
		std::array<int32_t, 32 * 4> frames{};
		for (int i = 0; i < 32; i++) {
			frames[i * 4] = 1 << 20; // the song, on the left
			frames[i * 4 + 1] = firstLoud >= 0 && i >= firstLoud ? -(1 << 22) : -256; // else the engine's rounding
		}
		probe.period(frames.data(), 32, 4, queued);
	}
	void silence() {
		for (unsigned i = 0; i < Probe::kSilentPeriods; i++) {
			period();
		}
	}
	/// Pumps every 5 ms until the probe gives bytes: how many.
	size_t pump() {
		for (int i = 0; i < 1000; i++) {
			theTime += 5 * kMs;
			if (size_t const n = probe.read(bytes); n > 0) {
				return n;
			}
		}
		return 0;
	}
	/// One hit: 2 ms to the firmware, 1 to the ring, 3 to the card, heard from its 10th frame with 128 queued.
	void hit() {
		silence();
		CHECK_EQUAL(3u, pump());
		CHECK_EQUAL(0x90, bytes[0]);
		theTime += 2 * kMs;
		probe.picByte(100);
		theTime += 1 * kMs;
		CHECK(probe.lookInRing());
		probe.inRing();
		CHECK_FALSE(probe.lookInRing());
		theTime += 3 * kMs;
		period(10, 128);
	}
	void release() {
		CHECK_EQUAL(3u, pump());
		CHECK_EQUAL(0x80, bytes[0]);
		probe.picByte(252); // the next byte is a release
		probe.picByte(100);
	}
};
} // namespace

TEST_GROUP(PadLatency){};

TEST(PadLatency, AHitIsTimedAtEachStepOfItsWay) {
	Bench bench(1);
	CHECK_EQUAL(0u, bench.probe.read(bench.bytes)); // not begun
	bench.probe.begin();
	bench.hit();
	CHECK_FALSE(bench.probe.done());
	bench.release();
	CHECK(bench.probe.done());

	auto const& hits = bench.probe.result().hits;
	CHECK_EQUAL(1u, hits.size());
	Hit const& hit = hits[0];
	CHECK(hit.read - hit.arrived >= 0 && hit.read - hit.arrived < 5 * kMs); // somewhere between two pumps
	CHECK(hit.firmware - hit.read == 2 * kMs);
	CHECK(hit.rendered - hit.firmware == 1 * kMs);
	CHECK(hit.taken - hit.rendered == 3 * kMs);
	// 128 queued, 32 of them this period: 96 before it, then its own 10 silent ones
	CHECK_EQUAL(106 * 100'000 / 441, (hit.heard - hit.taken) / 100);
}

// What a port waits by, so a wait ends as a real one would when the bytes come.
TEST(PadLatency, ItSaysHowLongUntilTheNextBytes) {
	Bench bench(1);
	CHECK(bench.probe.untilBytes() == 1'000 * kMs);
	bench.probe.begin();
	bench.silence();
	bench.probe.read(bench.bytes); // sets the moment of the first hit
	Nanos const until = bench.probe.untilBytes();
	CHECK(until >= Probe::kLeastRest && until <= Probe::kLongestRest);
	theTime += until - 1;
	CHECK_EQUAL(0u, bench.probe.read(bench.bytes));
	theTime += 1;
	CHECK(bench.probe.untilBytes() == 0);
	CHECK_EQUAL(3u, bench.probe.read(bench.bytes));
	bench.probe.picByte(100);
	bench.period(0);
	CHECK(bench.probe.untilBytes() == Probe::kHeldFor); // the release's
}

TEST(PadLatency, NoMoreHitsComeOnceDone) {
	Bench bench(1);
	bench.probe.begin();
	bench.hit();
	bench.release();
	bench.silence();
	CHECK_EQUAL(0u, bench.pump());
}

TEST(PadLatency, HitsComeAtRandomMomentsBetweenThePumps) {
	Bench bench(200);
	bench.probe.begin();
	for (int i = 0; i < 200; i++) {
		bench.hit();
		bench.release();
	}
	std::array<int, 5> inEachMs{};
	for (Hit const& hit : bench.probe.result().hits) {
		inEachMs.at(size_t((hit.read - hit.arrived) / kMs))++;
	}
	for (int const n : inEachMs) {
		CHECK(n > 20 && n < 60); // 40 each, on average
	}
}

TEST(PadLatency, AHitNeverHeardIsLostAndItsPadReleased) {
	Bench bench(2);
	bench.probe.begin();
	bench.silence();
	bench.pump();
	bench.probe.picByte(100);
	Nanos const from = theTime;
	bench.release();
	CHECK(theTime - from >= 490 * kMs);
	CHECK_EQUAL(1u, bench.probe.result().lost);
	CHECK_EQUAL(0u, bench.probe.result().neverTaken);
	bench.hit();
	bench.release();
	CHECK_EQUAL(1u, bench.probe.result().hits.size());
}

TEST(PadLatency, NoHitWhileTheLastOneStillSounds) {
	Bench bench(1);
	bench.probe.begin();
	bench.period(0);
	CHECK_EQUAL(0u, bench.pump());
	CHECK(bench.probe.result().postponed > 0);
	bench.hit();
	bench.release();
	CHECK_EQUAL(1u, bench.probe.result().hits.size());
}

TEST(PadLatency, ItEndsIfTheRightChannelIsNeverSilent) {
	Bench bench(5);
	bench.probe.begin();
	for (int i = 0; i < 100'000 && !bench.probe.done(); i++) {
		bench.period(0);
		theTime += 5 * kMs;
		CHECK_EQUAL(0u, bench.probe.read(bench.bytes));
	}
	CHECK(bench.probe.done());
	CHECK(theTime < 20'000 * kMs);
	CHECK(bench.probe.result().text().find("never silent") != std::string::npos);
}

TEST(PadLatency, AHitWithSoundBeforeTheFirmwareHadItIsLeftOut) {
	Bench bench(1);
	bench.probe.begin();
	bench.silence();
	bench.pump();
	bench.period(0); // the firmware hasn't read the pad yet
	bench.probe.picByte(100);
	bench.period(0);
	bench.release();
	CHECK_EQUAL(0u, bench.probe.result().hits.size());
	CHECK_EQUAL(1u, bench.probe.result().unclean);
}

// While the SD card is being read the firmware puts a pad's byte back, and takes it again later.
TEST(PadLatency, ABytePutBackIsTimedWhenItIsTakenAgain) {
	Bench bench(1);
	bench.probe.begin();
	bench.silence();
	bench.pump();
	bench.probe.picByte(100);
	theTime += 7 * kMs;
	bench.probe.picByte(100);
	bench.period(0);
	bench.release();
	Hit const& hit = bench.probe.result().hits.at(0);
	CHECK(hit.firmware - hit.read == 7 * kMs);
	CHECK(hit.rendered == hit.taken); // the card had it before the routine ended
	CHECK(hit.heard == hit.taken);    // a card that can't say what is queued
}

TEST(PadLatency, FiguresAreTheNearestRanks) {
	std::vector<Nanos> times;
	for (int i = 1000; i >= 1; i--) {
		times.push_back(i);
	}
	Figures const f = figuresOf(times);
	DOUBLES_EQUAL(500.5, f.mean, 1e-9);
	CHECK(f.least == 1 && f.median == 500 && f.p95 == 950 && f.p99 == 990 && f.p999 == 999 && f.worst == 1000);
	CHECK(figuresOf({7}).p999 == 7);
	CHECK(figuresOf({}).worst == 0);
}

TEST(PadLatency, TheReportHasTheStepsAndAHistogram) {
	Result result;
	for (int i = 0; i < 4; i++) {
		Nanos const whole = i < 3 ? 12'400'000 : 30'800'000;
		result.hits.push_back({0, 2 * kMs, 5 * kMs, 6 * kMs, 9 * kMs, whole});
	}
	result.lost = 1;
	std::string const text = result.text();
	auto const has = [&](char const* part) { return text.find(part) != std::string::npos; };
	CHECK(has("4 hits heard, 1 lost"));
	CHECK(has("taken by the firmware           3.00    3.00    3.00"));
	CHECK(has("pad to sound                   17.00   12.40   12.40   30.80"));
	CHECK(has(" 12-13  ms      3 ####"));
	CHECK(has("...\n 30-31  ms      1 ####"));
	std::string const csv = result.csv();
	CHECK(csv.ends_with("\n0,2000.0,3000.0,1000.0,3000.0,21800.0,30800.0\n"));
	CHECK_EQUAL(5, std::count(csv.begin(), csv.end(), '\n'));
}
