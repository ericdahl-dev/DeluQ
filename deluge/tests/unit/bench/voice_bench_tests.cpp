// The voice benchmark's seams (Dex hfb41yd4), fast enough for the regular suites: a step of each scenario at N = 8
// gives its row (the voices sound, the filters run where they should and only there, the calls are timed), with a late
// period when the engine doesn't keep up, and none when it does. No card needed; the ramp
// itself is VoiceBench's (voice_bench_main.cpp).
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "card_by_hand.h"
#include "host_realtime.h"
#include "null_card.h"
#include "simulated_time.h"
#include "voice_bench.h"

#include "dsp/dx/engine.h"
#include "processing/engines/audio_engine.h"
#include "processing/engines/voice_culling.h"
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <numeric>
#include <sched.h>
#include <string>
#include <utility>
#include <vector>

using namespace voice_bench;

namespace {
host_audio::NullCard nullCard;
Bench& bench() {
	static Bench* b = new Bench(nullCard); // never destroyed: the firmware never exits
	return *b;
}
/// While one exists, the bench plays to a card the test takes the periods of, and not to the null card.
struct ByHand {
	struct Off {
		Off() { host_audio::stop(); }
		~Off() { CHECK(host_audio::startOn(nullCard)); }
	} off;
	CardByHand card;
};
StepOptions smoke(Scenario scenario) {
	StepOptions o;
	o.scenario = scenario;
	o.voices = 8;
	// Lifted: with the limits as is, the burst of 8 note-ons raises the engine's direness for a moment, and on a busy
	// host (CI, a shared PC) it culls a voice down to its minimum of 7. The smoke checks the bench, not the engine's
	// margin.
	o.limits = Limits::Lifted;
	o.settleSeconds = 1;
	o.measureSeconds = 0.4;
	return o;
}
Row smokeRow(Scenario scenario) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	Row const row = bench().run(smoke(scenario));
	std::printf("\n%s\n", csvRow(row).c_str());
	CHECK_EQUAL(8, row.started);
	CHECK_EQUAL(0, row.culled);
	CHECK(row.calls > 0);
	CHECK(row.rendering > 0);
	CHECK(row.worstUs > 0);
	CHECK(row.peak > 0); // the codec got something louder than silence
	CHECK_EQUAL(8, row.onEngine); // every one of them sounding from what the scenario is about
	return row;
}
} // namespace

TEST_GROUP(VoiceBenchSmoke){};

// Renders by length, over a step on a card that takes its periods on time. Upstream's rule on room that comes 32 frames
// at a time renders 60, then the 4 left over; with whole periods (engine patch 0025) every render is of 64, half as many
// for the same sound. Each run is judged by itself: how much simulated time a step takes in depends on the machine's
// speed, so the two runs' counts can't be compared. Either way no voice is let go of, the engine isn't in dire straits
// and no period is late.
TEST(VoiceBenchSmoke, WithWholePeriodsNoRenderIsOfTheFewFramesLeftOver) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	struct PeriodAside {
		uint32_t const was = AudioEngine::codecPeriod;
		~PeriodAside() { AudioEngine::codecPeriod = was; }
	} const aside;
	CHECK_EQUAL(32, aside.was); // whole periods, unless DELUQ_WHOLE_PERIODS=0
	using Lengths = decltype(AudioEngine::renderLengths);
	struct Renders {
		Lengths byLength;
		double meanFrames;
	};
	auto const rendersWith = [](uint32_t codecPeriod) {
		AudioEngine::codecPeriod = codecPeriod;
		Lengths const before = AudioEngine::renderLengths;
		uint32_t const framesBefore = AudioEngine::audioSampleTimer;
		StepOptions o = smoke(Scenario::Raw);
		o.limits = Limits::AsIs;
		Row row;
		{
			ByHand byHand;
			SimulatedTime const time([&byHand] { byHand.card.takePeriod(); });
			row = bench().run(o);
		}
		CHECK_EQUAL(8, row.started);
		CHECK_EQUAL(0, row.culled);
		CHECK_EQUAL(0, row.latePeriods);
		CHECK_EQUAL(0, row.direnessMax);
		Lengths renders = AudioEngine::renderLengths;
		std::printf("\ncodec period %u, fewest queued %u, renders by length:", (unsigned)codecPeriod, (unsigned)row.engineMinQueued);
		for (size_t i = 0; i < renders.size(); i++) {
			renders[i] -= before[i];
			std::printf(" %u", (unsigned)renders[i]);
		}
		uint32_t const count = std::accumulate(renders.begin(), renders.end(), 0u);
		CHECK(count > 0);
		double const mean = static_cast<double>(AudioEngine::audioSampleTimer - framesBefore) / count;
		std::printf(", %.1f frames each\n", mean);
		return Renders{renders, mean};
	};
	auto const all = [](Lengths const& renders) { return std::accumulate(renders.begin(), renders.end(), 0u); };
	auto const [upstreams, upstreamsMean] = rendersWith(0);
	CHECK(upstreams[0] > all(upstreams) * 2 / 5); // of 4
	CHECK(upstreams[3] > all(upstreams) * 2 / 5); // of 60
	DOUBLES_EQUAL(32, upstreamsMean, 2);
	auto const [whole, wholeMean] = rendersWith(32);
	CHECK(whole[4] > all(whole) * 9 / 10); // of 64
	DOUBLES_EQUAL(64, wholeMean, 2);
}

// Six notes at once: the engine starts four in the first render and the other two in the next, whichever render they
// sound from.
TEST(VoiceBenchSmoke, AChordsStartIsTimedRenderByRender) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	for (bool const atOnce : {false, true}) {
		auto const cost = bench().noteOnCost(Scenario::Raw, 6, 32, atOnce, 3);
		CHECK_TEXT(cost.note.empty(), cost.note.c_str());
		CHECK_EQUAL(6, cost.held);
		CHECK_EQUAL(4, cost.started[0]);
		CHECK_EQUAL(6, cost.started[1]);
		CHECK(cost.medianUs[0] > 0);
		CHECK(cost.steadyUs > 0);
		DOUBLES_EQUAL(1e6 * 32 / 44100, cost.budgetUs, 0.01);
	}
}

TEST(VoiceBenchSmoke, RawSynthVoicesSoundWithBothFiltersOff) {
	Row const row = smokeRow(Scenario::Raw);
	CHECK_EQUAL(0, row.lpfOn);
	CHECK_EQUAL(0, row.hpfOn);
}

TEST(VoiceBenchSmoke, FilteredSynthVoicesRunBothFilters) {
	Row const row = smokeRow(Scenario::Filtered);
	CHECK_EQUAL(8, row.lpfOn);
	CHECK_EQUAL(8, row.hpfOn);
}

// Each of the filters' own scenarios runs that filter and no other, and is there by its name.
TEST(VoiceBenchSmoke, EachFilterRunsByItself) {
	std::vector<std::string> names;
	for (Scenario const scenario : filterScenarios()) {
		std::string const name = nameOf(scenario);
		names.push_back(name);
		CHECK_TEXT(scenarioNamed(name) == scenario, name.c_str());
		Row const row = smokeRow(scenario);
		CHECK_EQUAL_TEXT(name.starts_with("lp") || name == "svf" ? 8 : 0, row.lpfOn, name.c_str());
		CHECK_EQUAL_TEXT(name.starts_with("hp") ? 8 : 0, row.hpfOn, name.c_str());
	}
	CHECK(names
	      == (std::vector<std::string>{"raw", "lp12", "lp24", "lp24-res", "lpdrive", "lpdrive-res", "svf", "hp",
	                                   "hp-res"}));
}

// Every change of filter reaches every held voice, in the first render after it.
TEST(VoiceBenchSmoke, AChangeOfFilterIsTimedInHeldNotes) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	CHECK(filterSwitches().size() >= 10);
	for (FilterSwitch const& change : filterSwitches()) {
		for (size_t const block : {1, 16, 128}) {
			auto const cost = bench().switchCost(change, 4, block, 2);
			CHECK_TEXT(cost.note.empty(), cost.note.c_str());
			CHECK_EQUAL_TEXT(4, cost.running, change.name);
			CHECK(cost.firstUs > 0);
			CHECK(cost.steadyUs > 0);
			DOUBLES_EQUAL(1e6 * block / 44100, cost.budgetUs, 0.01);
		}
	}
}

// A render may be as short as a frame, as one that a tick cuts off is.
TEST(VoiceBenchSmoke, OfflineTimesARenderOfOneFrame) {
	StepOptions o = smoke(Scenario::Lp24);
	o.mode = Mode::Offline;
	o.block = 1;
	o.measureSeconds = 0.01;
	Row const row = bench().run(o);
	DOUBLES_EQUAL(1e6 / 44100, row.budgetUs, 0.01);
	CHECK_EQUAL(441, row.calls);
}

TEST(VoiceBenchSmoke, FmSynthVoicesSoundWithTheFiltersOff) {
	Row const row = smokeRow(Scenario::Fm);
	CHECK_EQUAL(0, row.lpfOn);
	CHECK_EQUAL(0, row.hpfOn);
}

TEST(VoiceBenchSmoke, Dx7ModernVoicesSoundWithTheFiltersOff) {
	Row const row = smokeRow(Scenario::Dx7Modern);
	CHECK_EQUAL(0, row.lpfOn);
	CHECK_EQUAL(0, row.hpfOn);
}

TEST(VoiceBenchSmoke, Dx7MkiVoicesSoundWithTheFiltersOff) {
	Row const row = smokeRow(Scenario::Dx7Mki);
	CHECK_EQUAL(0, row.lpfOn);
	CHECK_EQUAL(0, row.hpfOn);
}

TEST(VoiceBenchSmoke, WavetableVoicesSoundWithTheFiltersOff) {
	Row const row = smokeRow(Scenario::Wavetable);
	CHECK_EQUAL(0, row.lpfOn);
	CHECK_EQUAL(0, row.hpfOn);
}

// Past the target (56) and past one synth's 48 notes, offline: every voice a scenario claims is there, on its engine.
// No timing in it, so it holds on any machine.
TEST(VoiceBenchSmoke, SixtyFourVoicesAreSixtyFourVoicesOnTheScenariosEngine) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	for (Scenario const scenario : {Scenario::Dx7Modern, Scenario::Dx7Mki, Scenario::Wavetable}) {
		StepOptions o = smoke(scenario);
		o.mode = Mode::Offline;
		o.voices = 64;
		o.measureSeconds = 0.1;
		Row const row = bench().run(o);
		CHECK_EQUAL_TEXT(64, row.started, nameOf(scenario));
		CHECK_EQUAL_TEXT(64, row.heldMin, nameOf(scenario));
		CHECK_EQUAL_TEXT(64, row.onEngine, nameOf(scenario));
	}
}

// The benchmark's DX7 patch (dx7Patch()), rendered by the DX7 engine alone, one voice.
TEST_GROUP(VoiceBenchDx7Patch) {
	static constexpr int kBlock = 128;
	void setup() override {
		CHECK_TEXT(bench().why().empty(), bench().why().c_str());
		CHECK(getDxEngine() != nullptr); // made on first use, and a DxPatch needs it
	}

	/// Middle C held for this many blocks, its last 64 blocks' samples.
	static std::vector<double> play(DxPatch & patch, int blocks) {
		alignas(64) int32_t buffer[DX_MAX_N];
		auto voice = std::make_unique<DxVoice>();
		voice->init(patch, 60, 100);
		std::vector<double> heard;
		for (int k = 0; k < blocks; k++) {
			std::fill(std::begin(buffer), std::end(buffer), 0);
			DxVoiceCtrl const ctrl{};
			// The pitch voice.cpp gives a voice: its phase increment as a logarithm.
			double const increment = 261.6256 / 44100 * 4294967296.0;
			patch.computeLfo(kBlock);
			CHECK(voice->compute(buffer, kBlock, (int)(std::log2(increment) * (1 << 24)) - 278023814, &patch, &ctrl));
			if (k >= blocks - 64) {
				heard.insert(heard.end(), buffer, buffer + kBlock);
			}
		}
		return heard;
	}
	static double rms(std::vector<double> const& a) {
		double sum = 0;
		for (double const x : a) {
			sum += x * x;
		}
		return std::sqrt(sum / (double)a.size());
	}
	static double difference(std::vector<double> a, std::vector<double> const& b) {
		for (size_t i = 0; i < a.size(); i++) {
			a[i] -= b[i];
		}
		return rms(a);
	}
	static void load(DxPatch & patch, int engineMode) {
		auto const bytes = dx7Patch();
		std::copy(bytes.begin(), bytes.end(), patch.params);
		patch.setEngineMode(engineMode);
	}
};

// Each operator switched off changes the sound by a good part of it (over a tenth, -20 dB), and so does the feedback:
// all six are heard, in both engines.
TEST(VoiceBenchDx7Patch, EveryOperatorAndTheFeedbackAreHeard) {
	for (int const mode : {1, 2}) {
		DxPatch patch;
		load(patch, mode);
		auto const whole = play(patch, 80);
		CHECK(rms(whole) > 0);
		for (int op = 0; op < 6; op++) {
			patch.setOpSwitch(op, false);
			double const lost = difference(play(patch, 80), whole) / rms(whole);
			patch.setOpSwitch(op, true);
			std::printf("\nmode %d, without operator %d: %.2f", mode, 6 - op, lost);
			CHECK(lost > 0.1);
		}
		patch.params[135] = 0;
		double const lost = difference(play(patch, 80), whole) / rms(whole);
		std::printf("\nmode %d, without feedback: %.2f\n", mode, lost);
		CHECK(lost > 0.1);
	}
}

// It holds its level: a second in, and ten seconds in.
TEST(VoiceBenchDx7Patch, ItSustainsWhileHeld) {
	for (int const mode : {1, 2}) {
		DxPatch patch;
		load(patch, mode);
		double const early = rms(play(patch, 345));
		double const late = rms(play(patch, 3445));
		DOUBLES_EQUAL(1, late / early, 0.05);
	}
}

// The engine a mode names is the one that renders: Modern (1) and MkI (2) sound different, and Auto (0) keeps Modern
// for this algorithm, feedback and all (it changes to MkI for algorithms 4 and 6 only).
TEST(VoiceBenchDx7Patch, ModernAndMkiAreDifferentEngines) {
	DxPatch patch;
	load(patch, 1);
	POINTERS_EQUAL(&dxEngine->engineModern, patch.core);
	CHECK(dxEngine->engineModern.neon);
	auto const modern = play(patch, 80);
	load(patch, 2);
	POINTERS_EQUAL(&dxEngine->engineMkI, patch.core);
	auto const mki = play(patch, 80);
	// The same patch and nearly the same sound, but not the same numbers: MkI's sine comes from the DX7's own coarse
	// logarithm tables.
	double const apart = difference(modern, mki) / rms(modern);
	std::printf("\nModern and MkI differ by %.5f of the sound\n", apart);
	CHECK(apart > 1e-5);
	CHECK(apart < 0.1);
	load(patch, 0);
	POINTERS_EQUAL(&dxEngine->engineModern, patch.core);
	DOUBLES_EQUAL(0, difference(modern, play(patch, 80)), 0);
}

// Limits as is: 8 voices at a few percent load are all held, through the warm-up and the measuring. Before the idle fix
// (469ya8a6, engine patch 0006) the hosted engine culled to MIN_VOICES (7) here. In simulated time: in real time a busy
// machine that wakes the engine late empties the ring, and the engine culls as it should. (In simulated time that fix
// undone shows as half the renders, not as a cull: HeadlessIdleRing's eight held voices, idle_tests.cpp, checks those.)
TEST(VoiceBenchSmoke, AsIsHoldsEightVoices) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	StepOptions o = smoke(Scenario::Raw);
	o.limits = Limits::AsIs;
	Row row;
	{
		ByHand byHand;
		SimulatedTime const time([&byHand] { byHand.card.takePeriod(); });
		row = bench().run(o);
	}
	std::printf("\n%s\n", csvRow(row).c_str());
	CHECK_EQUAL(8, row.started);
	CHECK_EQUAL(0, row.culledAtStart);
	CHECK_EQUAL(0, row.culled);
	CHECK_EQUAL(0, row.direnessMax);
	CHECK(row.calls > 0);
	// The engine's own cull counts (engine_late.h, patch 0009) agree: none by any path in the step.
	CHECK(row.lateCountsRead);
	CHECK_EQUAL(0, row.cullsHard + row.cullsSoft + row.cullsUnderMin);
	CHECK_EQUAL(0, row.latePeriods);
	CHECK(passed(row));
}

TEST(VoiceBenchSmoke, OfflineBlocksAreTimedAgainstTheirBlock) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	StepOptions o = smoke(Scenario::Raw);
	o.mode = Mode::Offline;
	o.block = 32;
	Row const row = bench().run(o);
	std::printf("\n%s\n", csvRow(row).c_str());
	CHECK_EQUAL(8, row.started);
	DOUBLES_EQUAL(1e6 * 32 / 44100, row.budgetUs, 0.1);
	CHECK(row.calls >= 500); // 0.4 s of 32-frame blocks is 551
}

// A step on a card that every hundred periods takes six more at once, more than the ring holds: some of them the engine
// can't have rendered. In simulated time, so it is the same on any machine.
namespace {
Row stepOnAHurriedCard() {
	StepOptions o = smoke(Scenario::Raw);
	ByHand byHand;
	int period = 0;
	SimulatedTime const time([&] {
		byHand.card.takePeriod();
		if (++period % 100 == 0) {
			for (int more = 0; more < 6; more++) {
				byHand.card.takePeriod();
			}
		}
	});
	Row const row = bench().run(o);
	std::printf("\n%s\n", csvRow(row).c_str());
	return row;
}
} // namespace

// What the engine hasn't rendered by the time the card takes it is a late period, counted by the Codec ring as deluq
// counts it, and a step with one doesn't pass.
TEST(VoiceBenchSmoke, AStepWithLatePeriodsDoesntPass) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	Row const row = stepOnAHurriedCard();
	CHECK(row.valid);
	CHECK(row.latePeriods > 0);
	CHECK_FALSE(passed(row));
}

// The firmware's thread stays real-time through a step, between the main loop's slices too, as deluq's does while it plays.
// (Where real-time isn't permitted it never is, and there is nothing to check.)
TEST(VoiceBenchSmoke, TheFirmwaresThreadIsRealtimeBetweenTheSlicesToo) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	Row const row = bench().run(smoke(Scenario::Raw));
	if (!host_realtime::stats().realtime) {
		std::printf("\nskipped: no real-time rights here\n");
		return;
	}
	CHECK_EQUAL(0, row.ordinarySlices);
	CHECK_EQUAL(SCHED_OTHER, sched_getscheduler(0) & ~SCHED_RESET_ON_FORK); // and ordinary again after it
}

// Limits lifted: each time the engine looks for the codec's place, as it does at the start of every render, its culling is
// off, from the first such look to the last. Not in the moment before the step and the one after it, which the bench runs
// for a fixed time, while the step's own is by the clock on the wall: so what part of the looks they are depends on how busy
// the machine is, and isn't asked. As is, and once a lifted step is over, looking changes nothing. (That a flag set there
// stops the culls is the firmware's own: AudioEngine::cullVoices().)
TEST(VoiceBenchSmoke, LiftedLimitsTurnCullingOffAtEveryRendersStart) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	/// Whether culling was off, a look at a time
	auto const looksOf = [](Limits limits) {
		StepOptions o = smoke(Scenario::Raw);
		o.limits = limits;
		ByHand byHand;
		std::vector<bool> off;
		{
			SimulatedTime const time([&] {
				byHand.card.takePeriod();
				bool const before = std::exchange(AudioEngine::bypassCulling, false);
				getTxBufferCurrentPlace();
				off.push_back(AudioEngine::bypassCulling);
				AudioEngine::bypassCulling = before;
			});
			bench().run(o);
		}
		return off;
	};
	std::vector<bool> const lifted = looksOf(Limits::Lifted);
	auto const first = std::ranges::find(lifted, true);
	auto const last = std::find(lifted.rbegin(), lifted.rend(), true).base();
	CHECK(last - first > 100); // the step's shortest, a tenth of a second to settle and one to measure, is some 270
	CHECK(std::all_of(first, last, [](bool off) { return off; }));
	CHECK(last != lifted.end()); // and on again once it is over
	std::vector<bool> const asIs = looksOf(Limits::AsIs);
	CHECK(asIs.size() > 100);
	CHECK(std::ranges::find(asIs, true) == asIs.end());
}

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	int const status = CommandLineTestRunner::RunAllTests(argc, argv);
	std::fflush(nullptr);
	std::_Exit(status); // the firmware's globals are never destroyed (deluq_main.cpp)
}
