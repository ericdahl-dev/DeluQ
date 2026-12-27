// The engine's culls, counted by path (engine patch 0009, AudioEngine::cullCounts) and collected with the other
// engine-late counters (engine_late.h). The firmware's own synth (instruments.h), its oscillators made sines (the blank
// synth's supersaw renders only on ARM), plays 8 notes, all its voices; then the audio routine runs with the TX ring as
// a late engine finds it, 4 samples queued for the codec: far over the cull limit, so a hard cull. With culling
// bypassed (as a long synchronous job sets it, and the voice benchmark's lifted limits), the same is counted as skipped
// and nothing is culled.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "engine_late.h"
#include "instruments.h"
#include "processing/engines/audio_engine.h"
#include "processing/engines/voice_culling.h"
#include "processing/source.h"
#include "processing/stem_export/stem_export.h"
#include <array>
#include <cstdint>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace AudioEngine {
// audio_engine.cpp's own: the voice starts its renders have counted. A later test's note starts between renders, which
// are refused once 4 have started since the last render.
extern volatile int voices_started_this_render;
extern float voiceStartTimeThisRender;
extern StereoSample* renderingBufferOutputPos; // audio_engine.cpp's own: what of the last render the codec hasn't had
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace {
constexpr int32_t kNotes = 8; // more than MIN_VOICES (7), and the synth's most voices (8)

/// The booted song set aside while the test's synth plays, and the engine's state the test changes; all put back when
/// the test ends, after the synth is torn down (a member declared before it), so later tests find the engine as it was:
/// its song, its ring position (the next audio routine renders from there), its direness (14 here: cheaper voices for
/// 1.75 s of renders), the voice starts counted since its last render, and nothing rendered left waiting for the codec.
/// Not the headroom counts: put back, they would read to the engine-late collector as a reset.
struct EngineAside {
	Song* const booted = (bootOnce(), currentSong);
	uint32_t const position = AudioEngine::i2sTXBufferPos;
	int32_t const direness = AudioEngine::cpuDireness;
	int const voicesStarted = AudioEngine::voices_started_this_render;
	float const voiceStartTime = AudioEngine::voiceStartTimeThisRender;
	EngineAside() { AudioEngine::audioRoutineLocked = true; } // Instruments' set-up calls the routine: not yet
	~EngineAside() {
		currentSong = booted;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
		AudioEngine::bypassCulling = false;
		AudioEngine::i2sTXBufferPos = position;
		AudioEngine::cpuDireness = direness;
		AudioEngine::voices_started_this_render = voicesStarted;
		AudioEngine::voiceStartTimeThisRender = voiceStartTime;
	}
};

/// The firmware's own synth playing kNotes notes, its oscillators made sines.
struct Playing {
	EngineAside aside;
	Instruments world;
	ModelStackWithThreeMainThings* stack;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb{};

	Playing() {
		AudioEngine::audioRoutineLocked = false;
		world.synth->sources[0].setOscType(OscType::SINE);
		world.synth->sources[1].setOscType(OscType::SINE);
		stack = setupModelStackWithSong(memory.data(), currentSong)
		            ->addTimelineCounter(world.synth_clip)
		            ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
		for (int32_t n = 0; n < kNotes; n++) {
			world.synth->sendNote(stack, true, 48 + n, mpe.data(), 0, 100, 0, 0, 0);
		}
	}
	~Playing() {
		// Every note released, and every voice's release played out: a voice still sounding when the synth is torn down
		// crashes the teardown.
		for (int32_t n = 0; n < kNotes; n++) {
			world.synth->sendNote(stack, false, 48 + n, mpe.data(), 0, 64, 0, 0, 0);
		}
		for (int block = 0; block < 200; block++) {
			mix.fill({});
			reverb.fill(0);
			currentSong->renderAudio(mix, reverb.data(), 0);
		}
	}
	/// One audio routine with this many samples queued for the codec: the engine's position that far past the codec's.
	static void routineWithQueued(uint32_t queued) {
		uint32_t const codec = (uint32_t)(uintptr_t)getTxBufferCurrentPlace();
		uint32_t const start = (uint32_t)(uintptr_t)getTxBufferStart();
		uint32_t const frameBytes = 2 * sizeof(int32_t);
		uint32_t const ringBytes = SSI_TX_BUFFER_NUM_SAMPLES * frameBytes;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd; // nothing left from before
		AudioEngine::i2sTXBufferPos = start + (codec - start + queued * frameBytes) % ringBytes;
		AudioEngine::routine();
	}
	/// Every note's voice started: the engine starts at most 4 a render, the rest wait for the next. Renders with half
	/// the ring queued, which is no hurry, and as an offline stem export renders: else a voice start is refused when the
	/// renders' measured time leaves too little margin, as under qemu, where everything is slow.
	void allVoicesStarted() {
		bool const wasStarted = stemExport.processStarted;
		bool const wasOffline = stemExport.renderOffline;
		stemExport.processStarted = true;
		stemExport.renderOffline = true;
		for (int render = 0; render < 8 && AudioEngine::getNumVoices() < kNotes; render++) {
			routineWithQueued(SSI_TX_BUFFER_NUM_SAMPLES / 2);
		}
		stemExport.processStarted = wasStarted;
		stemExport.renderOffline = wasOffline;
		CHECK_EQUAL(kNotes, AudioEngine::getNumVoices());
		// Four renders more with no voice starting: the cull limit is widened by the last render's voice starts' time,
		// which on a busy host could make the cull below soft, or none; and for three renders after a song's tick, an earlier
		// test's perhaps, the engine isn't taken for busy (kTickRecoveryRenders, audio_engine.cpp). Not to cull itself: where renders are slow (qemu, a
		// busy host) half a ring is a hurry too, and a voice let go of here leaves MIN_VOICES, which no hard cull goes after.
		for (int render = 0; render < 4; render++) {
			AudioEngine::bypassCulling = true; // for one render: the routine takes it back
			routineWithQueued(SSI_TX_BUFFER_NUM_SAMPLES / 2);
		}
		CHECK_EQUAL(kNotes, AudioEngine::getNumVoices());
	}
	/// The audio routine as a late engine meets the ring: 4 samples queued, far over the cull limit.
	static void routineWithTheRingAlmostEmpty() { routineWithQueued(4); }
};

engine_late::Counts collected() {
	engine_late::collect();
	engine_late::Counts counts{};
	CHECK(engine_late::read(counts));
	return counts;
}
} // namespace

TEST_GROUP(CullCounts){};

// A hard cull goes after a voice for each 16 samples over the limit, leaving MIN_VOICES: here 8 voices leave it one,
// force-released. Counted as a hard cull and by the voices each way.
TEST(CullCounts, AHardCullIsCountedWithTheVoicesItWentAfter) {
	Playing playing;
	playing.allVoicesStarted();
	engine_late::Counts const before = collected();
	AudioEngine::bypassCulling = false;
	Playing::routineWithTheRingAlmostEmpty();
	engine_late::Counts const after = collected();
	CHECK_EQUAL(before.culls.hard + 1, after.culls.hard);
	CHECK_EQUAL(before.culls.released + 1, after.culls.released);
	CHECK_EQUAL(before.culls.voices() + 1, after.culls.voices());
	CHECK_EQUAL(before.culls.skipped, after.culls.skipped);
	CHECK(after.direness > 0);
}

// With culling bypassed the routine culls nothing: counted as skipped.
TEST(CullCounts, ACullBypassedIsCountedAsSkipped) {
	Playing playing;
	playing.allVoicesStarted();
	engine_late::Counts const before = collected();
	AudioEngine::bypassCulling = true;
	Playing::routineWithTheRingAlmostEmpty();
	engine_late::Counts const after = collected();
	CHECK_EQUAL(before.culls.skipped + 1, after.culls.skipped);
	CHECK_EQUAL(before.culls.all(), after.culls.all());
	CHECK_EQUAL(before.culls.voices(), after.culls.voices());
}
