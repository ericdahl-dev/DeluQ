// The surface adapter: the Push 2 played as the Deluge's front panel. It holds the front panel over the PIC link and
// the encoders' pins (../firmware/front_panel.h, through the PIC's Plug: front_panel_plug.h) and a surface core, and
// moves what each side says to the other. Its Push 2 side is the I/O given to it (USB MIDI on the device, a recording in
// the tests). The OLED image is not moved: pump() says when there is a new one, and mirror() holds it.
// Used from one thread, not the firmware's real-time one: it allocates.
#pragma once
#include "front_panel.h"
#include "front_panel_plug.h"
#include "scroll_command.h"
#include "surface_core.h"
#include <cstdint>
#include <span>
#include <utility>

namespace surface {

/// What carries the adapter's messages to the Push 2: MIDI and sysex.
class Push2Io {
public:
	virtual ~Push2Io() = default;
	virtual void send(MidiMessage message) = 0;
	/// A whole sysex message, F0 to F7.
	virtual void sendSysex(std::span<uint8_t const> message) = 0;
};

class Link {
public:
	/// Plugs into the PIC's serial port item; while the link lives, the Push 2 is what's connected to it.
	explicit Link(Push2Io& push);

	/// When the Push 2 is (re)initialized: as Core::start().
	void start();

	/// At a clean exit: as Core::stop().
	void stop();

	/// The Push 2's port gone (unplugged): as Core::releaseAll(), on the panel, so the firmware holds no press of it.
	void portGone() { route(core_.releaseAll(panel_)); }

	/// As Core::paletteAlreadyDelugeColors().
	bool paletteAlreadyDelugeColors() const { return core_.paletteAlreadyDelugeColors(); }
	/// As Core::paletteEntriesAlreadyDeluge().
	int paletteEntriesAlreadyDeluge() const { return core_.paletteEntriesAlreadyDeluge(); }
	/// As Core::retryPaletteRead(), its messages sent.
	void retryPaletteRead() { route(core_.retryPaletteRead()); }
	/// As Core::paletteEntryAwaited() and Core::paletteReadGaveUp().
	uint8_t paletteEntryAwaited() const { return core_.paletteEntryAwaited(); }
	bool paletteReadGaveUp() const { return core_.paletteReadGaveUp(); }

	/// A message from the Push 2. What it means for the firmware goes at the next pump(): presses, releases and encoder
	/// turns, in the order they came.
	void fromPush(MidiMessage message);

	/// A whole sysex message from the Push 2, F0 to F7.
	void fromPushSysex(std::span<uint8_t const> message);

	/// Plays what waits on the front panel, and passes the lights the firmware changed on it since to the Push 2, and
	/// which ways it says the view can scroll (Core::scrollable()) and where among its rows (Core::rowPlace()); moves a
	/// held arrow on (Core::tick()). A touch strip bend goes to the firmware as it is asked for (touch_strip_command.h). Returns
	/// whether the firmware has shown a new OLED image since the last pump: mirror().oled is the latest.
	bool pump();

	/// Bytes the firmware sent the PIC that were written over before pump() drained them, since the link was made.
	uint64_t picBytesLost() const;

	/// The WAV take's combos pressed since the last call (Output::wavCombo; docs/ux/master-record.md).
	int takeWavCombos() { return std::exchange(wavCombos_, 0); }

	/// As Core::mixShown(), Core::setupHeld() and Core::windowLeft().
	bool mixShown() const { return core_.mixShown(); }
	bool setupHeld() const { return core_.setupHeld(); }
	int windowLeft() const { return core_.windowLeft(); }

	/// The front panel as the firmware last showed it.
	front_panel::Mirror const& mirror() const;

	/// How long a scroll may wait for the firmware to take it before the link gives up on it (scroll_command::cancel()):
	/// what waits behind it on the front panel then goes on. The firmware takes one within a poll, or after the last
	/// scroll's animation; it takes none while a song loads.
	static constexpr double kScrollGiveUpAfter = 0.5;

private:
	void route(Output const& out);
	/// Gives up on a scroll waiting longer than kScrollGiveUpAfter, and moves the window back for screens refused.
	void scrollsTaken(double now);

	Push2Io& push_;
	Core core_;
	front_panel::PlugPort port_;
	front_panel::PicFrontPanel panel_{port_};
	int wavCombos_ = 0;
	double scrollAskedAt_ = -1; ///< When the scroll waiting was first seen waiting, or -1
	uint32_t asksSeen_ = 0;      ///< scroll_command::asks when scrollAskedAt_ was set
	/// scroll_command::screensRefused as last seen: earlier, later
	uint32_t refusedSeen_[2]{scroll_command::screensRefused[0].load(), scroll_command::screensRefused[1].load()};
};

} // namespace surface
