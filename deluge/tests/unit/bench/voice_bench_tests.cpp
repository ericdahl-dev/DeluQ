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
#include "voice_bench.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>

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
	return row;
}
} // namespace

TEST_GROUP(VoiceBenchSmoke){};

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

// Limits as is: 8 voices at a few percent load are all held, through the warm-up and the measuring. Before the idle fix
// (469ya8a6, engine patch 0006) the hosted engine culled to MIN_VOICES (7) here.
TEST(VoiceBenchSmoke, AsIsHoldsEightVoices) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	StepOptions o = smoke(Scenario::Raw);
	o.limits = Limits::AsIs;
	Row const row = bench().run(o);
	std::printf("\n%s\n", csvRow(row).c_str());
	CHECK_EQUAL(8, row.started);
	CHECK_EQUAL(0, row.culledAtStart);
	CHECK_EQUAL(0, row.culled);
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

// The paced null codec (host_audio_null.cpp): with the main loop running, the engine keeps up with a few voices, and
// the codec counts no underrun; with the firmware's thread held off for 30 ms (the engine renders nothing), it does.
TEST_GROUP(NullCodec){};

// What the codec had counted at the end of the last audio routine call, taken on the firmware's thread after each call:
// once host_main::run() returns nothing renders, but the codec's thread goes on taking periods, so a read after the run
// would see the ring drain (under qemu, where a printf can take a period or more, it did).
struct AtLastCall {
	uint64_t underruns = 0;
	host_audio_null::Headroom headroom{};
};
AtLastCall atLastCall{};
host_main::AudioRoutineHooks benchHooks{}; // the benchmark's, which takeAtLastCall() goes on calling
void takeAtLastCall(double tookSeconds) {
	if (benchHooks.after != nullptr) {
		benchHooks.after(tookSeconds);
	}
	atLastCall = {.underruns = host_audio::underruns(), .headroom = host_audio_null::headroom()};
}

TEST(NullCodec, CountsNoUnderrunWhileTheEngineKeepsUp) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	host_main::run(0.2);
	uint64_t const before = host_audio::underruns();
	host_audio_null::resetHeadroom();
	benchHooks = host_main::audioRoutineHooks();
	host_main::setAudioRoutineHooks(benchHooks.before, &takeAtLastCall);
	host_main::run(0.5);
	host_main::setAudioRoutineHooks(benchHooks.before, benchHooks.after);
	// Long enough after the run for the codec to drain the ring (128 frames, 2.9 ms): the figures are the run's.
	timespec const drain{.tv_sec = 0, .tv_nsec = 5'000'000};
	nanosleep(&drain, nullptr);
	CHECK_EQUAL(before, atLastCall.underruns);
	std::printf("\nidle: fewest queued %u, near misses %llu\n", atLastCall.headroom.fewestQueued,
	            (unsigned long long)atLastCall.headroom.nearMisses);
	CHECK(atLastCall.headroom.fewestQueued >= host_audio_null::kPeriodFrames);
}

TEST(NullCodec, CountsAnUnderrunWhenTheEngineStopsRendering) {
	CHECK_TEXT(bench().why().empty(), bench().why().c_str());
	host_main::run(0.2);
	uint64_t const before = host_audio::underruns();
	engine_late::Counts start{};
	engine_late::read(start);
	timespec const stall{.tv_sec = 0, .tv_nsec = 30'000'000}; // 1323 frames: the ring is 128
	host_audio_null::resetHeadroom();
	nanosleep(&stall, nullptr);
	CHECK(host_audio::underruns() > before);
	CHECK_EQUAL(0, host_audio_null::headroom().fewestQueued);
	// Each such period is the engine-late counters' "played late" too, as ALSA's player counts it in deluq.
	engine_late::Counts counts{};
	CHECK(engine_late::read(counts));
	CHECK(counts.latePeriods - start.latePeriods >= host_audio::underruns() - before);
	host_main::run(0.1);
}

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	int const status = CommandLineTestRunner::RunAllTests(argc, argv);
	std::fflush(nullptr);
	std::_Exit(status); // the firmware's globals are never destroyed (deluq_main.cpp)
}
