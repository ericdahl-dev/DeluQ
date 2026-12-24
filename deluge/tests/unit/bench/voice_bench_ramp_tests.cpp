// The voice benchmark's ramp plan and offline fit (voice_bench.h): which N a ramp runs, given each step's pass or fail,
// and what the offline cost curve predicts. No engine: the pass or fail comes from an oracle here.
#include "CppUTest/TestHarness.h"
#include "voice_bench.h"
#include <functional>
#include <string>

using namespace voice_bench;

namespace {
// Runs the plan to its end against the oracle; the probes as "C8 C16 B36 F36 ...": C coarse, B bisect, F confirm.
std::string runPlan(Ramp& ramp, std::function<bool(Probe const&, int attempt)> const& oracle) {
	std::string seen;
	int last = -1, attempt = 0;
	for (int guard = 0; guard < 200; guard++) {
		auto probe = ramp.next();
		if (!probe) {
			break;
		}
		attempt = (probe->voices == last) ? attempt + 1 : 0;
		last = probe->voices;
		char const letter = probe->phase == Phase::Coarse ? 'C' : probe->phase == Phase::Bisect ? 'B' : 'F';
		seen += (seen.empty() ? "" : " ") + std::string(1, letter) + std::to_string(probe->voices);
		ramp.record(oracle(*probe, attempt));
	}
	return seen;
}
} // namespace

TEST_GROUP(VoiceBenchRamp){};

TEST(VoiceBenchRamp, AllPassingRunsUpToTheTopThenConfirmsIt) {
	Ramp ramp({.from = 8, .step = 8, .to = 32});
	STRCMP_EQUAL("C8 C16 C24 C32 F32 F32", runPlan(ramp, [](Probe const&, int) { return true; }).c_str());
	CHECK_EQUAL(32, ramp.edge());
	CHECK(ramp.confirmed());
}

TEST(VoiceBenchRamp, AFailureIsRetriedThenTheGapIsHalvedToTheResolution) {
	Ramp ramp({.from = 8, .step = 8});
	STRCMP_EQUAL("C8 C16 C24 C32 C40 C40 B36 B38 B38 F36 F36",
	             runPlan(ramp, [](Probe const& p, int) { return p.voices <= 37; }).c_str());
	CHECK_EQUAL(36, ramp.edge());
	CHECK_EQUAL(38, ramp.firstBad());
}

TEST(VoiceBenchRamp, OneFailureInThreeStillPasses) {
	Ramp ramp({.from = 8, .step = 8, .to = 24, .bisect = false, .confirmRuns = 0});
	STRCMP_EQUAL("C8 C16 C16 C16 C24",
	             runPlan(ramp, [](Probe const& p, int attempt) { return !(p.voices == 16 && attempt == 0); }).c_str());
	CHECK_EQUAL(24, ramp.edge());
}

TEST(VoiceBenchRamp, AnEdgeThatDoesntConfirmMovesDown) {
	Ramp ramp({.from = 8, .step = 8, .to = 24});
	STRCMP_EQUAL("C8 C16 C24 F24 F24 F22 F22",
	             runPlan(ramp, [](Probe const& p, int) { return p.phase != Phase::Confirm || p.voices <= 22; }).c_str());
	CHECK_EQUAL(22, ramp.edge());
	CHECK(ramp.confirmed());
}

// Each further N whose long runs fail drops twice as far as the one before: a ramp whose long runs fail well under its
// short ones ends in a few, not in one every two voices.
TEST(VoiceBenchRamp, AnEdgeThatGoesOnFailingMovesDownFasterEachTime) {
	Ramp ramp({.from = 8, .step = 8, .to = 40});
	STRCMP_EQUAL("C8 C16 C24 C32 C40 F40 F40 F38 F38 F34 F34 F26 F26 F10 F10",
	             runPlan(ramp, [](Probe const& p, int) { return p.phase != Phase::Confirm || p.voices <= 20; }).c_str());
	CHECK_EQUAL(10, ramp.edge());
	CHECK_EQUAL(26, ramp.firstBad());
	CHECK(ramp.confirmed());
}

TEST(VoiceBenchRamp, StoppingTheCoarseRampConfirmsTheLastPass) {
	Ramp ramp({.from = 8, .step = 8});
	ramp.record(true); // 8
	ramp.record(true); // 16
	ramp.stopCoarse();
	STRCMP_EQUAL("F16 F16", runPlan(ramp, [](Probe const&, int) { return true; }).c_str());
	CHECK_EQUAL(16, ramp.edge());
}

// A cap that passes while a failed N waits to be run again doesn't end the ramp there: the retry decides, so a ramp is
// never told as one where nothing failed when something did.
TEST(VoiceBenchRamp, TheCapWaitsForAFailedStepsRetry) {
	Ramp ramp({.from = 8, .step = 8, .bisect = false, .confirmRuns = 0});
	ramp.record(true);  // 8
	ramp.record(false); // 16, once
	ramp.stopCoarse();
	CHECK_EQUAL(16, ramp.next()->voices);
	ramp.record(false); // 16, twice: it failed
	CHECK_FALSE(ramp.next().has_value());
	CHECK_EQUAL(16, ramp.firstBad());
}

// How a ramp ended, in words: a limit found, or only a floor (nothing failed) and what stopped it.
TEST(VoiceBenchRamp, AFailureIsToldAsALimit) {
	Ramp ramp({.from = 8, .step = 8});
	runPlan(ramp, [](Probe const& p, int) { return p.voices <= 37; });
	STRCMP_EQUAL("a limit: 36 held, 38 failed", ramp.ending().c_str());
}

TEST(VoiceBenchRamp, AFailureAtTheFirstStepIsToldAsALimitOfNothing) {
	Ramp ramp({.from = 8, .step = 8, .bisect = false});
	runPlan(ramp, [](Probe const&, int) { return false; });
	STRCMP_EQUAL("a limit: nothing held, 8 failed", ramp.ending().c_str());
}

TEST(VoiceBenchRamp, ATimeCapIsToldAsAFloor) {
	Ramp ramp({.from = 8, .step = 8, .confirmRuns = 0});
	ramp.record(true);
	ramp.stopCoarse();
	STRCMP_EQUAL("only a floor: 8 held and nothing failed before the time cap", ramp.ending().c_str());
}

TEST(VoiceBenchRamp, TheTopIsToldAsAFloor) {
	Ramp ramp({.from = 8, .step = 8, .to = 16});
	runPlan(ramp, [](Probe const&, int) { return true; });
	STRCMP_EQUAL("only a floor: 16 held and nothing failed up to the ramp's top", ramp.ending().c_str());
}

TEST(VoiceBenchRamp, ARampStoppedHalfwayIsToldAsUnfinished) {
	Ramp ramp({.from = 8, .step = 8, .to = 16});
	ramp.record(true);
	STRCMP_EQUAL("not finished: 8 held so far", ramp.ending().c_str());
}

TEST_GROUP(VoiceBenchFit){};

TEST(VoiceBenchFit, AStraightLineThroughTheCostsPredictsTheVoicesThatFillTheBudget) {
	CostFit const fit = fitCost({{8, 100}, {16, 180}, {32, 340}}, 725.6);
	DOUBLES_EQUAL(10, fit.slopeUs, 1e-9);
	DOUBLES_EQUAL(20, fit.interceptUs, 1e-9);
	CHECK_EQUAL(70, fit.predictedMax);
}

TEST(VoiceBenchFit, OnePointPredictsNothing) {
	CHECK_EQUAL(0, fitCost({{8, 100}}, 725.6).predictedMax);
}

// Whether a step held its N (voice_bench.h, passed()): the definitions the sustained N and the lifted ceiling rest on.
TEST_GROUP(VoiceBenchPassed){};

namespace {
Row clean(Limits limits) {
	Row row;
	row.options.voices = 40;
	row.options.limits = limits;
	row.started = 40;
	row.heldMin = 40;
	row.heldAtEnd = 40;
	return row;
}
} // namespace

TEST(VoiceBenchPassed, AStepWithAllVoicesAndNoUnderrunPasses) {
	CHECK(passed(clean(Limits::AsIs)));
	CHECK(passed(clean(Limits::Lifted)));
}

TEST(VoiceBenchPassed, AsIsFailsOnACullInTheWarmUpOrTheMeasuring) {
	Row atStart = clean(Limits::AsIs);
	atStart.started = 39;
	atStart.culledAtStart = 1;
	CHECK_FALSE(passed(atStart));
	Row measuring = clean(Limits::AsIs);
	measuring.culled = 1;
	CHECK_FALSE(passed(measuring));
}

TEST(VoiceBenchPassed, AnyHostUnderrunFails) {
	Row asIs = clean(Limits::AsIs);
	asIs.codecUnderruns = 1;
	CHECK_FALSE(passed(asIs));
	Row lifted = clean(Limits::Lifted);
	lifted.codecUnderruns = 1;
	CHECK_FALSE(passed(lifted));
}

// Near misses happen idle on the host (the audio routine runs every 64 samples, engine patch 0006), so they don't
// decide a step: they are reported beside their idle baseline. Lifted, culls don't decide it either.
TEST(VoiceBenchPassed, NearMissesDontFailAStep) {
	Row lifted = clean(Limits::Lifted);
	lifted.hostNearMisses = 40;
	CHECK(passed(lifted));
	Row asIs = clean(Limits::AsIs);
	asIs.hostNearMisses = 40;
	CHECK(passed(asIs));
}

TEST(VoiceBenchPassed, LiftedFailsWhenNotAllVoicesStarted) {
	Row lifted = clean(Limits::Lifted);
	lifted.started = 39;
	lifted.culledAtStart = 1;
	CHECK_FALSE(passed(lifted));
}

TEST(VoiceBenchPassed, AnInvalidStepDoesntPass) {
	Row row = clean(Limits::AsIs);
	row.valid = false;
	CHECK_FALSE(passed(row));
}

// The time a ramp takes at most (no retries), as VoiceBench and bench-run.sh print it before they start.
TEST_GROUP(VoiceBenchEstimate){};

TEST(VoiceBenchEstimate, ARampsTimeIsItsStepsBisectingAndConfirming) {
	// 4 coarse steps (8 to 32) of 2.5 + 10 + 0.3 s; 2 halvings (8 down to 2); 2 confirms of 2.5 + 60 + 0.3 s; 1.5 s to
	// start: 51.2 + 25.6 + 125.6 + 1.5.
	RampTiming const t{.settleSeconds = 2.5, .stepSeconds = 10, .confirmSeconds = 60};
	DOUBLES_EQUAL(203.9, estimateRampSeconds({.from = 8, .step = 8, .to = 32}, t), 1e-9);
}

TEST(VoiceBenchEstimate, AnOpenRampIsBoundByItsTimeCap) {
	// The cap, plus the step running when it passes: 120 + 12.8; no halving or confirming; 1.5 s to start.
	RampTiming const t{.settleSeconds = 2.5, .stepSeconds = 10, .timeCapSeconds = 120};
	DOUBLES_EQUAL(134.3, estimateRampSeconds({.from = 8, .step = 8, .bisect = false, .confirmRuns = 0}, t), 1e-9);
}

TEST(VoiceBenchEstimate, AnOfflineCurveIsItsPointsTimesItsBlocks) {
	// 4 points x 2 blocks of 2.5 + 2 + 0.3 s, and 1.5 s to start.
	DOUBLES_EQUAL(39.9, estimateOfflineSeconds(4, 2, 2.5, 2), 1e-9);
}
