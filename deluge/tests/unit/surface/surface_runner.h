// The surface adapter on a thread of its own: the Push 2 at the far end of the PIC link while the firmware runs. For
// now it drives the displays only (Dex tickets v67wq0xg, fz63lskj): each OLED frame the firmware queues goes through
// the display seam (display_out.h) to the Push 2's display, where the last one is sent again before the display's
// 2-second blackout, and to the HDMI mirror's shared memory (hdmi_shared.h), for the kiosk on the HDMI output. The Push 2's MIDI (pads, buttons, LEDs) is
// Dex ticket quut810b: until then what the surface core sends the Push 2 over MIDI or sysex is dropped, and counted.
//
// The thread is an ordinary one (SCHED_OTHER, nice 10), below the audio thread, whatever the starting thread's policy.
// The Push 2's display writer runs on a thread of its own (display_thread.h, Dex l1efivvt), started from this one and so
// ordinary too: a frame's USB transfers (about 17 ms) never hold up the pump, which plays the Push 2's presses to the
// firmware and drains what the firmware sends over the PIC link every 5 ms.
// It never makes the firmware wait: the OLED frame comes through the serial ports module's latest-frame slot (ADR
// 0001), and a frame the display can't take yet is replaced by the next. A Push 2 that isn't there costs one log line;
// the firmware runs on with nothing connected to the PIC link. With the HDMI mirror on, the link is plugged in whether
// or not the Push 2 is there.
#pragma once
#include "hdmi_shared.h"
#include "push2_display.h"
#include <atomic>
#include <functional>
#include <future>
#include <cstdint>
#include <memory>
#include <thread>

namespace surface {

class Runner {
public:
	struct Options {
		/// How long after the last frame went it is sent again with no new one: 1 s keeps the image up; shorter gives a
		/// steady refresh rate (DisplayWriter).
		double repeatSeconds = 1.0;
		/// Whether to drive the Push 2's display.
		bool push2Display = true;
		/// Whether to publish the frames and the engine's levels for the HDMI kiosk (hdmi_shm.h).
		bool hdmiMirror = false;
		/// The engine's levels for the mirror's status line, asked for on the runner's thread (none: zeros).
		std::function<hdmi::EngineLevels()> levels;
		/// Opens the Push 2's display, on the runner's thread; null if it isn't there (none: the Push 2's own, over
		/// libusb, Push2UsbDisplay::open()). The tests give a display of their own.
		std::function<std::unique_ptr<DisplaySink>()> openPush2Display;
	};

	/// What the run did, when it stopped.
	struct Stats {
		bool pushFound = false;
		uint64_t firmwareFrames = 0; ///< OLED frames taken from the firmware and shown
		uint64_t framesSent = 0;     ///< Frames that went to the display whole, repeats included
		uint64_t framesFailed = 0;   ///< Frames whose sending failed part way
		uint64_t framesReplaced = 0; ///< Firmware frames replaced by a newer one while the Push 2's display was busy
		uint64_t midiDropped = 0;    ///< MIDI and sysex messages for the Push 2 dropped (quut810b)
		uint64_t picBytesLost = 0;   ///< PIC bytes the firmware sent that were written over before a pump drained them
		uint64_t pumps = 0;          ///< Times the link was pumped
		/// The longest time from one pump's start to the next's: how long a Push 2 press could wait, at worst, to be
		/// played to the firmware, and the firmware's PIC bytes to be drained.
		double worstPumpGapSeconds = 0;
		double seconds = 0;          ///< From the display opening to the stop
		bool mirrorOpen = false;     ///< Whether the HDMI mirror's shared memory was open
		uint32_t kioskDraws = 0;     ///< Pictures the kiosk drew meanwhile (0 if no kiosk ran)
	};

	Runner() = default;
	~Runner();
	Runner(Runner const&) = delete;
	Runner& operator=(Runner const&) = delete;

	/// Starts the thread, which opens the Push 2's display and, if found, plugs the surface link into the PIC, and
	/// returns once it has (or has given up), so an OLED frame the firmware queues after this reaches the display. Calling
	/// it again before stop() is a mistake: it stops the program.
	void start(Options options);
	/// Stops the thread and waits for it: the link is unplugged and the display released. Returns what it did.
	Stats stop();

private:
	void run(Options options);

	std::thread thread_;
	std::atomic<bool> stopping_{false};
	std::promise<void> plugged_; ///< Set by the thread once the link is plugged in or it gave up; start() waits for it
	Stats stats_{};
};

} // namespace surface
