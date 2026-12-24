// The voice benchmark's seams (Dex hfb41yd4), fast enough for the regular suites: a step of each scenario at N = 8
// gives its row (the voices sound, the filters run where they should and only there, the calls are timed), and the
// paced null codec counts an underrun when the engine doesn't keep up, and none when it does. No card needed; the ramp
// itself is VoiceBench's (voice_bench_main.cpp).
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "host_audio.h"
#include "engine_late.h"
#include "host_audio_null.h"
#include "host_main.h"
#include "simulated_time.h"
#include "voice_bench.h"

#include "dsp/dx/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace voice_bench;

namespace {
Bench& bench() {
	static Bench* b = new Bench(); // never destroyed: the firmware never exits
	return *b;
}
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
	host_audio_null::paceByHand(true);
	Row row;
	{
		SimulatedTime const time(&host_audio_null::takePeriodByHand);
		row = bench().run(o);
	}
	host_audio_null::paceByHand(false);
	std::printf("\n%s\n", csvRow(row).c_str());
	CHECK_EQUAL(8, row.started);
	CHECK_EQUAL(0, row.culledAtStart);
	CHECK_EQUAL(0, row.culled);
	CHECK_EQUAL(0, row.direnessMax);
	CHECK(row.calls > 0);
	// The engine's own cull counts (engine_late.h, patch 0009) agree: none by any path in the step.
	CHECK(row.lateCountsRead);
	CHECK_EQUAL(0, row.cullsHard + row.cullsSoft + row.cullsUnderMin);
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

// The null codec (host_audio_null.cpp): with the main loop running, the engine keeps up with it and it counts no
// underrun; with the engine rendering nothing, it counts one for every period past what was queued. Paced by hand in
// simulated time, so what it counts is the engine's doing, not a busy machine's.
TEST_GROUP(NullCodec) {
	void setup() override {
		CHECK_TEXT(bench().why().empty(), bench().why().c_str());
		host_audio_null::paceByHand(true);
	}
	void teardown() override { host_audio_null::paceByHand(false); }
};

TEST(NullCodec, CountsNoUnderrunWhileTheEngineKeepsUp) {
	SimulatedTime time(&host_audio_null::takePeriodByHand);
	time.run(0.2);
	uint64_t const before = host_audio::underruns();
	size_t const periodsBefore = host_audio::getStats().periods;
	host_audio_null::resetHeadroom();
	time.run(0.5);
	host_audio_null::Headroom const headroom = host_audio_null::headroom();
	std::printf("\nidle: fewest queued %u, near misses %llu\n", headroom.fewestQueued,
	            (unsigned long long)headroom.nearMisses);
	CHECK(host_audio::getStats().periods - periodsBefore >= 680); // 0.5 s is 689
	CHECK_EQUAL(before, host_audio::underruns());
	CHECK(headroom.fewestQueued >= host_audio_null::kPeriodFrames);
}

TEST(NullCodec, CountsAnUnderrunWhenTheEngineStopsRendering) {
	{
		SimulatedTime time(&host_audio_null::takePeriodByHand);
		time.run(0.2);
	}
	uint64_t const before = host_audio::underruns();
	engine_late::Counts start{};
	CHECK(engine_late::read(start));
	host_audio_null::resetHeadroom();
	for (int period = 0; period < 20; period++) {
		host_audio_null::takePeriodByHand();
	}
	uint64_t const underruns = host_audio::underruns() - before;
	CHECK(underruns >= 16); // the ring holds 4 periods at most
	CHECK(underruns < 20);  // and it wasn't empty
	CHECK_EQUAL(0, host_audio_null::headroom().fewestQueued);
	// Each such period is the engine-late counters' "played late" too, as ALSA's player counts it in deluq.
	engine_late::Counts counts{};
	CHECK(engine_late::read(counts));
	CHECK_EQUAL(underruns, counts.latePeriods - start.latePeriods);
}

// Not by hand, a thread takes the periods at the card's pace: never early, however late a busy machine runs it.
TEST(NullCodec, TakesItsPeriodsAtTheCardsPace) {
	size_t const before = host_audio::getStats().periods;
	auto const started = std::chrono::steady_clock::now();
	auto const seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); };
	host_audio_null::paceByHand(false);
	host_main::run(0.2);
	while (host_audio::getStats().periods - before < 200 && seconds() < 60) { // 0.2 s is 276
		host_main::run(0.05);
	}
	host_audio_null::paceByHand(true); // stopped: the count stands still
	double const took = seconds();
	size_t const taken = host_audio::getStats().periods - before;
	double const due = took * kSampleRate / host_audio_null::kPeriodFrames;
	std::string const text = std::to_string(taken) + " periods in " + std::to_string(took) + " s, " + std::to_string(due)
	                         + " due";
	std::printf("\npaced: %s\n", text.c_str());
	CHECK_TEXT(taken >= 200, text.c_str());
	CHECK_TEXT((double)taken <= due + 1, text.c_str());
}

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	int const status = CommandLineTestRunner::RunAllTests(argc, argv);
	std::fflush(nullptr);
	std::_Exit(status); // the firmware's globals are never destroyed (deluq_main.cpp)
}
