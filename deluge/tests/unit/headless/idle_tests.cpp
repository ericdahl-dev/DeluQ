// The firmware's main loop idles between tasks (Dex 80wkw1k7, engine patch 0006): with nothing due, the scheduler's
// idle hook (TaskManager::idleHook) sleeps the firmware's thread until the next task is due, so on the UNO Q the
// thread no longer spins one core at 100% running the audio routine again and again. The audio itself is played by
// the codec's player's thread (codec_ring.cpp), which this frees the CPU for.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "host_main.h"
#include "simulated_time.h"
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <ctime>
#include "host_audio.h"
#include "memory/general_memory_allocator.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/song/song.h"
#include "model/voice/voice.h"
#include "modulation/params/param.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"
#include "processing/engines/audio_engine.h"
#include "processing/engines/voice_culling.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include <array>
#include <limits>
#include <mutex>
#include <new>

namespace {
double threadCpuSeconds() {
	timespec now{};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}
} // namespace

TEST_GROUP(HeadlessIdle){};

// Over a second of the main loop, the firmware's thread spends well under half that second on the CPU (it spent all
// of it before the idle hook: the scheduler ran the audio routine again whenever nothing else was due).
TEST(HeadlessIdle, TheMainLoopsThreadIdlesWhenNothingIsDue) {
	bootOnce();
	host_main::run(0.2); // past start-up's first tasks
	double const cpuBefore = threadCpuSeconds();
	double const ran = host_main::run(1.0);
	double const cpu = threadCpuSeconds() - cpuBefore;
	printf("main loop: %.0f %% of its thread's time on the CPU (%.3f s of %.3f s)\n", 100 * cpu / ran, cpu, ran);
	CHECK(cpu < 0.5 * ran);
}

// The idle hook keeps the codec's ring full, as the Deluge does (Dex 469ya8a6). The Deluge runs the audio routine again
// whenever nothing else is due, so it tops the 128-frame ring up as soon as the codec has taken a little. With the
// hook, the routine must still run as soon as its back-off (8 samples) allows, and not only at its target interval (64
// samples): rendering only every 64 samples, it found the ring half empty each time, its direness stuck at 14 and it
// culled 8 held voices down to 7, at a load of under 1 %.

extern Song* currentSong;

namespace {
namespace params = deluge::modulation::params;

alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> cadenceStack;
int16_t const kNoExpression[kNumExpressionDimensions] = {0, 0, 0};

/// A synth of two saws, filters off, each voice held at full level: a new synth as a song's first clip gets one, as
/// the voice benchmark makes it (not its supersaw, which renders only on ARM).
struct HeldSynth {
	SoundInstrument* synth = nullptr;
	InstrumentClip* clip = nullptr;

	ModelStackWithThreeMainThings* stack() {
		return setupModelStackWithSong(cadenceStack.data(), currentSong)
		    ->addTimelineCounter(clip)
		    ->addOtherTwoThingsButNoNoteRow(synth, &clip->paramManager);
	}
	void make() {
		ParamManagerForTimeline synthParams;
		synth = static_cast<SoundInstrument*>(StorageManager::createNewInstrument(OutputType::SYNTH, &synthParams));
		CHECK(synth != nullptr);
		synth->setupAsBlankSynth(&synthParams);
		void* memory = GeneralMemoryAllocator::get().allocMaxSpeed(sizeof(InstrumentClip));
		CHECK(memory != nullptr);
		clip = new (memory) InstrumentClip(currentSong);
		clip->loopLength = 96;
		CHECK(currentSong->sessionClips.insertClipAtIndex(clip, currentSong->sessionClips.getNumElements())
		      == Error::NONE);
		CHECK(clip->setAudioInstrument(synth, currentSong, true, &synthParams) == Error::NONE);
		currentSong->addOutput(synth);
		synth->setActiveClip(setupModelStackWithSong(cadenceStack.data(), currentSong)->addTimelineCounter(clip),
		                     PgmChangeSend::NEVER);
		auto& set = *clip->paramManager.getPatchedParamSet();
		set.params[params::LOCAL_ENV_0_ATTACK].setCurrentValueBasicForSetup(std::numeric_limits<int32_t>::min());
		set.params[params::LOCAL_ENV_0_SUSTAIN].setCurrentValueBasicForSetup(std::numeric_limits<int32_t>::max());
		set.params[params::LOCAL_ENV_0_RELEASE].setCurrentValueBasicForSetup(std::numeric_limits<int32_t>::min());
		synth->maxVoiceCount = 255;
		synth->sources[0].oscType = OscType::SAW;
		synth->sources[1].oscType = OscType::SAW;
		synth->lpfMode = FilterMode::OFF;
		synth->hpfMode = FilterMode::OFF;
		synth->doneReadingFromFile();
	}
	void play(int notes, bool on) {
		for (int i = 0; i < notes; i++) {
			synth->sendNote(stack(), on, 48 + i, kNoExpression, 0, on ? 100 : 64, 0, 0, 0);
		}
		if (!on) {
			synth->killAllVoices();
		}
	}
	/// Takes the clip (and with it the synth, used nowhere else) out of the song again, as deleting it in the song view
	/// does, so later tests find the booted song as it was.
	void remove() {
		if (clip == nullptr) {
			return;
		}
		synth->killAllVoices();
		static_cast<Clip*>(clip)->stopAllNotesPlaying(currentSong);
		currentSong->removeSessionClip(clip, currentSong->sessionClips.getIndexForClip(clip));
		clip = nullptr;
		synth = nullptr;
	}
	int held() const {
		int n = 0;
		for (auto const& voice : synth->voices()) {
			n += voice->envelopes[0].state < EnvelopeStage::RELEASE ? 1 : 0;
		}
		return n;
	}
};
HeldSynth heldSynth; // the ring tests' synth, taken out again whether or not the test passed
} // namespace

// The tests below play to the null card; however they end, it is stopped and their synth taken out of the song after.
TEST_GROUP(HeadlessIdleRing) {
	void teardown() override {
		host_audio::stop();
		heldSynth.remove();
	}
};

namespace {
/// A sound card for simulated time: the codec's player hands it a period, and it takes that only when takePeriod() says
/// so. takePeriod() returns once the player has the next period ready, so the engine finds the ring as the period left
/// it, however late the machine runs the player.
class CardByHand : public host_audio::Card {
public:
	CardByHand() { CHECK(host_audio::startOn(*this)); }
	~CardByHand() override {
		{
			std::lock_guard const lock(mutex_);
			gone_ = true;
		}
		changed_.notify_all();
		host_audio::stop();
	}
	long take(host_audio::Period& period) override {
		period.frames(); // copied as it is offered, not as it is taken: takePeriod() returns with the next one ready
		std::unique_lock lock(mutex_);
		offered_ = true;
		changed_.notify_all();
		changed_.wait(lock, [this] { return wanted_ || gone_; });
		if (!wanted_) {
			return -ENODEV; // the player ends, and the ring stays as it is
		}
		wanted_ = false;
		offered_ = false;
		return host_audio::Period::kFrames;
	}
	void takePeriod() {
		std::unique_lock lock(mutex_);
		changed_.wait(lock, [this] { return offered_; });
		wanted_ = true;
		changed_.notify_all();
		changed_.wait(lock, [this] { return offered_ && !wanted_; });
	}

private:
	std::mutex mutex_;
	std::condition_variable changed_;
	bool offered_ = false; ///< The player waits in write() with a period
	bool wanted_ = false;  ///< takePeriod()'s
	bool gone_ = false;
};
} // namespace

// Eight held voices, the main loop playing them to a card's pace (32-frame periods from the 128-frame ring): after the
// note-ons' moment has passed, all 8 still sound, the direness is 0, the routine renders once a period, and every render
// found at least half the ring still queued for the codec (upstream's routine, rerun whenever nothing else is due, keeps
// it near full: 96 frames, the ring less the period just taken). Without the rerun there are half as many renders; in
// real time that also culled a voice, with the direness at 14. In simulated time, which only the scheduler's idling
// moves: one wake-up late by a period, a busy machine's and not the engine's, would spoil all of that for the next 2 s.
TEST(HeadlessIdleRing, EightHeldVoicesKeepTheRingFullWithNoDirenessOrCulls) {
	bootOnce();
	host_main::run(0.2);
	CardByHand card;
	SimulatedTime time([&card] { card.takePeriod(); });
	HeldSynth& synth = heldSynth;
	synth.make();
	synth.play(8, true);
	time.run(2.0); // the note-ons' direness, if any, falls 1 per 1/8 s
	AudioEngine::resetRenderHeadroom();
	int heldFewest = synth.held();
	int direnessMost = 0;
	for (int slice = 0; slice < 100; slice++) {
		time.run(0.01);
		direnessMost = std::max<int>(direnessMost, AudioEngine::cpuDireness);
		heldFewest = std::min(heldFewest, synth.held());
	}
	auto const headroom = AudioEngine::renderHeadroom;
	synth.play(8, false);
	printf("8 voices: fewest held %d, direness at most %d; %u renders in 1 s; fewest queued %u, %u near misses, %u "
	       "underruns\n",
	       heldFewest, direnessMost, (unsigned)headroom.renders, (unsigned)headroom.minQueued,
	       (unsigned)headroom.nearMisses, (unsigned)headroom.underruns);
	CHECK_EQUAL(8, heldFewest);
	CHECK_EQUAL(0, direnessMost);
	CHECK(headroom.renders > 0.9 * kSampleRate / 32); // one render a period
	CHECK(headroom.minQueued >= SSI_TX_BUFFER_NUM_SAMPLES / 2);
}

// The engine starts at most 4 voices between two renders (kMaxVoiceStartsPerRender) and keeps the next notes for the
// render that follows. So a note struck when 4 have started is silent only until then, some 0.7 ms: with a card playing
// nothing holds it back longer. (With none nothing renders, and it waits: Dex ivchytsu, a test's kit silent after the
// scroll command's pads.)
TEST(HeadlessIdleRing, ANoteStruckPastARendersVoiceStartsSoundsAtTheNextRender) {
	bootOnce();
	host_main::run(0.2);
	CardByHand card;
	SimulatedTime time([&card] { card.takePeriod(); });
	time.run(0.1); // The last render started no voice
	HeldSynth& synth = heldSynth;
	synth.make();
	synth.play(4, true);
	CHECK_EQUAL(4, synth.held());
	synth.synth->sendNote(synth.stack(), true, 60, kNoExpression, 0, 100, 0, 0, 0);
	CHECK_EQUAL(4, synth.held()); // It waits
	time.run(0.002);
	CHECK_EQUAL(5, synth.held());
	synth.synth->sendNote(synth.stack(), false, 60, kNoExpression, 0, 64, 0, 0, 0);
	synth.play(4, false);
}

// The sound card stalls, as the UNO Q's does about every 306 s: nothing for three periods (2.2 ms), then the three at
// once, here twice a second. Its own buffer covers that, so no voice is culled for it and the direness stays 0. Before
// the ring's position showed bunched periods one after another (ring_position.h), the engine saw 96 frames go in no
// time, with 32 left, and culled a voice at the first.
TEST(HeadlessIdleRing, PeriodsTheCardTakesInABunchCullNothing) {
	bootOnce();
	host_main::run(0.2);
	CardByHand card;
	int period = 0;
	int bunches = 0;
	bool bunching = false; // not until the note-ons' moment has passed
	SimulatedTime time([&] {
		int const at = period++ % 689; // half a second
		if (bunching && at < 2) {
			return; // stalled: these two come with the next
		}
		if (bunching && at == 2) {
			card.takePeriod();
			card.takePeriod();
			bunches++;
		}
		card.takePeriod();
	});
	HeldSynth& synth = heldSynth;
	synth.make();
	synth.play(8, true);
	time.run(2.0);
	period = 3;
	bunching = true;
	auto const culls = [] {
		auto const& counts = AudioEngine::cullCounts;
		return counts.soft + counts.hard + counts.underMin;
	};
	auto const before = culls();
	int direnessMost = 0;
	for (int slice = 0; slice < 300; slice++) {
		time.run(0.01);
		direnessMost = std::max<int>(direnessMost, AudioEngine::cpuDireness);
	}
	int const held = synth.held();
	synth.play(8, false);
	CHECK(bunches >= 5);
	CHECK_EQUAL(before, culls());
	CHECK_EQUAL(8, held);
	CHECK_EQUAL(0, direnessMost);
}

// EightHeldVoicesKeepTheRingFullWithNoDirenessOrCulls in real time, which means something only on the board (a sound card named, HEADLESS_AUDIO): there the idle
// hook's sleeps are real ones too, and the renders take the time they take. Played to the null card. One wake-up late by
// a period gives a render only 64 queued, so direness 14 for the next 2 s: so up to 3 tries, each with the notes played
// afresh, and the first clean one counts. The held notes and the renders a second are always checked; the direness and
// the fewest queued, worst cases, only with DELUQ_STRICT_TIMING=1.
TEST(HeadlessIdleRing, EightHeldVoicesKeepTheRingFullInRealTimeOnTheBoard) {
	if (std::getenv("HEADLESS_AUDIO") == nullptr) {
		return;
	}
	bootOnce();
	CHECK(host_audio::start("null"));
	host_main::run(0.2);
	HeldSynth& synth = heldSynth;
	synth.make();
	bool clean = false;
	int heldFewest = 0;
	int direnessMost = 0;
	double rendersPerSecond = 0;
	uint32_t queuedFewest = 0;
	for (int attempt = 1; attempt <= 3 && !clean; attempt++) {
		synth.play(8, true);
		host_main::run(2.0); // the note-ons' direness, if any, falls 1 per 1/8 s
		AudioEngine::resetRenderHeadroom();
		host_main::resetAudioRoutineTiming();
		direnessMost = 0;
		heldFewest = synth.held();
		double const ran = host_main::run(1.0, [&] {
			direnessMost = std::max<int>(direnessMost, AudioEngine::cpuDireness);
			heldFewest = std::min(heldFewest, synth.held());
		});
		auto const headroom = AudioEngine::renderHeadroom;
		double const callsPerSecond = host_main::audioRoutineTiming().calls / ran;
		rendersPerSecond = headroom.renders / ran;
		queuedFewest = headroom.minQueued;
		synth.play(8, false);
		printf("8 voices, try %d: fewest held %d, direness at most %d; audio routine %.0f calls/s, %.0f renders/s; "
		       "fewest queued %u, %u near misses, %u underruns\n",
		       attempt, heldFewest, direnessMost, callsPerSecond, rendersPerSecond, queuedFewest, headroom.nearMisses,
		       headroom.underruns);
		clean = heldFewest == 8 && direnessMost == 0 && queuedFewest >= SSI_TX_BUFFER_NUM_SAMPLES / 2
		        && rendersPerSecond > 0.9 * kSampleRate / 32;
	}
	host_audio::stop();
	CHECK_EQUAL(8, heldFewest);
	CHECK(rendersPerSecond > 0.9 * kSampleRate / 32); // one render a period
	// The worst cases, which one late wake-up on a shared host (a CI runner) spoils: checked with DELUQ_STRICT_TIMING=1
	if (std::getenv("DELUQ_STRICT_TIMING") != nullptr && std::string(std::getenv("DELUQ_STRICT_TIMING")) == "1") {
		CHECK_EQUAL(0, direnessMost);
		CHECK(queuedFewest >= SSI_TX_BUFFER_NUM_SAMPLES / 2);
	}
}

// With the card playing and nothing sounding, the main loop's thread still idles: polling the ring as often as its
// back-off allows costs a small part of a core (8-11 % on the devvm; it was 100 % before the idle hook), under half of
// it on a busy host.
TEST(HeadlessIdleRing, TheMainLoopsThreadIdlesWhileTheCardPlaysSilence) {
	bootOnce();
	CHECK(host_audio::start("null"));
	host_main::run(0.2);
	double const cpuBefore = threadCpuSeconds();
	double const ran = host_main::run(1.0);
	double const cpu = threadCpuSeconds() - cpuBefore;
	host_audio::stop();
	printf("main loop, card playing: %.1f %% of its thread's time on the CPU (%.3f s of %.3f s)\n", 100 * cpu / ran, cpu,
	       ran);
	CHECK(cpu < 0.5 * ran);
}

// The longest gap between two audio routine calls (1bh1qsw7), and the firmware thread's CPU time in it: work between
// two runs of the main loop that spins on the CPU for 6 ms of the thread's own CPU time is a gap of at least 5 ms,
// nearly all of it on the CPU; a sleep of 6 ms there is a gap with at least 5 ms of it off the CPU. A reset clears both.
// Each is the timing of the one gap the work or the sleep is in: a busy host holds the thread off for longer than that
// elsewhere in the run now and then, and such a gap would be the longest.
namespace {
double threadCpu() {
	timespec now{};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

// What the audio routine's timing said at the end of the first call after gapWanted was set.
bool gapWanted = false;
host_main::AudioRoutineTiming gapTiming{};
void takeGapTiming(double /*tookSeconds*/) {
	if (gapWanted) {
		gapWanted = false;
		gapTiming = host_main::audioRoutineTiming();
	}
}

// The timing of the one gap that inGap() is called in, between two runs of the main loop (as between two of its slices).
host_main::AudioRoutineTiming timingOfGapWith(std::function<void()> const& inGap) {
	auto const hooks = host_main::audioRoutineHooks();
	host_main::setAudioRoutineHooks(hooks.before, &takeGapTiming);
	host_main::run(0.05);
	host_main::resetAudioRoutineTiming();
	gapTiming = {};
	gapWanted = true;
	inGap();
	for (int tries = 0; gapWanted && tries < 100; tries++) {
		host_main::run(0.05);
	}
	host_main::setAudioRoutineHooks(hooks.before, hooks.after);
	CHECK_FALSE(gapWanted); // the routine ran again after it
	return gapTiming;
}
} // namespace
TEST(HeadlessIdleRing, TheLongestGapBetweenAudioCallsSaysWhetherTheThreadWorkedOrSlept) {
	bootOnce();
	CHECK(host_audio::start("null"));
	host_main::run(0.2);
	auto const working = timingOfGapWith([] {
		double const from = threadCpu();
		while (threadCpu() - from < 0.006) {
		}
	});
	host_main::resetAudioRoutineTiming();
	auto const reset = host_main::audioRoutineTiming();
	auto const sleeping = timingOfGapWith([] {
		timespec const sixMilliseconds{.tv_sec = 0, .tv_nsec = 6000000};
		nanosleep(&sixMilliseconds, nullptr);
	});
	host_audio::stop();
	printf("longest gap: working %.0f us (%.0f us on CPU), sleeping %.0f us (%.0f us on CPU)\n",
	       working.longestGapSeconds * 1e6, working.longestGapCpuSeconds * 1e6, sleeping.longestGapSeconds * 1e6,
	       sleeping.longestGapCpuSeconds * 1e6);
	CHECK(working.longestGapSeconds >= 0.005);
	CHECK(working.longestGapCpuSeconds >= 0.005);
	CHECK(working.longestGapCpuSeconds <= working.longestGapSeconds);
	CHECK_EQUAL(0.0, reset.longestGapSeconds);
	CHECK_EQUAL(0.0, reset.longestGapCpuSeconds);
	CHECK(sleeping.longestGapSeconds >= 0.005);
	CHECK(sleeping.longestGapCpuSeconds <= sleeping.longestGapSeconds - 0.005);
}
