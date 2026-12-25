#include "song_clock.h"
#include "codec_ring.h"
#include "definitions.h"
#include "dsp/stereo_sample.h"
#include "processing/engines/audio_engine.h"
extern "C" {
#include "drivers/ssi/ssi.h"
}

// audio_engine.cpp's own, which its header doesn't declare.
namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace song_clock {
namespace {
constexpr uint32_t kRing = SSI_TX_BUFFER_NUM_SAMPLES;
uint32_t placeOf(void const* inTxBuffer) {
	return (uint32_t)((int32_t const*)inTxBuffer - getTxBufferStart()) / NUM_MONO_OUTPUT_CHANNELS;
}
} // namespace

uint64_t frameOf(uint32_t sample) {
	// The card's place as the engine sees it, which may trail the card's own (ring_position.h): first, so that the count is
	// never behind it.
	uint32_t const shown = placeOf(getTxBufferCurrentPlace());
	uint64_t const taken = host_audio::framesTaken();
	uint64_t const seen = taken - ((uint32_t)taken - shown) % kRing;
	// Where the engine writes next: no room to the card's place is a full ring, as the engine takes it too.
	uint32_t const ahead = (placeOf(reinterpret_cast<void const*>(AudioEngine::i2sTXBufferPos)) - shown) % kRing;
	uint64_t const next = seen + (ahead == 0 ? kRing : ahead);
	// Rendered and not in the ring yet: the timer is past those.
	auto const waiting = (int64_t)(AudioEngine::renderingBufferOutputEnd - AudioEngine::renderingBufferOutputPos);
	return next + (uint64_t)(waiting + (int32_t)(sample - AudioEngine::audioSampleTimer));
}

std::optional<int64_t> heardAt(uint32_t sample) {
	host_audio::CardLine line;
	if (!host_audio::cardLine(line)) {
		return std::nullopt;
	}
	return line.heardAt(frameOf(sample));
}

std::optional<double> latency() {
	std::optional<int64_t> const at = heardAt(AudioEngine::audioSampleTimer);
	if (!at) {
		return std::nullopt;
	}
	return (double)(*at - host_audio::clockNow()) * 1e-9;
}
} // namespace song_clock
