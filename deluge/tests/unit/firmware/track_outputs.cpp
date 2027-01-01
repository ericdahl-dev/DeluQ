#include "track_outputs.h"
#include "definitions.h"
#include "model/output.h"
#include "model/song/song.h"
#include "processing/engines/audio_engine.h"
#include "track_pairs.h"
#include "track_ring.h"
#include "util/functions.h"
#include <array>
#include <span>
#include <utility>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace track_outputs {
namespace {
using host_audio::TrackRing;
static_assert(TrackPairs::kMaxPairs == TrackRing::kMaxPairs);

/// A track's level in the mix, up to the sound card's. The mix comes to its full scale at 2^26.8 of the outputs' own
/// (readout::kMixFullScale, with the song's volume at its default), so four doublings put a track 1.4 dB under where it
/// is in the mix, and one that doesn't clip there doesn't here. Five, as upstream's USB buses have, would put it 4.7 dB
/// over.
constexpr uint8_t kGainDoublings = 4;

unsigned pairsNow = 0;
deluq::OutputRenderedTap meters = nullptr; ///< The tap there was before this one, which goes on
TrackPairs pairs;
bool heardNow = false;
/// What each pair's track added in this render.
alignas(16) std::array<std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES>, TrackRing::kMaxPairs> window;
unsigned rendered = 0; ///< A bit for each pair whose track did

void tap(int32_t index, Output const& output, std::span<StereoSample const> before, std::span<StereoSample const> after) {
	if (meters != nullptr) {
		meters(index, output, before, after);
	}
	int const pair = heardNow && !before.empty() ? pairs.pairOf(index) : TrackPairs::kNone;
	if (pair < 0) {
		return;
	}
	StereoSample* const to = window[pair].data();
	for (size_t i = 0; i < after.size(); i++) {
		// In 32 bits, wrapping as the mix itself does: what the track added, whatever the mix held.
		to[i].l = lshiftAndSaturate<kGainDoublings>(int32_t(uint32_t(after[i].l) - uint32_t(before[i].l)));
		to[i].r = lshiftAndSaturate<kGainDoublings>(int32_t(uint32_t(after[i].r) - uint32_t(before[i].r)));
	}
	rendered |= 1u << pair;
}
} // namespace

void follow(unsigned now) {
	if (now == pairsNow) {
		return;
	}
	if (pairsNow == 0) {
		meters = std::exchange(deluq::outputRenderedTap, tap);
	}
	else if (now == 0) {
		deluq::outputRenderedTap = std::exchange(meters, nullptr);
	}
	pairsNow = now;
	heardNow = false; // until the next render starts
	rendered = 0;
}

void songGone() {
	pairs.forget();
}

bool wanted() {
	return pairsNow != 0;
}

void renderStarts(bool heard) {
	if (pairsNow == 0) {
		return;
	}
	heardNow = heard;
	rendered = 0;
	std::array<TrackPairs::Track, TrackPairs::kMaxTracks> tracks;
	size_t count = 0;
	if (currentSong != nullptr) {
		for (Output const* output = currentSong->firstOutput; output != nullptr && count < tracks.size(); output = output->next) {
			tracks[count++] = {.id = output,
			                   .sounds = output->type == OutputType::SYNTH || output->type == OutputType::KIT
			                             || output->type == OutputType::AUDIO};
		}
	}
	pairs.update(currentSong, std::span{tracks}.first(count), pairsNow);
}

uint8_t firstOutputOf(int32_t index) {
	int const pair = pairsNow != 0 ? pairs.pairOf(index) : TrackPairs::kNone;
	return pair < 0 ? 0 : uint8_t(3 + 2 * pair);
}

void sent(size_t frames, size_t renderOffset) {
	TrackRing::Sources sources{};
	for (unsigned pair = 0; pair < pairsNow; pair++) {
		if ((rendered & (1u << pair)) != 0) {
			sources[pair] = &window[pair][renderOffset].l;
		}
	}
	// The engine's place in the ring has moved past them already.
	uint32_t const end = (AudioEngine::i2sTXBufferPos - uint32_t(uintptr_t(getTxBufferStart()))) / sizeof(StereoSample);
	host_audio::trackRing().write((end - uint32_t(frames)) & (SSI_TX_BUFFER_NUM_SAMPLES - 1), uint32_t(frames), sources);
}

} // namespace track_outputs
