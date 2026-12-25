// The Deluge's serial ports on the host (serial_ports.h): the PIC link and the MIDI port, every profile alike (the
// common host library). The firmware's own C functions and buffers for them are here, each function a one-line
// forward into the module.
#include "serial_ports.h"
#include "pic_protocol.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

extern "C" {
#include "RZA1/cpu_specific.h"
#include "RZA1/oled/oled_low_level.h"
#include "RZA1/uart/sio_char.h"
#include "drivers/oled/oled.h"
#include "drivers/uart/uart.h"
}
#include "definitions.h"

// The firmware's TX buffers and their positions (drivers/uart/uart.c, RZA1/uart/sio_char.c): the firmware writes its
// bytes straight into them (bufferPICUart(), bufferMIDIUart(), PIC::send()).
// NOLINTBEGIN(readability-identifier-naming,cppcoreguidelines-avoid-c-arrays)
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
extern "C" {
struct UartItem uartItems[NUM_UART_ITEMS] = {};
char midiTxBuffer[MIDI_TX_BUFFER_SIZE] = {};
uint8_t picTxBuffer[PIC_TX_BUFFER_SIZE] = {};
// The OLED's frame queue and its select over the PIC link (drivers/oled/oled.c, RZA1/oled/oled_low_level.c): frames
// are copied as they're queued, so the queue stays empty, the bus free, and no acknowledgement is ever awaited.
volatile uint8_t oledFrameQueueReadPos = 0;
uint8_t oledFrameQueueWritePos = 0;
volatile bool spiBusCurrentlySending = false;
int oledWaitingForMessage = OLED_MESSAGE_NONE;
}
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
// NOLINTEND(readability-identifier-naming,cppcoreguidelines-avoid-c-arrays)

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
	size_t size() const { return count_; }

private:
	std::array<uint8_t, 16> bytes_{};
	size_t head_ = 0;
	size_t count_ = 0;
};

/// Bytes on their way to the firmware: the far end puts them in, the firmware's thread takes them out.
class RxQueue {
public:
	bool push(uint8_t byte) {
		uint32_t const tail = tail_.load(std::memory_order_relaxed);
		if (tail - head_.load(std::memory_order_acquire) == bytes_.size()) {
			return false;
		}
		bytes_[tail % bytes_.size()] = byte;
		tail_.store(tail + 1, std::memory_order_release);
		return true;
	}
	bool pop(uint8_t& byte) {
		uint32_t head = head_.load(std::memory_order_relaxed);
		uint32_t const discardTo = discardTo_.load(std::memory_order_acquire);
		if (static_cast<int32_t>(discardTo - head) > 0) {
			head = discardTo; // Queued by a plug since unplugged: never read
		}
		if (head == tail_.load(std::memory_order_acquire)) {
			head_.store(head, std::memory_order_release);
			return false;
		}
		byte = bytes_[head % bytes_.size()];
		head_.store(head + 1, std::memory_order_release);
		return true;
	}

	/// The firmware's thread: the nth byte waiting to be read, or -1.
	int peek(size_t n) const {
		uint32_t const at = taken() + uint32_t(n);
		return static_cast<int32_t>(tail_.load(std::memory_order_acquire) - at) > 0 ? bytes_[at % bytes_.size()] : -1;
	}

	/// The firmware's thread: how many wait to be read.
	size_t size() const { return tail_.load(std::memory_order_acquire) - taken(); }

	/// The firmware's thread: how many have been read, ever, or dropped with their plug.
	uint32_t taken() const {
		uint32_t const head = head_.load(std::memory_order_relaxed);
		uint32_t const discardTo = discardTo_.load(std::memory_order_acquire);
		return static_cast<int32_t>(discardTo - head) > 0 ? discardTo : head;
	}
	/// The far end: how many it has queued, ever.
	uint32_t queued() const { return tail_.load(std::memory_order_relaxed); }

	/// The far end, as it unplugs: what it queued and the firmware hasn't read is dropped. Bytes a later plug queues
	/// are after this point, so the firmware's thread can't drop them by mistake.
	void discardQueued() { discardTo_.store(tail_.load(std::memory_order_relaxed), std::memory_order_release); }

private:
	std::array<uint8_t, 256> bytes_{}; // A power of 2, so positions may wrap at 32 bits
	std::atomic<uint32_t> head_{0};
	std::atomic<uint32_t> tail_{0};
	std::atomic<uint32_t> discardTo_{0}; ///< The firmware's reads skip what's before this
};

/// The firmware's TX buffer for a serial port item, which it writes its bytes into.
uint8_t const* txBuffer(int item) {
	return item == UART_ITEM_PIC ? picTxBuffer : reinterpret_cast<uint8_t const*>(midiTxBuffer); // NOLINT
}
/// Its size, a power of 2.
constexpr uint32_t txSize(int item) {
	return item == UART_ITEM_PIC ? PIC_TX_BUFFER_SIZE : MIDI_TX_BUFFER_SIZE;
}
static_assert((PIC_TX_BUFFER_SIZE & (PIC_TX_BUFFER_SIZE - 1)) == 0
                  && (MIDI_TX_BUFFER_SIZE & (MIDI_TX_BUFFER_SIZE - 1)) == 0,
              "The TX tap counts bytes in 32 bits, so each ring's size must divide 2^32");

/// One serial port item. The TX tap is the firmware's own TX buffer: a flush publishes how far the firmware has
/// sent, and the far end drains from there, so the space the firmware's own formula gives is what the far end hasn't
/// drained. Positions are counted in bytes since start-up, 32 bits wide; byte n is at n % size in the ring.
class Port {
public:
	constexpr explicit Port(int item) : item_(item) {}

	// The firmware's side: its thread only.

	/// The firmware's flush: what it has written since the last one is sent. The write position is 16 bits within the
	/// ring, so this sees everything since the last flush only if that's less than a ring; the firmware's own space
	/// check keeps it so (it waits or drops a message rather than write into bytes not yet sent).
	void flush() {
		uint32_t const mask = txSize(item_) - 1;
		uint16_t const end = uartItems[item_].txBufferWritePos;
		uint32_t const newBytes = (end - flushed_) & mask;
		uint8_t const* tx = txBuffer(item_);
		for (uint32_t i = 0; i < newBytes; i++) {
			uint8_t const byte = tx[(flushed_ + i) & mask];
			if (item_ == UART_ITEM_PIC && framer_.startsMessage(byte)) {
				playThePicChip(byte);
			}
		}
		flushed_ += newBytes;
		published_.store(flushed_, std::memory_order_release);
	}

	/// How many bytes are waiting to send: the firmware's own formula, with the read position where the far end has
	/// drained to. With nothing connected, what's written is gone at once.
	int32_t fullness() {
		uint32_t const mask = txSize(item_) - 1;
		UartItem& u = uartItems[item_];
		if (!plugged_.load(std::memory_order_acquire)) {
			u.txBufferReadPos = u.txBufferWritePos;
		}
		else {
			// Only the last mask bytes flushed are still in the ring: anything before was written over, drained or not.
			// Taken from the latest flush, the floor is never more than a ring behind, so ahead() (which compares within
			// 2^31) holds however far the 32-bit counts have wrapped.
			uint32_t const drained = drained_.load(std::memory_order_acquire);
			uint32_t const floor = flushed_ - mask;
			u.txBufferReadPos = ahead(floor, drained) ? floor & mask : drained & mask;
		}
		return (u.txBufferWritePos - u.txBufferReadPos) & mask;
	}

	/// The firmware's read: a byte it put back first, then the PIC chip's own answers, then what the far end queued.
	bool getChar(char* readData) {
		skipForgotten();
		uint8_t byte = 0;
		if (putBack_) {
			putBack_ = false;
			byte = lastRead_;
		}
		else if (!replies_.pop(byte) && !rx_.pop(byte)) {
			return false;
		}
		lastRead_ = byte;
		*readData = static_cast<char>(byte);
		follow(byte);
		return true;
	}
	/// Whether the next byte begins what setPicGate()'s gate is asked about.
	bool gated() {
		skipForgotten();
		if (putBack_ || nextIsRelease_ || replies_.size() > 0) {
			return false;
		}
		int const next = rx_.peek(0);
		return next == pic_protocol::kNextPadOff || (next >= pic_protocol::kPadsEnd && next < pic_protocol::kButtonsEnd);
	}
	/// picNext()'s and picTaken()'s.
	PicEvent next() {
		skipForgotten();
		if (putBack_) {
			return eventOf(lastRead_, nextIsRelease_);
		}
		if (replies_.size() > 0) {
			return PicEvent::other;
		}
		int const first = rx_.peek(0);
		if (first < 0) {
			return PicEvent::none;
		}
		if (nextIsRelease_ || first != pic_protocol::kNextPadOff) {
			return eventOf(uint8_t(first), nextIsRelease_);
		}
		int const second = rx_.peek(1);
		return second < 0 ? PicEvent::none : eventOf(uint8_t(second), true);
	}
	PicTaken taken() const { return taken_; }
	/// forgetPresses()'s. A press it put back is dropped too; its release is not, as the firmware may have it down already.
	void forgetPresses() {
		forgetUntil_ = rx_.queued();
		forgetting_ = true;
		if (putBack_ && !nextIsRelease_ && lastRead_ < pic_protocol::kButtonsEnd) {
			putBack_ = false;
		}
	}
	/// How many of the PIC chip's own answers wait to be read.
	size_t repliesWaiting() const { return replies_.size(); }

	/// How many bytes getChar() has to read.
	size_t waiting() const { return (putBack_ ? 1 : 0) + replies_.size() + rx_.size(); }

	/// How many of the far end's bytes it is done with. One put back isn't, wherever it came from.
	uint32_t read() const { return rx_.taken() - (putBack_ ? 1 : 0); }

	/// The firmware puts back the byte it just read. One byte only, as on the Deluge: a flag, not a stack, so putting
	/// back twice without a read between reads that byte again once.
	void putCharBack() {
		putBack_ = true;
		taken_ = takenBefore_;
		nextIsRelease_ = wasRelease_;
	}

	// The far end's side: the plug's thread only. It never writes uartItems or the TX rings: ThreadTests' suppressions
	// (tests/threads/tsan.supp) hide every race on them, so a write from here would go unreported.

	/// False if it was already plugged. Only one Plug gets it, even if two threads plug at once.
	bool plug() {
		bool expected = false;
		if (!plugged_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
			return false;
		}
		drained_.store(published_.load(std::memory_order_acquire), std::memory_order_release);
		return true;
	}
	void unplug() {
		rx_.discardQueued();
		plugged_.store(false, std::memory_order_release);
	}
	/// How many bytes the far end has queued, ever.
	uint32_t queued() const { return rx_.queued(); }
	bool plugged() const { return plugged_.load(std::memory_order_acquire); }

	/// Tests only, unplugged: as if bytesSent bytes had been flushed and drained.
	void startPositionsAt(uint32_t bytesSent) {
		uint32_t const mask = txSize(item_) - 1;
		uartItems[item_].txBufferWritePos = bytesSent & mask;
		uartItems[item_].txBufferReadPos = bytesSent & mask;
		flushed_ = bytesSent;
		published_.store(bytesSent, std::memory_order_release);
		drained_.store(bytesSent, std::memory_order_release);
	}

	Moved exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware) {
		Moved moved{};
		while (moved.queued < toFirmware.size() && rx_.push(toFirmware[moved.queued])) {
			moved.queued++;
		}
		uint32_t const mask = txSize(item_) - 1;
		uint32_t from = drained_.load(std::memory_order_relaxed);
		uint32_t const published = published_.load(std::memory_order_acquire);
		uint32_t const floor = writtenOverBefore(published);
		if (ahead(floor, from)) {
			moved.lost += floor - from;
			from = floor;
		}
		size_t n = std::min<size_t>(ahead(published, from) ? published - from : 0, fromFirmware.size());
		uint8_t const* tx = txBuffer(item_);
		for (size_t i = 0; i < n; i++) {
			fromFirmware[i] = tx[(from + i) & mask];
		}
		// Written over while being copied: those bytes are lost, not drained. As in a seqlock's reader, the fence keeps
		// the copy's reads before the positions' reads that judge it. The firmware writes its ring and write position
		// with plain stores (sio_char.h), so these reads race with them, formally a data race; a byte is judged by the
		// positions read after it, which is what catches it on the hardware the host runs on.
		std::atomic_thread_fence(std::memory_order_acquire);
		uint32_t const floorAfter = writtenOverBefore(published_.load(std::memory_order_relaxed));
		if (ahead(floorAfter, from)) {
			size_t const overwritten = std::min<size_t>(floorAfter - from, n);
			std::copy(fromFirmware.begin() + overwritten, fromFirmware.begin() + n, fromFirmware.begin());
			moved.lost += overwritten;
			n -= overwritten;
			from += overwritten;
		}
		moved.drained = n;
		drained_.store(from + n, std::memory_order_release);
		return moved;
	}

private:
	/// Whether byte position a is after b, in positions that wrap at 32 bits.
	static bool ahead(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

	/// The far end's side: bytes before this position may have been written over, given what the firmware has flushed
	/// (published) and its write position now, which runs ahead of the flush by what it has written since. The byte at
	/// the write position may be mid-write, hence a ring less one. Not caught: writes that lap the ring between two
	/// flushes (the write position then looks behind by whole rings), which the firmware's own space check prevents.
	uint32_t writtenOverBefore(uint32_t published) const {
		uint32_t const mask = txSize(item_) - 1;
		uint16_t const writePos =
		    std::atomic_ref<uint16_t>(uartItems[item_].txBufferWritePos).load(std::memory_order_relaxed);
		return published + ((writePos - published) & mask) - mask;
	}

	/// Takes what forgetPresses() dropped from the front of what the far end queued.
	void skipForgotten() {
		while (!putBack_ && !nextIsRelease_ && rx_.size() > 0) {
			int const first = rx_.peek(0);
			bool const release = first == pic_protocol::kNextPadOff;
			int const what = release ? rx_.peek(1) : first;
			if (what < 0 || what >= pic_protocol::kButtonsEnd) {
				return;
			}
			bool const old = forgetting_ && ahead(forgetUntil_, rx_.taken());
			forgetting_ = old;
			if (release ? !forgotten_[size_t(what)] : !old) {
				forgotten_[size_t(what)] = false; // Pressed afresh, or let go
				return;
			}
			forgotten_[size_t(what)] = !release;
			uint8_t byte = 0;
			rx_.pop(byte);
			if (release) {
				rx_.pop(byte);
			}
		}
	}

	static PicEvent eventOf(uint8_t byte, bool release) {
		if (byte >= pic_protocol::kPadsEnd) {
			return PicEvent::other;
		}
		return release ? PicEvent::padRelease : PicEvent::padPress;
	}
	/// The events in the bytes read (the PIC's port; meaningless, and unread, on the other).
	void follow(uint8_t byte) {
		takenBefore_ = taken_;
		wasRelease_ = nextIsRelease_;
		nextIsRelease_ = !wasRelease_ && byte == pic_protocol::kNextPadOff;
		if (!nextIsRelease_) {
			taken_ = {taken_.count + 1, eventOf(byte, wasRelease_)};
		}
	}

	/// What the Deluge's PIC chip answers of itself, whatever is plugged in.
	void playThePicChip(uint8_t message) {
		if (message == pic_protocol::kRequestFirmwareVersion) {
			replies_.push(pic_protocol::kFirmwareVersionNext);
			replies_.push(kHostPicVersion | pic_protocol::kOledPresent);
			replies_.push(pic_protocol::kUnknownBreak);
		}
	}

	int item_;
	// The firmware's thread's
	uint32_t flushed_ = 0; ///< Bytes flushed since start-up
	pic_protocol::Framer framer_;
	Replies replies_;
	uint8_t lastRead_ = 0;
	bool putBack_ = false;
	bool nextIsRelease_ = false; ///< The last byte read said the next one is a release
	PicTaken taken_;
	bool wasRelease_ = false; ///< Both as they were before the last byte read, for one put back
	PicTaken takenBefore_;
	bool forgetting_ = false;  ///< Whether presses before forgetUntil_ may still wait
	uint32_t forgetUntil_ = 0; ///< As RxQueue::queued() counts
	std::bitset<pic_protocol::kButtonsEnd> forgotten_; ///< Pads and buttons whose press was dropped, not yet let go
	// Shared
	RxQueue rx_; ///< What the far end queued for the firmware to read
	std::atomic<uint32_t> published_{0}; ///< flushed_, for the far end
	std::atomic<uint32_t> drained_{0};   ///< Bytes the far end has drained
	std::atomic<bool> plugged_{false};
	static_assert(std::atomic<uint32_t>::is_always_lock_free && std::atomic<bool>::is_always_lock_free
	              && std::atomic_ref<uint16_t>::is_always_lock_free);
};

/// The OLED's latest frame, from the firmware's thread to the PIC's plug's: a triple buffer, so neither side waits.
class FrameSlot {
public:
	/// The firmware's thread: a frame it queued, copied.
	void put(uint8_t const* image) {
		std::copy_n(image, frames_[back_].size(), frames_[back_].begin());
		back_ = middle_.exchange(back_ | kFresh, std::memory_order_acq_rel) & kIndex;
	}
	/// The plug's thread: the latest frame put since the last take, if any.
	bool take(OledFrame& frame) {
		if ((middle_.load(std::memory_order_acquire) & kFresh) == 0) {
			return false;
		}
		front_ = middle_.exchange(front_, std::memory_order_acq_rel) & kIndex;
		frame = frames_[front_];
		return true;
	}
	/// The plug's thread, as it plugs in: frames put before are no longer the latest.
	void forget() { middle_.fetch_and(kIndex, std::memory_order_acq_rel); }

private:
	static constexpr uint8_t kIndex = 3;
	static constexpr uint8_t kFresh = 4;
	std::array<OledFrame, 3> frames_{};
	uint8_t back_ = 0;
	std::atomic<uint8_t> middle_{1};
	uint8_t front_ = 2;
	static_assert(std::atomic<uint8_t>::is_always_lock_free);
};

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
constinit FrameSlot oledFrames;
constinit std::array<Port, NUM_UART_ITEMS> ports{Port{UART_ITEM_PIC}, Port{UART_ITEM_MIDI}};

// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

std::atomic<void (*)(uint8_t)> picByteHook{nullptr}; // setPicByteHook()'s
std::atomic<bool (*)()> picGate{nullptr};            // setPicGate()'s

Port& port(Item item) {
	return ports[item == Item::pic ? UART_ITEM_PIC : UART_ITEM_MIDI];
}

/// The firmware queues an OLED frame: copied at once if the PIC is plugged, else gone, as with no OLED.
void enqueueOledFrame(uint8_t const* image) {
	if (ports[UART_ITEM_PIC].plugged()) {
		oledFrames.put(image);
	}
}

} // namespace

Plug::Plug(Item item) : item_(item) {
	if (!port(item).plug()) {
		// A test's mistake, maybe off the test's thread, where FAIL() can't report it: stop here.
		std::fputs("A serial port item was plugged while already plugged\n", stderr);
		std::abort();
	}
	if (item == Item::pic) {
		oledFrames.forget();
	}
}
Plug::~Plug() {
	port(item_).unplug();
}
Moved Plug::exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware) {
	return port(item_).exchange(toFirmware, fromFirmware);
}
uint32_t Plug::queuedBytes() const {
	return port(item_).queued();
}
bool Plug::takeFrame(OledFrame& frame) {
	return item_ == Item::pic && oledFrames.take(frame);
}

size_t picRepliesWaiting() {
	return ports[UART_ITEM_PIC].repliesWaiting();
}

size_t picBytesWaiting() {
	return ports[UART_ITEM_PIC].waiting();
}

uint32_t picBytesRead() {
	return ports[UART_ITEM_PIC].read();
}

void setPicByteHook(void (*hook)(uint8_t byte)) {
	picByteHook.store(hook, std::memory_order_relaxed);
}

void forgetPresses() {
	ports[UART_ITEM_PIC].forgetPresses();
}

void setPicGate(bool (*gate)()) {
	picGate.store(gate, std::memory_order_relaxed);
}

PicEvent picNext() {
	return ports[UART_ITEM_PIC].next();
}

PicTaken picTaken() {
	return ports[UART_ITEM_PIC].taken();
}

void startPositionsAt(Item item, uint32_t bytesSent) {
	if (port(item).plugged()) {
		std::fputs("startPositionsAt() needs the serial port item unplugged\n", stderr);
		std::abort();
	}
	port(item).startPositionsAt(bytesSent);
}

} // namespace serial_ports

// The firmware's functions (drivers/uart/uart.h), each a forward into the module.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
uint8_t uartGetChar(int32_t item, char* readData) {
	if (auto* const gate = serial_ports::picGate.load(std::memory_order_relaxed);
	    gate != nullptr && item == UART_ITEM_PIC && serial_ports::ports[item].gated() && !gate()) {
		return 0;
	}
	if (!serial_ports::ports[item].getChar(readData)) {
		return 0;
	}
	if (auto* const hook = serial_ports::picByteHook.load(std::memory_order_relaxed);
	    hook != nullptr && item == UART_ITEM_PIC) {
		hook(static_cast<uint8_t>(*readData));
	}
	return 1;
}
// The MIDI port's only timing capture item (cpu_specific.h). The host captures no arrival time yet: each byte reads 0.
// For pv7czb8k (host time): the arrival time is the host clock's count when the far end queued the byte, so it belongs
// beside each byte in the RX queue, stamped in exchange() and returned here.
uint32_t* uartGetCharWithTiming(int32_t /*timingCaptureItem*/, char* readData) {
	static uint32_t arrivalTime = 0;
	return serial_ports::ports[UART_ITEM_MIDI].getChar(readData) ? &arrivalTime : nullptr;
}
void uartPutCharBack(int32_t item) {
	serial_ports::ports[item].putCharBack();
}
void uartFlushIfNotSending(int32_t item) {
	serial_ports::ports[item].flush();
}
int32_t uartGetTxBufferFullnessByItem(int32_t item) {
	return serial_ports::ports[item].fullness();
}
// The firmware's own formula (uart.c), less its wait for the OLED's select, which never starts on the host.
int32_t uartGetTxBufferSpace(int32_t item) {
	return serial_ports::txSize(item) - uartGetTxBufferFullnessByItem(item);
}

// The OLED's link (drivers/oled/oled.h, RZA1/oled/oled_low_level.h).
void enqueueOLEDFrame(const uint8_t* image) {
	serial_ports::enqueueOledFrame(image);
}
// Nothing to service: no transfer is ever in flight.
void oledRoutine() {
}
// Never called: the firmware reads an acknowledgement only when one is awaited (deluge.cpp).
void oledAcknowledgementReceived(uint8_t /*message*/) {
}
}
// NOLINTEND(readability-identifier-naming)
