#include "no_card_timer.h"
#include "codec_ring.h"
#include "definitions_cxx.hpp"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "processing/stem_export/stem_export.h"
#include <optional>

namespace no_card_timer {
namespace {
/// Since when there has been no card, and how far the timer has moved since, by itself (the last of the ring filled) or here.
/// Counted from there, so that no fraction of a sample is lost at each call.
struct Away {
	int64_t since; ///< host_audio::clockNow()'s
	int64_t moved;
	uint32_t timer; ///< As the last call left it
};
std::optional<Away> away;
uint32_t added = 0;

int64_t samplesIn(int64_t nanoseconds) {
	constexpr int64_t kSecond = 1'000'000'000;
	return nanoseconds / kSecond * kSampleRate + nanoseconds % kSecond * kSampleRate / kSecond;
}

/// The song's next ticks are as far off as they were.
void holdTheSong(uint32_t samples) {
	if (!playbackHandler.isInternalClockActive()) {
		return;
	}
	playbackHandler.timeLastTimerTickBig += uint64_t(samples) << 32;
	playbackHandler.timeNextTimerTickBig += uint64_t(samples) << 32;
	playbackHandler.scheduledSwungTickTime += samples;
	playbackHandler.timeNextMIDIClockOutTick += samples;
	playbackHandler.timeNextTriggerClockOutTick += samples;
}
} // namespace

void tick(bool cardPlaying) {
	if (cardPlaying || stemExport.processStarted) {
		away.reset();
		return;
	}
	int64_t const now = host_audio::clockNow();
	if (!away) {
		away = Away{.since = now, .moved = 0, .timer = AudioEngine::audioSampleTimer};
		return;
	}
	away->moved += uint32_t(AudioEngine::audioSampleTimer - away->timer);
	if (int64_t const more = samplesIn(now - away->since) - away->moved; more > 0) {
		AudioEngine::audioSampleTimer += uint32_t(more);
		added += uint32_t(more);
		away->moved += more;
		holdTheSong(uint32_t(more));
	}
	away->timer = AudioEngine::audioSampleTimer;
}

uint32_t rendered() {
	return AudioEngine::audioSampleTimer - added;
}

} // namespace no_card_timer
