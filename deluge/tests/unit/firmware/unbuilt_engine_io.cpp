// What the audio engine asks of the hardware it plays through, for the instrument profile, which builds no audio
// engine (unbuilt_audio.cpp): the codec's DMA buffers and USB audio. Each function has the firmware's signature and
// fails the test which calls it (unbuilt.h), but whether a USB audio session is active, which a test may set. The
// profiles that run the engine answer as the hardware does with nothing connected (host_engine_io.cpp,
// codec_ring.cpp).
#include "drivers/usb/usb_audio.h"
#include "firmware_host.h"
#include "unbuilt.h"

extern "C" {
#include "RZA1/uart/sio_char.h"
#include "drivers/ssi/ssi.h"
#include "drivers/uart/uart.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// The audio codec's DMA buffers (drivers/ssi/ssi.c).
void* getTxBufferCurrentPlace() {
	unbuiltFirmware();
}
void* getRxBufferCurrentPlace() {
	unbuiltFirmware();
}
int32_t* getTxBufferStart() {
	unbuiltFirmware();
}
int32_t* getTxBufferEnd() {
	unbuiltFirmware();
}
int32_t* getRxBufferStart() {
	unbuiltFirmware();
}
int32_t* getRxBufferEnd() {
	unbuiltFirmware();
}
// USB audio (drivers/usb/usb_audio.cpp). A USB audio session is active only while a host has started one: none has,
// unless a test starts a multitrack one (firmware_host.h).
bool usbAudioActive(void) {
	return firmware_host::usbMultitrackSession();
}
}

namespace deluge::usb_audio {
uint8_t numInputs() {
	unbuiltFirmware();
}
bool multitrackActive() {
	return firmware_host::usbMultitrackSession();
}
bool receivingFromHost() {
	unbuiltFirmware();
}
bool sendingToHost() {
	unbuiltFirmware();
}
void startRender(bool /*routeTracks*/) {
	unbuiltFirmware();
}
void sendToHost(std::span<const StereoSample> /*frames*/, size_t /*renderOffset*/) {
	unbuiltFirmware();
}
void fillInputRing(uint32_t /*rxPosition*/, size_t /*numSamples*/, size_t /*txQueued*/) {
	unbuiltFirmware();
}
void afterRender() {
	unbuiltFirmware();
}
int32_t* getInputRingStart(uint8_t /*input*/) {
	unbuiltFirmware();
}
int32_t* getInputRingEnd(uint8_t /*input*/) {
	unbuiltFirmware();
}
int32_t* toInputRing(int32_t const* /*rxPosition*/, uint8_t /*input*/) {
	unbuiltFirmware();
}
} // namespace deluge::usb_audio
// NOLINTEND(readability-identifier-naming)
