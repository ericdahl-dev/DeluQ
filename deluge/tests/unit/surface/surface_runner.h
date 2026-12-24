// The surface adapter on a thread of its own: the Push 2 at the far end of the PIC link while the firmware runs. Each
// OLED image the firmware queues goes to the Push screen (push_screen.h), which draws it on the Push 2's display and
// sends the last one again before the display's 2-second blackout, and, as the same frame, to the HDMI mirror's shared
// memory (hdmi_shared.h), for the kiosk on the HDMI output (Dex tickets v67wq0xg, fz63lskj). With MIDI on (Dex
// quut810b) the runner talks to the Push 2's User Port (midi_port.h; push2_rawmidi.h): it puts the Push 2 in User mode
// and asks its identity, each command after the last one's reply (or Options::replyTimeoutSeconds), as the Push 2 doc
// asks, then starts the link (every pad and button LED blanked, then what the firmware shows, and the palette read);
// each pump reads every byte that has arrived (midi_in.h) and plays it on the link, and what the link sends goes to the
// port through a bounded queue, whole messages in order, never waiting: what a full port won't take now goes at the
// next pump. At the stop (Dex 59jyduv9) the link puts the palette back and blanks the Push 2, and the runner sends it
// to Live mode, last, so Ableton finds it as it expects. With no port, what the link sends the Push 2 over MIDI or
// sysex is dropped, and counted.
//
// The thread is an ordinary one (SCHED_OTHER), below the audio thread, whatever the starting thread's policy.
// The Push screen works on a thread of its own (push_screen.h, Dex l1efivvt, 3m7kc3yg), started from this one and so
// ordinary too, at nice 10: a frame's USB transfers (about 17 ms) never hold up the pump, which drains what the firmware
// sends over the PIC link every 5 ms. The Push 2's bytes don't wait for it: they wake the thread as they arrive, and are
// played to the firmware at once (pump_pace.h), a millisecond apart at least, so held pads' pressure can't keep it busy. It never makes the firmware wait: the OLED
// frame comes through the serial ports module's latest-frame slot (ADR 0001), and a frame the display can't take yet is
// replaced by the next. A Push 2 that isn't there costs one log line (display and MIDI each); the firmware runs on with
// nothing connected to the PIC link. With the HDMI mirror on, the link is plugged in whether or not the Push 2 is
// there. With Mix pressed on the Push 2 (Dex hkilmnqg), the display shows the host's Mix page (push_mix_page.h)
// instead of the OLED: the runner draws it, ten times a second, from what the engine feed reads, and gives the same
// picture to the Push screen and the HDMI mirror; a picture that didn't change isn't sent again.
//
// The Push 2 plugged in late, or unplugged and plugged back (Dex drxaap06, Options::lookAgainSeconds; replug.h): this
// thread looks for the display and the MIDI port again every second while either isn't there, never the firmware's
// thread or the audio thread. A display found gets the image the firmware last showed. A port found gets the start
// again: User mode, the identity request, then the link's start (the pads blanked and shown what the firmware shows,
// the palette read afresh, as the Push 2 may have been switched off and on, and set). When the port goes, every pad, button and sidebar button the Push 2 held is released to the
// firmware (Link::portGone(), Core::releaseAll(); Dex cvkp2qx6), the link is stopped as far as the firmware goes (note
// repeat off), and what it sends is dropped until the port is back.
#pragma once
#include "hdmi_shared.h"
#include "midi_port.h"
#include "popup_text.h"
#include "push2_display.h"
#include "wav_take.h"
#include <atomic>
#include <functional>
#include <future>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

namespace surface {

class Runner {
public:
	struct Options {
		/// How long after the last frame went it is sent again with no new one: 1 s keeps the image up; shorter gives a
		/// steady refresh rate (PushScreen).
		double repeatSeconds = 1.0;
		/// Whether to drive the Push 2's display.
		bool push2Display = true;
		/// Whether to publish the frames and the engine's levels for the HDMI kiosk (hdmi_shm.h).
		bool hdmiMirror = false;
		/// The engine's levels for the mirror's status line, asked for on the runner's thread (none: zeros).
		std::function<hdmi::EngineLevels()> levels;
		/// Fills in the HDMI dashboard's data, on the runner's thread (none: the kiosk shows no song or tracks, and the
		/// Mix page says STARTING). EngineFeed (engine_feed.h) is the one reader of it and of levels: both drawing paths
		/// get what it reads.
		hdmi::MirrorPublisher::DashboardSource dashboard;
		/// The firmware's popup now, on the runner's thread, for the Mix page (none: no popup).
		std::function<popup_text::State()> popup;
		/// Opens the Push 2's display, on the runner's thread; null if it isn't there (none: the Push 2's own, over
		/// libusb, Push2UsbDisplay::open()). The tests give a display of their own.
		std::function<std::unique_ptr<DisplaySink>()> openPush2Display;
		/// Whether to talk MIDI with the Push 2: its pads, buttons and encoders in, pad colors, LEDs and palette out.
		bool push2Midi = false;
		/// Whether to print each message from the Push 2, from the runner's thread.
		bool logPush2Midi = false;
		/// Opens the Push 2's MIDI port, on the runner's thread; null if it isn't there (none: the Push 2's User Port,
		/// over ALSA rawmidi, openPush2UserPort()). The tests give a port of their own.
		std::function<std::unique_ptr<MidiPort>()> openPush2Midi;
		/// How long a command with a reply (User mode, the identity request) waits for it before the next one goes
		/// anyway (Push 2 doc, General Command Format: one command at a time).
		double replyTimeoutSeconds = 0.3;
		/// The file the Push 2's factory colors are kept in (push_palette_file.h): read at the start; written once, when
		/// there is none that can be used and a read of the Push 2 gives them (push_palette.h). Empty: they are known for
		/// this run only.
		std::string pushPaletteFile;
		/// How often a Push 2 that isn't there is looked for again, its display and its MIDI port each: plugged in
		/// late, or unplugged (a display that fails two frames running, a port that says it is gone) and plugged back.
		/// 0: never, it is looked for once, at the start, and never let go of.
		double lookAgainSeconds = 0;
		/// The master recorder, for the WAV take (docs/ux/master-record.md): Setup held + Record starts and stops it,
		/// the Push shows its tag, banners and Setup LED, the HDMI screen its block. None: the combo does nothing.
		take::Control* wav = nullptr;
	};

	/// What the run did, when it stopped.
	struct Stats {
		bool pushFound = false;      ///< Whether the Push 2's display was open at any time
		uint32_t displayOpens = 0;   ///< How many times it was found and opened (more than 1: it was plugged back)
		uint64_t firmwareFrames = 0; ///< OLED frames taken from the firmware and shown
		uint64_t framesSent = 0;     ///< Frames that went to the display whole, repeats included
		uint64_t framesFailed = 0;   ///< Frames whose sending failed part way
		uint64_t framesReplaced = 0; ///< Firmware frames replaced by a newer one while the Push 2's display was busy
		bool midiFound = false;      ///< Whether the Push 2's MIDI port was open at any time
		uint32_t midiOpens = 0;      ///< How many times it was found and opened
		uint64_t midiIn = 0;         ///< Channel messages from the Push 2
		uint64_t sysexIn = 0;        ///< Sysex messages from the Push 2
		uint64_t midiOut = 0;        ///< Channel messages sent to the Push 2 whole
		uint64_t sysexOut = 0;       ///< Sysex messages sent to the Push 2 whole
		uint64_t midiOutDropped = 0; ///< Messages for the Push 2 dropped: its queue was full (a port full for long)
		uint64_t midiOutUnsent = 0;  ///< Messages for the Push 2 still queued at the stop, after a second's wait
		uint64_t midiInDropped = 0;  ///< Sysex messages from the Push 2 dropped: too long, or cut off
		/// Messages for the Push 2 not sent because the start's commands weren't answered yet: the link's start shows
		/// what they showed
		uint64_t midiOutBeforeStart = 0;
		uint64_t midiDropped = 0;    ///< MIDI and sysex messages for the Push 2 dropped: no MIDI port open
		uint64_t picBytesLost = 0;   ///< PIC bytes the firmware sent that were written over before a pump drained them
		uint64_t pumps = 0;          ///< Times the link was pumped
		uint64_t readsBetweenPumps = 0; ///< Times bytes from the Push 2 woke the thread between two pumps
		/// The longest time from one pump's start to the next's: how long the firmware's PIC bytes could wait, at worst, to be
		/// drained. (A press waits less: it is read as it arrives.)
		double worstPumpGapSeconds = 0;
		double seconds = 0;          ///< From the display opening to the stop
		bool mirrorOpen = false;     ///< Whether the HDMI mirror's shared memory was open
		uint32_t kioskDraws = 0;     ///< Pictures the kiosk drew meanwhile (0 if no kiosk ran)
		uint64_t mixPictures = 0;    ///< Mix page pictures that changed and were shown
	};

	Runner() = default;
	~Runner();
	Runner(Runner const&) = delete;
	Runner& operator=(Runner const&) = delete;

	/// Starts the thread, which opens the Push 2's display and MIDI port and, if either is found (or the mirror is on),
	/// plugs the surface link into the PIC, starting it if the MIDI port is there, and returns once it has (or has given
	/// up), so an OLED frame the firmware queues after this reaches the display. Calling
	/// it again before stop() is a mistake: it stops the program.
	void start(Options options);
	/// Stops the thread and waits for it: the link is stopped (the palette put back) and unplugged, the display and the
	/// MIDI port released. Returns what it did.
	Stats stop();

private:
	void run(Options options);

	std::thread thread_;
	std::atomic<bool> stopping_{false};
	std::promise<void> plugged_; ///< Set by the thread once the link is plugged in or it gave up; start() waits for it
	Stats stats_{};
};

} // namespace surface
