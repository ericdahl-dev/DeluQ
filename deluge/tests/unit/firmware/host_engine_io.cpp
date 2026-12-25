// What the audio engine asks of the hardware it plays through, for the profiles that run it (engine, headless),
// answered as the hardware answers with nothing connected: no computer is connected over USB, so each USB input is
// silence. The codec's DMA buffers are codec_ring.cpp's; how full a serial port's TX buffer is, the serial ports
// module's (serial_ports.cpp).
#include "drivers/usb/usb_audio.h"
#include "definitions.h"
#include "track_outputs.h"

extern "C" {
#include "RZA1/uart/sio_char.h"
#include "drivers/ssi/ssi.h"
#include "drivers/uart/uart.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// USB audio (drivers/usb/usb_audio.cpp): no computer is connected over USB.
bool usbAudioActive(void) {
	return false;
}
}

namespace deluge::usb_audio {
uint8_t numInputs() {
	return 0;
}
bool multitrackActive() {
	return false;
}
bool receivingFromHost() {
	return false;
}
// The engine then says which frames have gone to the sound card, each time (sendToHost()): asked for while the card has
// outputs for the tracks (track_outputs.h). No computer is sent anything.
bool sendingToHost() {
	return track_outputs::wanted();
}
void startRender(bool routeTracks) {
	track_outputs::renderStarts(routeTracks);
}
void sendToHost(std::span<const StereoSample> frames, size_t renderOffset) {
	track_outputs::sent(frames.size(), renderOffset);
}
void fillInputRing(uint32_t /*rxPosition*/, size_t /*numSamples*/, size_t /*txQueued*/) {
}
// Once per audio routine, the streams' work: with no computer connected, neither stream is running, and the
// firmware's does nothing.
void afterRender() {
}
// With no computer connected, each USB input is silence: one ring the shape of the codec's RX ring, as usb_audio.cpp's.
namespace {
// NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)
int32_t silentInputRing[SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS] = {};
}
int32_t* getInputRingStart(uint8_t /*input*/) {
	return silentInputRing;
}
int32_t* getInputRingEnd(uint8_t input) {
	return getInputRingStart(input) + SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS;
}
int32_t* toInputRing(int32_t const* rxPosition, uint8_t input) {
	return getInputRingStart(input) + (rxPosition - getRxBufferStart());
}
} // namespace deluge::usb_audio
// NOLINTEND(readability-identifier-naming)
