// What a test finds of the engine's limit on the voices it starts (AudioEngine::wouldRefuseVoiceStart()), whatever the
// ones before it left behind and however busy the machine is. The engine starts a voice only while it reckons it has the
// time: from what recent starts and renders took, and from what is still queued for the codec. On the Deluge, and with a
// card playing, a note that has to wait starts with the next render. In a test that renders by itself no next render
// comes, so it stays silent, and so do those after it: eight tests in one run (Dex 93rbypno).
#include "CppUTest/TestHarness.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "boot_once.h"
#include "instruments.h"
#include "known_start.h"
#include "processing/engines/audio_engine.h"
#include "simulated_time.h"
#include <array>
#include <cstdint>
#include <memory>

extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace {
/// The instrument tests' synth in a song of its own, with the booted song set aside: rendered by nobody.
struct SilentSynth {
	Song* booted = (bootOnce(), AudioEngine::audioRoutineLocked = true, currentSong);
	std::unique_ptr<Instruments> world = std::make_unique<Instruments>();
	ModelStackWithThreeMainThings* stack = nullptr;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};

	SilentSynth() {
		world->synth->sources[0].setOscType(OscType::SINE);
		world->synth->sources[1].setOscType(OscType::SINE);
		stack = setupModelStackWithSong(memory.data(), currentSong)
		            ->addTimelineCounter(world->synth_clip)
		            ->addOtherTwoThingsButNoNoteRow(world->synth, &world->synth_clip->paramManager);
	}
	~SilentSynth() {
		world->synth->killAllVoices();
		world.reset();
		currentSong = booted;
		AudioEngine::audioRoutineLocked = false;
	}
	void play(int note) {
		AudioEngine::voices_started_this_render = 0; // as each render does
		world->synth->sendNote(stack, true, note, mpe.data(), 0, 100, 0, 0, 0);
	}
	[[nodiscard]] int voices() const { return world->synth->numActiveVoices(); }
};

/// A clock on which the thread is held off this long between any two reads.
uint32_t heldOffMs = 60;
uint64_t heldOffTicks = 0;
uint64_t heldOffClock() {
	return heldOffTicks += (uint64_t)DELUGE_CLOCKS_PER * heldOffMs / 1000;
}

/// The ring as a card leaves it that took this many samples more than the engine had time to fill again.
void leaveTheEngineBehind(uint32_t samples) {
	uint32_t const frame = NUM_MONO_OUTPUT_CHANNELS * sizeof(int32_t);
	uint32_t const ring = SSI_TX_BUFFER_NUM_SAMPLES * frame;
	uint32_t const start = (uint32_t)getTxBufferStart();
	AudioEngine::i2sTXBufferPos = start + ((uint32_t)getTxBufferCurrentPlace() - start + ring - samples * frame) % ring;
}
} // namespace

TEST_GROUP(VoiceStarts) {
	void teardown() override {
		host_os_timers::setClock(nullptr);
		heldOffMs = 60;
	}
};

// A busy machine holds the thread off just as a voice starts: the engine's average of what a start takes would then leave
// no time for another until 16 or so more have started, and none would.
TEST(VoiceStarts, OneTheMachineHeldUpKeepsNoLaterNoteWaiting) {
	bootOnce();
	SilentSynth synth;
	host_os_timers::setClock(&heldOffClock);
	synth.play(60);
	host_os_timers::setClock(nullptr);
	CHECK_EQUAL(1, synth.voices());
	synth.play(64);
	CHECK_EQUAL(2, synth.voices());
}

// A card that stopped while the engine was behind leaves the codec's ring nearly empty, with nothing to fill it again.
TEST(VoiceStarts, ARingLeftNearlyEmptyKeepsNoNoteOfTheNextTestWaiting) {
	bootOnce();
	leaveTheEngineBehind(120);
	KnownStart::begin();
	SilentSynth synth;
	synth.play(60);
	CHECK_EQUAL(1, synth.voices());
}

namespace {
/// Renders that the machine held up, of different lengths, which the engine takes for what every render costs.
void renderHeldUp() {
	AudioEngine::audioRoutineLocked = false;
	host_os_timers::setClock(&heldOffClock);
	for (uint32_t const samples : {32, 64, 32, 64}) {
		leaveTheEngineBehind(samples);
		heldOffMs = 50 + samples / 4; // the longer one takes longer, but not twice as long
		AudioEngine::routine();
	}
	host_os_timers::setClock(nullptr);
}
/// A clock that takes no time.
uint64_t stillClock() {
	return 0;
}
} // namespace

TEST(VoiceStarts, SlowRendersKeepNoNoteOfTheNextTestWaiting) {
	bootOnce();
	renderHeldUp();
	KnownStart::begin();
	SilentSynth synth;
	synth.play(60);
	CHECK_EQUAL(1, synth.voices());
}

// Nor do they cost the next test its held notes, or give it the cheaper sound of an engine out of time, once a card plays:
// the engine then finds room for a period at each render. (Dex nmcyc9g8: the ring tests of idle_tests.cpp found none of
// their 8 notes held, in the orders that put them after the test above.)
TEST(VoiceStarts, SlowRendersCullNoNoteOfTheNextTest) {
	bootOnce();
	renderHeldUp();
	CHECK(AudioEngine::cpuDireness > 0);
	KnownStart::begin();
	CHECK_EQUAL(0, AudioEngine::cpuDireness);
	SilentSynth synth;
	for (int note = 60; note < 68; note++) {
		synth.play(note);
	}
	CHECK_EQUAL(8, synth.voices());
	auto const culls = [] {
		auto const& counts = AudioEngine::cullCounts;
		return counts.hard + counts.soft + counts.underMin;
	};
	auto const before = culls();
	host_os_timers::setClock(&stillClock);
	AudioEngine::audioRoutineLocked = false;
	for (int period = 0; period < 100; period++) {
		leaveTheEngineBehind(32);
		AudioEngine::routine();
	}
	CHECK_EQUAL(before, culls());
	CHECK_EQUAL(0, AudioEngine::cpuDireness);
}
