// The Deluge's serial ports on the host (serial_ports.h): the PIC link and the MIDI port, every profile alike (the
// common host library). The firmware's own C functions and buffers for them are here, each function a one-line
// forward into the module.
#include "serial_ports.h"
#include "pic_protocol.h"
#include <array>
#include <cstdint>

extern "C" {
#include "RZA1/cpu_specific.h"
#include "RZA1/uart/sio_char.h"
#include "drivers/uart/uart.h"
}
#include "definitions.h"

// The firmware's TX buffers and their positions (drivers/uart/uart.c, RZA1/uart/sio_char.c): the firmware writes its
// bytes straight into them (bufferPICUart(), bufferMIDIUart(), PIC::send()).
// NOLINTBEGIN(readability-identifier-naming,cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
struct UartItem uartItems[NUM_UART_ITEMS] = {};
char midiTxBuffer[MIDI_TX_BUFFER_SIZE] = {};
uint8_t picTxBuffer[PIC_TX_BUFFER_SIZE] = {};
}
// NOLINTEND(readability-identifier-naming,cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)

namespace serial_ports {
namespace {

constexpr uint8_t kHostPicVersion = 1; ///< The version the host's PIC reports (deluge.cpp shows it in a menu)

/// A few bytes the firmware's thread both puts in and takes out: what the PIC chip answers.
class Replies {
public:
	void push(uint8_t byte) {
		if (count_ < bytes_.size()) {
			bytes_[(head_ + count_++) % bytes_.size()] = byte;
		}
	}
	bool pop(uint8_t& byte) {
		if (count_ == 0) {
			return false;
		}
		byte = bytes_[head_];
		head_ = (head_ + 1) % bytes_.size();
		count_--;
		return true;
	}

private:
	std::array<uint8_t, 16> bytes_{};
	size_t head_ = 0;
	size_t count_ = 0;
};

/// One serial port item. Called from the firmware's thread only.
class Port {
public:
	Port(int item, uint8_t* tx, size_t txSize) : item_(item), tx_(tx), txSize_(txSize) {}

	/// The firmware's flush: what it has written since the last one is sent.
	void flush() {
		uint16_t const end = uartItems[item_].txBufferWritePos;
		for (uint16_t at = flushed_; at != end; at = (at + 1) & (txSize_ - 1)) {
			if (item_ == UART_ITEM_PIC && framer_.startsMessage(tx_[at])) {
				playThePicChip(tx_[at]);
			}
		}
		flushed_ = end;
		uartItems[item_].txBufferReadPos = end; // Nothing is connected: it's gone at once
	}

	bool getChar(char* readData) {
		uint8_t byte = 0;
		if (!replies_.pop(byte)) {
			return false;
		}
		*readData = static_cast<char>(byte);
		return true;
	}

private:
	/// What the Deluge's PIC chip answers of itself, whatever is plugged in.
	void playThePicChip(uint8_t message) {
		if (message == pic_protocol::kRequestFirmwareVersion) {
			replies_.push(pic_protocol::kFirmwareVersionNext);
			replies_.push(kHostPicVersion | pic_protocol::kOledPresent);
			replies_.push(pic_protocol::kUnknownBreak);
		}
	}

	int item_;
	uint8_t* tx_;
	size_t txSize_;
	uint16_t flushed_ = 0; ///< The write position at the last flush
	pic_protocol::Framer framer_;
	Replies replies_;
};

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
std::array<Port, NUM_UART_ITEMS> ports{
    Port{UART_ITEM_PIC, picTxBuffer, PIC_TX_BUFFER_SIZE},
    Port{UART_ITEM_MIDI, reinterpret_cast<uint8_t*>(midiTxBuffer), MIDI_TX_BUFFER_SIZE}, // NOLINT
};

} // namespace
} // namespace serial_ports

// The firmware's functions (drivers/uart/uart.h), each a forward into the module.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
uint8_t uartGetChar(int32_t item, char* readData) {
	return serial_ports::ports[item].getChar(readData) ? 1 : 0;
}
uint32_t* uartGetCharWithTiming(int32_t /*timingCaptureItem*/, char* /*readData*/) {
	return nullptr;
}
void uartPutCharBack(int32_t /*item*/) {
}
void uartFlushIfNotSending(int32_t item) {
	serial_ports::ports[item].flush();
}
int32_t uartGetTxBufferFullnessByItem(int32_t /*item*/) {
	return 0;
}
int32_t uartGetTxBufferSpace(int32_t item) {
	// The two buffers are the same size, for now.
	return item == UART_ITEM_MIDI ? MIDI_TX_BUFFER_SIZE : PIC_TX_BUFFER_SIZE; // NOLINT(bugprone-branch-clone)
}
}
// NOLINTEND(readability-identifier-naming)
