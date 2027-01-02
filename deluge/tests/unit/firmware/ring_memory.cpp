// The rings' memory (ring_memory.h), and its ends as drivers/ssi/ssi.c gives them to the firmware.
#include "ring_memory.h"
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}

namespace host_audio::ring_memory {
alignas(kTxBytes) int32_t tx[kTxSamples];
alignas(64) int32_t rx[kRxSamples + 1];
} // namespace host_audio::ring_memory

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
int32_t* getTxBufferStart() {
	return host_audio::ring_memory::tx;
}
int32_t* getTxBufferEnd() {
	return host_audio::ring_memory::tx + host_audio::ring_memory::kTxSamples;
}
int32_t* getRxBufferStart() {
	return host_audio::ring_memory::rx;
}
int32_t* getRxBufferEnd() {
	return host_audio::ring_memory::rx + host_audio::ring_memory::kRxSamples;
}
}
// NOLINTEND(readability-identifier-naming)
