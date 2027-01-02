// The rings' memory: the SSI's TX and RX DMA rings as the firmware has them (drivers/ssi/ssi.h), and where they begin
// and end (getTxBufferStart() and the three like it, which ring_memory.cpp gives the firmware). One layout for every
// codec that the engine renders into: the Codec ring (codec_ring.h), whose player offers the TX ring to a card, and
// the offline codec (host_audio_offline.h), which takes what the engine renders with no card. Where the DMA is in
// them (getTxBufferCurrentPlace(), getRxBufferCurrentPlace()) is each codec's own.
//
// Nothing here is counted, locked or allocated: static memory, and four functions that return its addresses.
#pragma once
#include "definitions.h"
#include <cstddef>
#include <cstdint>

namespace host_audio::ring_memory {
inline constexpr unsigned kOutChannels = NUM_MONO_OUTPUT_CHANNELS; ///< The TX ring's: L, R
inline constexpr unsigned kInChannels = NUM_MONO_INPUT_CHANNELS;   ///< The RX ring's
inline constexpr uint32_t kTxFrames = SSI_TX_BUFFER_NUM_SAMPLES;
inline constexpr uint32_t kRxFrames = SSI_RX_BUFFER_NUM_SAMPLES;
inline constexpr size_t kTxSamples = size_t{kTxFrames} * kOutChannels;
inline constexpr size_t kRxSamples = size_t{kRxFrames} * kInChannels;
inline constexpr size_t kTxBytes = kTxSamples * sizeof(int32_t);

// The TX ring is aligned to its own size. The engine profile (RenderSpike) doesn't run AudioEngine::init(), so the
// engine's ring position stays 0, and the audio routine finds as many samples to render as the ring's address is into
// its own size: none when aligned. At 64 it rendered or not by where the linker put the ring: adding the host time
// module moved it, and an audio routine reached while RenderSpike sets up its instruments rendered and wrote through
// the null position.
// Hidden: the two codecs reach them as they reached their own, with no table of addresses between, also in a
// position-independent build.
alignas(kTxBytes) extern int32_t tx[kTxSamples] __attribute__((visibility("hidden")));
/// Silent in every codec so far: no input yet. One sample more than the ring, always 0: the engine feeds a recording of
/// the right input as stereo frames from one sample later, so it reads the one after the ring's end (and doesn't use it).
alignas(64) extern int32_t rx[kRxSamples + 1] __attribute__((visibility("hidden")));
} // namespace host_audio::ring_memory
