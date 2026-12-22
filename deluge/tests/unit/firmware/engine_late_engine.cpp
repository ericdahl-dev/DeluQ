// The engine-late counters' firmware side (engine_late.h, collect()): the engine's own figures, read on the firmware's
// thread after each audio routine call (host_main.cpp's timedAudioRoutineTask()), added up and published. Reads plain
// engine globals that only this thread writes; allocates nothing, takes no lock.
#include "engine_late.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cstring>

namespace engine_late {
namespace {
Counts counts{};
// The engine's figures when last collected: its counts are added as they rise. renderHeadroom goes back to 0 when the
// Deluge's render headroom menu resets it; its new counts are then added on. A collect follows every audio routine
// call, which renders twice at most, so renders that rose by more than kMostRenders, or went back, were reset (a wrap
// past 2^32 is a rise of a few).
constexpr uint32_t kMostRenders = 1024;
AudioEngine::RenderHeadroom lastHeadroom{.renders = 0, .minQueued = kRingFrames, .nearMisses = 0, .underruns = 0};
AudioEngine::CullCounts lastCulls{};
uint32_t marksSeen = 0;
bool started = false;

/// What a count rose by since it was last seen, modulo 2^32: the engine's counts are 32 bits and wrap.
uint64_t rise(uint32_t now, uint32_t& last) {
	uint32_t const by = now - last;
	last = now;
	return by;
}
} // namespace

void collect() {
	AudioEngine::RenderHeadroom const& headroom = AudioEngine::renderHeadroom;
	AudioEngine::CullCounts const& culls = AudioEngine::cullCounts;
	// Most routine calls render nothing (thousands a second, a render each 32 samples): nothing moved, nothing to add up
	// or publish. The rest add up a few dozen words and publish them.
	if (started && headroom.renders == lastHeadroom.renders && AudioEngine::cpuDireness == counts.direness
	    && marks() == marksSeen && std::memcmp(&culls, &lastCulls, sizeof culls) == 0) {
		return;
	}
	if (uint32_t(headroom.renders - lastHeadroom.renders) > kMostRenders) { // reset since: what it counts now is new
		lastHeadroom = AudioEngine::RenderHeadroom{.renders = 0, .minQueued = kRingFrames, .nearMisses = 0, .underruns = 0};
	}
	counts.renders += rise(headroom.renders, lastHeadroom.renders);
	counts.engineUnderruns += rise(headroom.underruns, lastHeadroom.underruns);
	counts.nearMisses += rise(headroom.nearMisses, lastHeadroom.nearMisses);
	counts.fewestQueued = std::min(counts.fewestQueued, headroom.minQueued);

	counts.culls.hard += rise(culls.hard, lastCulls.hard);
	counts.culls.soft += rise(culls.soft, lastCulls.soft);
	counts.culls.underMin += rise(culls.underMin, lastCulls.underMin);
	counts.culls.skipped += rise(culls.skipped, lastCulls.skipped);
	counts.culls.killed += rise(culls.killed, lastCulls.killed);
	counts.culls.terminated += rise(culls.terminated, lastCulls.terminated);
	counts.culls.released += rise(culls.released, lastCulls.released);
	counts.culls.audioClips += rise(culls.audioClips, lastCulls.audioClips);

	int32_t const direness = AudioEngine::cpuDireness;
	if (direness > 0 && counts.direness <= 0) {
		counts.direnessRises++;
	}
	counts.direness = direness;
	counts.direnessMax = std::max(counts.direnessMax, direness);
	uint32_t const marked = marks();
	if (marked != marksSeen || !started) {
		marksSeen = marked;
		counts.direnessMaxSinceMark = direness;
	}
	counts.direnessMaxSinceMark = std::max(counts.direnessMaxSinceMark, direness);
	started = true;

	counts.published++;
	publish(counts);
}

} // namespace engine_late
