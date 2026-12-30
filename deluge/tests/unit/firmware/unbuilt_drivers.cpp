// The hardware's drivers, which no host profile builds, as every profile has them (the common host library): the
// display's and CV's links, the debug serial port, pins, caches, USB audio and the USB host stack. Each
// function has the firmware's signature and fails the test which calls it (unbuilt.h); each variable has its type and
// the value its driver gives it. What a profile answers its own way is in its own files (CMakeLists.txt).
#include "drivers/usb/usb_audio.h"
<<<<<<< harness
#include "host_encoder_pins.h"
=======
#include "firmware_host.h"
#include "hid/encoders.h"
#include "io/debug/print.h"
>>>>>>> upstream e544c380685adef34a174eca2819447e463ff98d
#include "unbuilt.h"

extern "C" {
#include "RZA1/cache/cache.h"
#include "RZA1/cpu_specific.h"
#include "RZA1/gpio/gpio.h"
#include "RZA1/intc/devdrv_intc.h"
#include "RZA1/oled/oled_low_level.h"
#include "RZA1/uart/sio_char.h"
#include "RZA1/usb/r_usb_basic/r_usb_basic_if.h"
#include "RZA1/usb/r_usb_basic/src/hw/inc/r_usb_reg_access.h"
#include "RZA1/usb/r_usb_hmidi/src/inc/r_usb_hmidi.h"
#include "RZA1/usb/userdef/r_usb_hmidi_config.h"
#include "drivers/oled/oled.h"
#include "drivers/rspi/rspi.h"
#include "drivers/ssi/ssi.h"
#include "drivers/uart/uart.h"
}

// The names are the firmware's.
// NOLINTBEGIN(readability-identifier-naming)

// The USB host stack's, declared by the firmware where it uses them (midi_engine.cpp). Its send, and the mode, are each
// profile's own: the headless profile's sends to the board's USB MIDI ports (host_usb_midi.cpp), the others have none
// (unbuilt_usb_host.cpp).
extern "C" {
usb_regadr_t usb_hstd_get_usb_ip_adr(uint16_t ipno);
}

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
// The OLED's and CV's SPI link (drivers/rspi): the OLED's frames are the serial ports module's (serial_ports.cpp), the
// CV messages the host profile's (unbuilt_hardware.cpp, host_hardware.cpp). The CV outputs' DAC is on the same link.
// The host has none, and what's sent to it goes nowhere, as a device's settings reset sends each output's voltage
// (FlashStorage::resetSettings()).
void R_RSPI_SendBasic32(uint8_t /*channel*/, uint32_t /*data*/) {
}
void R_RSPI_WaitEnd(uint8_t /*channel*/) {
}

// The debug serial port (drivers/uart/uart.c). The PIC's and MIDI's serial ports are the serial ports module's
// (serial_ports.cpp). Its other prints are each profile's own: the headless profile's go nowhere (host_usb_midi.cpp),
// the others' stop the test (unbuilt_usb_host.cpp). This one, which only finding a sample's pitch prints with, goes
// nowhere in any.
void uartPrintlnFloat(float /*number*/) {
}

// The audio codec's DMA buffers (drivers/ssi/ssi.c) are the host profile's (unbuilt_engine_io.cpp,
// codec_ring.cpp).

// The timers' registers are the host's time's (host_time.cpp).
// The ADC's registers, whose reading never completes (host/RZA1/system/iodefine.h).
struct st_adc host_adc = {};

// The GPIO pins, interrupts and caches.
// An output pin, e.g. a gate output's, which a device's settings reset sets: the host has none.
void setOutputState(uint8_t /*p*/, uint8_t /*q*/, uint16_t /*state*/) {
}
void setPinAsOutput(uint8_t /*p*/, uint8_t /*q*/) {
}
// The encoders' pins (host_encoder_pins.h), and the jacks the firmware reads as it starts and every 100 ms (deluge.cpp's
// inputRoutine()): the audio goes out as a line out's, in stereo, to the host's sound card, and nothing is plugged
// into the mic or line in (the mic's detect pin is low when one is).
uint16_t readInput(uint8_t p, uint8_t q) {
	if (auto level = host_encoder_pins::read(p, q)) {
		return *level;
	}
	auto is = [p, q](Pin pin) { return pin.port == p && pin.pin == q; };
	return (is(LINE_OUT_DETECT_L) || is(LINE_OUT_DETECT_R) || is(MIC_DETECT)) ? 1 : 0;
}
void invalidate_range_all_caches(uintptr_t /*start*/, uintptr_t /*end*/) {
	unbuiltFirmware();
}

// USB audio (drivers/usb/usb_audio.cpp) and the USB host stack (RZA1/usb). No USB device is connected, so the host
// stack's endpoint table isn't read. What the running audio engine asks of USB audio is the host profile's
// (unbuilt_engine_io.cpp, host_engine_io.cpp).
// The MIDI engine's constructor asks for the USB controller's registers as the firmware starts. There are none.
usb_regadr_t usb_hstd_get_usb_ip_adr(uint16_t /*ipno*/) {
	return nullptr;
}
uint16_t g_usb_peri_connected = 0;
uint16_t g_usb_cstd_suspend_mode = USB_NORMAL_MODE;
uint16_t g_usb_hmidi_tmp_ep_tbl[USB_NUM_USBIP][MAX_NUM_USB_MIDI_DEVICES][(USB_EPL * 2) + 1] = {};
usb_utr_t* g_p_usb_pipe[USB_MAX_PIPE_NO + 1U] = {};
}

namespace deluge::usb_audio {
// An audio track monitoring a USB input asks which it is. With no computer connected every one is the first, as
// usb_audio.cpp resolves one the computer hasn't got, and that is silence (host_engine_io.cpp).
uint8_t resolveInput(uint8_t /*input*/) {
	return 0;
}
std::span<StereoSample> trackBus(uint8_t /*bus*/, size_t /*numSamples*/) {
	unbuiltFirmware();
}
// Unreached, as trackBus(): the song renders into these only while routingToTrackBuses, which is false on the host.
std::span<StereoSample> trackDestination(uint8_t /*routing*/, size_t /*numSamples*/) {
	unbuiltFirmware();
}
void mixToMonoChannel(uint8_t /*routing*/, std::span<const StereoSample> /*rendered*/) {
	unbuiltFirmware();
}
void mixReverbSend(uint8_t /*routing*/, std::span<const int32_t> /*send*/) {
	unbuiltFirmware();
}
bool directMonitoring = true;
OutputSource outputSource = OutputSource::MAIN_MIX;
bool routingToTrackBuses = false;
} // namespace deluge::usb_audio

<<<<<<< harness
// The encoders (hid/encoders.cpp) are the host profile's (unbuilt_encoders.cpp, or the firmware's own).
=======
// The debug port, which SysEx can ask to print to a MIDI cable (io/debug/print.cpp).
namespace Debug {
MIDICable* midiDebugCable = nullptr;
} // namespace Debug

// The encoders the firmware built here uses, whose file sets up their interrupts (hid/encoders.cpp).
namespace deluge::hid::encoders {
DetentedEncoder select;
ContinuousEncoder mod0;
ContinuousEncoder mod1;
ContinuousEncoder& modEncoderAt(size_t i) {
	static ContinuousEncoder* const table[] = {&mod0, &mod1};
	return *table[i];
}
} // namespace deluge::hid::encoders
>>>>>>> upstream e544c380685adef34a174eca2819447e463ff98d
// NOLINTEND(cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)
// NOLINTEND(readability-identifier-naming)
