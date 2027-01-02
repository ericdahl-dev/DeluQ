// The offline codec's rings are the rings' memory (../firmware/ring_memory.h), the same memory and layout as the Codec
// ring's (../firmware/codec_ring_tests.cpp checks that side): one place says how large the rings are and how they are
// aligned, for the bounce as for the sound card.
#include "CppUTest/TestHarness.h"
#include "ring_memory.h"
#include <cstdint>
#include <iterator>
extern "C" {
#include "drivers/ssi/ssi.h"
}

TEST_GROUP(OfflineCodecRings){};

TEST(OfflineCodecRings, AreTheRingsMemoryAlignedToItsSize) {
	namespace ring = host_audio::ring_memory;
	POINTERS_EQUAL(ring::tx, getTxBufferStart());
	POINTERS_EQUAL(ring::tx + SSI_TX_BUFFER_NUM_SAMPLES * NUM_MONO_OUTPUT_CHANNELS, getTxBufferEnd());
	POINTERS_EQUAL(ring::rx, getRxBufferStart());
	POINTERS_EQUAL(ring::rx + SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS, getRxBufferEnd());
	// The engine finds its room from the ring's addresses (ring_memory.h).
	CHECK_EQUAL(0u, (uintptr_t)getTxBufferStart() % (SSI_TX_BUFFER_NUM_SAMPLES * NUM_MONO_OUTPUT_CHANNELS * sizeof(int32_t)));
	// Where the DMA is, is the codec's own: inside the ring, on a frame.
	auto const place = (int32_t*)getTxBufferCurrentPlace() - getTxBufferStart();
	CHECK(place >= 0 && place < getTxBufferEnd() - getTxBufferStart());
	CHECK_EQUAL(0, place % NUM_MONO_OUTPUT_CHANNELS);
}

// The engine records the right input by reading stereo frames from one sample later (audio_engine.cpp, where it feeds
// the recorders), so the last frame's second sample is the one after the ring's end: read, though a mono recording
// doesn't use it. It must be in the ring's memory.
TEST(OfflineCodecRings, TheSampleAfterTheInputRingIsInItsMemory) {
	namespace ring = host_audio::ring_memory;
	int32_t const* const lastRight = getRxBufferEnd() - 1;
	CHECK(lastRight + NUM_MONO_INPUT_CHANNELS <= std::end(ring::rx));
}
