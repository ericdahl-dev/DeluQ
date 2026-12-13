// The surface adapter on a thread of its own: the Push 2 at the far end of the PIC link while the firmware runs. For
// now it drives the Push 2's display only (Dex ticket v67wq0xg): each OLED frame the firmware queues is drawn on it,
// and the last one is sent again before the display's 2-second blackout. The Push 2's MIDI (pads, buttons, LEDs) is
// Dex ticket quut810b: until then what the surface core sends the Push 2 over MIDI or sysex is dropped, and counted.
//
// The thread is an ordinary one (SCHED_OTHER, nice 10), below the audio thread, whatever the starting thread's policy.
// It never makes the firmware wait: the OLED frame comes through the serial ports module's latest-frame slot (ADR
// 0001), and a frame the display can't take yet is replaced by the next. A Push 2 that isn't there costs one log line;
// the firmware runs on with nothing connected to the PIC link.
#pragma once
#include <atomic>
#include <future>
#include <cstdint>
#include <thread>

namespace surface {

class Runner {
public:
	struct Options {
		/// How long after the last frame went it is sent again with no new one: 1 s keeps the image up; shorter gives a
		/// steady refresh rate (DisplayWriter).
		double repeatSeconds = 1.0;
	};

	/// What the run did, when it stopped.
	struct Stats {
		bool pushFound = false;
		uint64_t firmwareFrames = 0; ///< OLED frames taken from the firmware and shown
		uint64_t framesSent = 0;     ///< Frames that went to the display whole, repeats included
		uint64_t framesFailed = 0;   ///< Frames whose sending failed part way
		uint64_t midiDropped = 0;    ///< MIDI and sysex messages for the Push 2 dropped (quut810b)
		uint64_t picBytesLost = 0;   ///< PIC bytes the firmware sent that were written over before a pump drained them
		double seconds = 0;          ///< From the display opening to the stop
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
