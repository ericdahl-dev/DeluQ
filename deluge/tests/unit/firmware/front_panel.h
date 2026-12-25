// The Deluge's front panel, in the Deluge's own terms: press and release a button or a pad, turn an encoder, and read
// back what the firmware last showed on it (the mirror: pad colors, LEDs, the gold knobs' indicators, the OLED). The
// seam between the surface (which speaks Push 2) and the firmware (which reads the PIC chip and the encoders' pins).
//
// Two adapters: PicFrontPanel (below), which writes the PIC's bytes, drives the encoders' pins and reads the firmware's
// PIC messages into the mirror, through a PicPort (the real one is the PIC's Plug and the pins, front_panel_plug.h);
// and a test peer that records the verbs (../surface/panel_peer.h). No firmware headers: it builds wherever the surface
// core does.
#pragma once
#include "command.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <span>
#include <variant>
#include <vector>

namespace front_panel {

/// The Deluge's encoders (hid/encoders.h). They are read from GPIO pins, not the PIC link.
enum class Encoder { SCROLL_Y, SCROLL_X, TEMPO, SELECT, MOD_0, MOD_1 };
constexpr int kEncoders = 6; ///< How many Encoder values there are
static_assert(int(Encoder::MOD_1) == kEncoders - 1, "kEncoders must count Encoder");

/// How far a scroll command moves the view that is up (scroll_command.h): a bar, at any zoom (Page Left and Right), or
/// a screen, the 16 columns the Deluge shows (Left and Right from the edge of the Push 2's window).
enum class Scroll : uint8_t { bar, screen };

/// A front-panel button, and its LED, by its place in the button matrix (definitions_cxx.hpp, e.g. playButtonCoord):
/// x 0-8, y 0-3. LED x + 9 y is the button's own.
struct Button {
	int x, y;
	bool operator==(Button const&) const = default;
};

/// A pad: x 0-15 the main grid, 16 the mute (clip status) column, 17 the audition column; y 0-7 from the bottom.
struct Pad {
	int x, y;
	bool operator==(Pad const&) const = default;
};

struct Rgb {
	uint8_t r, g, b;
	bool operator==(Rgb const&) const = default;
};

constexpr int kColumns = 18;  ///< Main grid and sidebar (kDisplayWidth + kSideBarWidth)
constexpr int kRows = 8;      ///< kDisplayHeight
constexpr int kLedColumns = 9; ///< NUM_LED_COLS (cpu_specific.h)
constexpr int kLedRows = 4;
constexpr int kGoldKnobs = 2;
constexpr int kKnobIndicatorLeds = 4; ///< kNumGoldKnobIndicatorLEDs (definitions_cxx.hpp)

/// An OLED frame as the firmware queues it (enqueueOLEDFrame()): 128x48, 6 rows of 128 bytes, bit n of a byte the nth
/// pixel down.
using OledFrame = std::array<uint8_t, 768>;

/// What the firmware last showed on the front panel. All dark until it says otherwise.
struct Mirror {
	Rgb pads[kColumns][kRows]{};                         ///< [x][y]
	bool leds[kLedColumns][kLedRows]{};                  ///< [x][y], as Button
	uint8_t knobIndicators[kGoldKnobs][kKnobIndicatorLeds]{}; ///< Brightnesses, [knob][LED], knob 0 the lower
	OledFrame oled{};
	Rgb pad(Pad p) const { return pads[p.x][p.y]; }
	bool led(Button b) const { return leds[b.x][b.y]; }
};

/// What changed in the mirror, in the order the firmware said it.
struct Changes {
	std::vector<Pad> pads;
	std::vector<Button> leds;
	bool knobIndicators[kGoldKnobs]{};
	bool oled = false;
};

/// The front panel, as whoever plays it sees it.
class FrontPanel {
public:
	virtual ~FrontPanel() = default;
	virtual void press(Button button) = 0;
	virtual void release(Button button) = 0;
	virtual void press(Pad pad) = 0;
	virtual void release(Pad pad) = 0;
	/// No pad or button is held, as the PIC says once the last is let go: the firmware releases any it still has as held.
	virtual void nothingHeld() = 0;
	/// Turns an encoder this many detents, positive clockwise.
	virtual void turn(Encoder encoder, int detents) = 0;
	/// Scrolls the view that is up by one unit, later (direction 1) or earlier (-1): the one verb no control of the
	/// Deluge's has (scroll_command.h).
	virtual void scroll(Scroll unit, int direction) = 0;
	/// Asks the engine for something no control of the Deluge's does (command.h), in turn with the verbs before it: the
	/// firmware does it after those, on the song that is up now, or not at all (command_path.h).
	virtual void command(command_path::Command const& command) = 0;
	/// Calls then() once every verb asked for before it has gone to the firmware's side: so what then() sends the
	/// firmware another way (note repeat's ring) doesn't overtake them. Never from the firmware's thread.
	virtual void inTurn(std::function<void()> then) = 0;
	virtual Mirror const& mirror() const = 0;
};

/// What carries the PIC link's bytes and the encoders' pins to the firmware.
class PicPort {
public:
	/// What one exchange() moved (serial_ports::Moved).
	struct Moved {
		size_t queued;  ///< Bytes of toFirmware queued for the firmware to read; the rest didn't fit
		size_t drained; ///< Bytes the firmware sent, drained into fromFirmware
		size_t lost;    ///< Bytes the firmware sent that were written over before they were drained
	};
	virtual ~PicPort() = default;
	virtual Moved exchange(std::span<uint8_t const> toFirmware, std::span<uint8_t> fromFirmware) = 0;
	/// The latest OLED frame the firmware queued since the last take, if any.
	virtual bool takeFrame(OledFrame& frame) = 0;
	virtual void turn(Encoder encoder, int detents) = 0;
	/// Asks the firmware for a scroll. True if it was asked for and the firmware hasn't taken it yet: until
	/// scrollPending() is false, nothing after it is sent. False if the firmware won't take it (nothing takes scrolls).
	virtual bool scroll(Scroll unit, int direction) = 0;
	virtual bool scrollPending() const = 0;
	/// The song now playing (command_path::Queue::song()).
	virtual uint32_t song() const = 0;
	/// Queues a command asked for on that song, behind the bytes queued so far. False if there is no room for it now.
	virtual bool command(command_path::Command const& command, uint32_t song) = 0;
	/// Whether a command queued holds back what follows it still (command_path::Queue::holding()): nothing after it is
	/// sent meanwhile.
	virtual bool commandHolds() = 0;
};

/// The front panel over the PIC link and the encoders' pins: the one place the PIC's encoding lives. Its verbs wait in
/// one queue, in order, until pump(): a turn, a scroll or a command never overtakes a press asked for before it, and waits
/// while the firmware's PIC buffer is full. What follows a scroll, or a command that holds, waits until the firmware has taken it, so the firmware
/// reads nothing asked for after a scroll before it. Used from one thread.
class PicFrontPanel : public FrontPanel {
public:
	explicit PicFrontPanel(PicPort& port);

	void press(Button button) override;
	void release(Button button) override;
	void press(Pad pad) override;
	void release(Pad pad) override;
	void nothingHeld() override;
	void turn(Encoder encoder, int detents) override;
	void scroll(Scroll unit, int direction) override;
	void command(command_path::Command const& command) override;
	/// At pump(), once the bytes before it are queued for the firmware and a scroll before it has been taken.
	void inTurn(std::function<void()> then) override;
	Mirror const& mirror() const override { return mirror_; }

	/// Sends what waits, in order, and reads what the firmware has sent into the mirror. Returns what changed.
	Changes pump();

	/// Only the first half of pump(): sends what waits, in order, and reads nothing.
	void send() { exchange({}); }

	/// Whether a scroll waits: in the queue, or asked for and not yet taken by the firmware.
	bool scrollWaiting() const;

	/// Bytes the firmware sent that were written over before pump() drained them, since the panel was made.
	uint64_t picBytesLost() const { return picBytesLost_; }

private:
	struct Turn {
		Encoder encoder;
		int detents;
	};
	struct ScrollBy {
		Scroll unit;
		int direction;
	};
	struct Asked {
		command_path::Command command;
		uint32_t song; ///< The one it was asked for on, which may be gone when there is room to send it
	};
	/// pump()'s, and send()'s, whose room for what the firmware sent is none. What was read goes to changes.
	Changes exchange(std::span<uint8_t> fromFirmware);
	void read(uint8_t byte, Changes& changes);

	PicPort& port_;
	/// Verbs not yet sent, in order: PIC bytes, turns, scrolls, commands and calls in turn
	std::deque<std::variant<uint8_t, Turn, ScrollBy, Asked, std::function<void()>>> waiting_;
	std::vector<uint8_t> message_; ///< The firmware's message being received
	Mirror mirror_;
	uint64_t picBytesLost_ = 0;
};

} // namespace front_panel
