// The engine-late counters (Dex zbzie87m; docs/audits/hardware-timing.md, M1): what says the engine ran late, which
// the sound card's underruns (ALSA's -EPIPE: the player late) and the audio load (a mean of wall-clock time) can't.
//
// - The engine's own late count and headroom (AudioEngine::renderHeadroom, which the Deluge's settings menu shows):
//   renders that started after the codec had played everything the render before them queued, renders that started
//   with fewer than 16 samples queued, and the fewest queued at any render's start.
// - Its CPU direness (AudioEngine::cpuDireness, 0 to 14): cheaper oscillators, filters and interpolation, and voice
//   culls, when what's queued won't cover the next render. The highest reached, and how many times it rose from 0.
// - Its culls (engine patch 0009, AudioEngine::cullCounts): cullVoices()'s, by path (hard, soft, with the fewest voices
//   playing), the times it was over its limit with culling bypassed, and the voices each way of culling went after.
// - The host's own count, from the codec's player (codec_ring.cpp): periods it played before the engine had
//   rendered all of them, so played frames one ring (128 frames, 2.9 ms) old. The ground truth the engine's own
//   count, which reads the ring's position, can miss.
//
// The firmware's thread collects them after each audio routine call (engine_late_engine.cpp, collect()) and publishes
// them here under a sequence lock, as engine_status does: one writer that never waits, readers on any thread that
// retry. The player adds its late periods with one relaxed atomic. Nothing here allocates, locks or waits. No firmware
// headers: ThreadTests builds this file.
//
// Its readers: deluq's status line and stop report (deluq_instance.cpp) and the voice benchmark (VoiceBench). The
// counts run from the program's start and never go back: a reader keeps its own copy to take "new" figures from. The
// one exception is direnessMaxSinceMark, the highest direness since mark() was last called: one window per process,
// deluq's status-line period or the benchmark's step.
#pragma once
#include <cstdint>

namespace engine_late {

/// The TX ring's length in frames, SSI_TX_BUFFER_NUM_SAMPLES: the most that can be queued.
constexpr uint32_t kRingFrames = 128;

/// cullVoices()'s culls (engine patch 0009), since the program started.
struct Culls {
	uint64_t hard;       ///< Hard culls: 32 or more samples of time over the limit; a voice for each 16, leaving 7
	uint64_t soft;       ///< Soft culls: over the limit; each goes after one voice, with a fast release
	uint64_t underMin;   ///< Culls with MIN_VOICES (7) or fewer voices playing, 40 or more over the limit: one voice
	uint64_t skipped;    ///< Times over the limit with culling bypassed (AudioEngine::bypassCulling): no voice culled
	uint64_t killed;     ///< Voices stopped at once (killOneVoice(), a hard cull's)
	uint64_t terminated; ///< Voices given a very fast release (terminateOneVoice(), a hard cull's)
	uint64_t released;   ///< Voices given a fast release, or a faster one if already releasing (forceReleaseOneVoice())
	uint64_t audioClips; ///< Times a hard cull, finding no voice to kill, tried an audio clip (it may find none)
	/// Culls by any path (skipped ones aren't culls).
	constexpr uint64_t all() const { return hard + soft + underMin; }
	/// Voices the culls went after, each way.
	constexpr uint64_t voices() const { return killed + terminated + released; }
};

/// Everything, as last published.
struct Counts {
	uint64_t renders;         ///< Renders, as the engine counts them for its headroom
	uint64_t engineUnderruns; ///< The engine's own late count (renderHeadroom.underruns): renders that started after the
	                          ///< codec had played all the last render left queued
	uint64_t nearMisses;      ///< Renders that started with fewer than 16 samples queued (renderHeadroom.nearMisses)
	uint32_t fewestQueued = kRingFrames; ///< The fewest samples queued at a render's start (renderHeadroom.minQueued)
	int32_t direness;         ///< AudioEngine::cpuDireness after the last audio routine call, 0 to 14
	int32_t direnessMax;      ///< The highest it reached, after any audio routine call
	int32_t direnessMaxSinceMark; ///< The highest since mark()
	uint64_t direnessRises;   ///< Times it rose from 0
	Culls culls;
	uint64_t latePeriods;     ///< Periods the codec's player played before the engine had rendered all of them
	uint64_t published;       ///< Times these were published: 0, nothing yet
};

/// The firmware's thread only: publishes counts for read(). Copies, never waits.
void publish(Counts const& counts);

/// Any thread: the counts last published (all zeros but fewestQueued, with published 0, before the first), with
/// latePeriods the player's count now. False, leaving counts as they were, if a publish was under way each time this
/// tried.
bool read(Counts& counts);

/// Any thread: starts direnessMaxSinceMark again from the direness now, from the next audio routine call on.
void mark();
/// The firmware's thread: how many times mark() has been called, for collect() to see a new one.
uint32_t marks();

/// The codec's player, on its thread: one more period played before the engine had rendered all of it.
void periodPlayedLate();
/// Any thread: how many it has played late so far, modulo 2^32. One relaxed load.
uint32_t periodsPlayedLate();

/// The firmware's thread, after each audio routine call: reads the engine's own figures and publishes them
/// (engine_late_engine.cpp; the headless and bounce profiles, which run the audio engine).
void collect();

} // namespace engine_late
