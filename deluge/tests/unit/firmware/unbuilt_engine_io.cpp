// What the audio engine asks of the hardware it plays through, for the instrument profile, which builds no audio
// engine (unbuilt_audio.cpp): the codec's DMA buffers, how full a serial port's TX buffer is, and USB audio. Each
// function has the firmware's signature and fails the test which calls it (unbuilt.h). The profiles that run the
// engine answer as the hardware does with nothing connected (host_engine_io.cpp, host_audio_alsa.cpp).
#include "drivers/usb/usb_audio.h"
#include "unbuilt.h"

extern "C" {
#include "RZA1/uart/sio_char.h"
#include "drivers/ssi/ssi.h"
#include "drivers/uart/uart.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
// The serial ports (drivers/uart/uart.c).
int32_t uartGetTxBufferFullnessByItem(int32_t /*item*/) {
	unbuiltFirmware();
}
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
// USB audio (drivers/usb/usb_audio.cpp).
bool usbAudioActive(void) {
	unbuiltFirmware();
}
}

namespace deluge::usb_audio {
uint8_t numInputs() {
	unbuiltFirmware();
}
bool multitrackActive() {
	unbuiltFirmware();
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
void fillInputRing(uint32_t /*rxPosition*/, size_t /*numSamples*/, size_t /*txQueued*/) {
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
