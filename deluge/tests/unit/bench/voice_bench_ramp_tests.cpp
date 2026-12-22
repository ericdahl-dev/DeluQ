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

TEST(VoiceBenchRamp, StoppingTheCoarseRampConfirmsTheLastPass) {
	Ramp ramp({.from = 8, .step = 8});
	ramp.record(true); // 8
	ramp.record(true); // 16
	ramp.stopCoarse();
	STRCMP_EQUAL("F16 F16", runPlan(ramp, [](Probe const&, int) { return true; }).c_str());
	CHECK_EQUAL(16, ramp.edge());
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
