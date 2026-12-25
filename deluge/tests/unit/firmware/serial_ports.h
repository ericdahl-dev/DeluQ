// The Deluge's serial ports on the host: the PIC link (pads, buttons, LEDs, the OLED's select and acknowledgements)
// and the MIDI port, one module for every host profile. The firmware reaches it through its own C functions
// (drivers/uart/uart.h), defined in serial_ports.cpp; the module plays the PIC chip's own answers, e.g. its version
// at start-up, whatever is connected.
//
// What's at the far end of a serial port item is whoever holds its Plug: nothing (no Plug, the nothing-connected
// adapter: what the firmware sends goes nowhere at once and nothing arrives), a test peer, or the surface adapter
// (surface::Link). A Plug is used from one thread, which needn't be the firmware's; the firmware's side never blocks
// or allocates.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace serial_ports {

/// A serial port item (cpu_specific.h's UART_ITEM_*; UART_ITEM_PIC_PADS and _INDICATORS are the PIC's).
enum class Item { pic, midi };

/// An OLED frame as the firmware queues it (enqueueOLEDFrame()): 128x48, 6 rows of 128 bytes, bit n of a byte the nth
/// pixel down.
using OledFrame = std::array<uint8_t, 768>;

/// What one exchange() moved.
struct Moved {
	size_t queued;  ///< Bytes of toFirmware queued for the firmware to read; the rest didn't fit
	size_t drained; ///< Bytes the firmware sent, drained from its TX buffer into fromFirmware
	size_t lost;    ///< Bytes the firmware sent that were overwritten before they were drained
};

/// The far end of one serial port item, while it lives. Plugging an item already plugged fails the test.
class Plug {
public:
	explicit Plug(Item item);
	~Plug();
	Plug(Plug const&) = delete;
	Plug& operator=(Plug const&) = delete;
	Plug(Plug&&) = delete;
	Plug& operator=(Plug&&) = delete;

	/// Queues bytes for the firmware to read and drains, through the TX tap, what the firmware has flushed since the
	/// last exchange, as much as fits in fromFirmware, in order. Never blocks.
	Moved exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware);

	/// How many bytes for the firmware have been queued, ever, those of plugs before this one too: a place in what it reads,
	/// which it has reached once picBytesRead() is as many. 32 bits, which wrap: compared by their difference.
	[[nodiscard]] uint32_t queuedBytes() const;

	/// The PIC's plug only: the latest OLED frame the firmware queued since the last take, if any. The OLED is on the
	/// PIC link (its select, deselect and acknowledgements are PIC bytes), but its frames aren't serial bytes: the
	/// module copies each as the firmware queues it, so the firmware never waits on the OLED's select over the link.
	bool takeFrame(OledFrame& frame);

private:
	Item item_;
};

/// How many bytes of the PIC chip's own answers wait for the firmware to read (its thread only). Start-up checks its
/// version request was answered before it reads the answer.
size_t picRepliesWaiting();

/// How many bytes wait for the firmware to read on the PIC link: the PIC chip's own answers, a byte it put back, and
/// what the plug has queued (its thread only).
size_t picBytesWaiting();

/// How many of the bytes plugs have queued on the PIC link the firmware is done with (its thread only): read and not put
/// back, or dropped as the plug that queued them went. As Plug::queuedBytes() counts them.
uint32_t picBytesRead();

/// Calls hook on the firmware's thread with each byte it takes from the PIC link, a byte it had put back too; null, the
/// default: none. For the pad latency probe (pad_latency.h).
void setPicByteHook(void (*hook)(uint8_t byte));

/// Asks gate, on the firmware's thread, before the firmware reads a button's press or release or a pad's release from the PIC
/// link: false, and there is nothing to read for now. A pad's press is never asked about, nor the second byte of a release,
/// a byte put back or the PIC chip's own answers. Null, the default: nothing is held back. For the encoders' turns
/// (turns_in_order.h).
void setPicGate(bool (*gate)());

/// The firmware's thread: the presses of pads and buttons that it hasn't read yet are never read, nor is the release of any
/// of them, whenever it comes. The rest is: the releases of what was pressed before.
void forgetPresses();

/// What the PIC says about its pads and buttons, a byte for a press and two for a release.
enum class PicEvent {
	none, ///< Nothing, or the first half of a release whose other half hasn't come
	padPress,
	padRelease,
	other, ///< A button pressed or released, or anything else
};
/// The firmware's thread only: the next event it has to read, whole, left where it is.
PicEvent picNext();
/// The firmware's thread only: how many events it has read, and the last one. One it put back isn't read yet.
struct PicTaken {
	uint32_t count = 0;
	PicEvent last = PicEvent::none;
};
PicTaken picTaken();

/// Tests only: the item, unplugged, as if it had already sent this many bytes since start-up, all of them drained,
/// so a test can reach the byte counts a long run does (they're 32 bits wide and wrap). What the module recorded of
/// lost bytes is left as it is.
void startPositionsAt(Item item, uint32_t bytesSent);

} // namespace serial_ports
