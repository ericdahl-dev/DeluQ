// The Push session (Dex 1ju3sf73): everything true between plugging a Push 2 in and unplugging it, in one place. The start
// (User mode, the identity, then every light, then the palette read, set and, at the end, put back), what the controls do
// (surface_core.h), which lights were sent, Setup's light, what its display
// shows (push_pictures.h), and the goodbye. A new port is a new number, and with it
// everything known of the last one is gone: nothing has to be reset by hand.
//
// Pure: no thread, no clock, no device, no firmware. The surface runner (surface_runner.h) gives it the bytes that came
// from the port, what the firmware and the engine show (surface_link.h) and the time, and sends what it gives back. What the controls
// mean for the firmware is played on the front panel it is given. From one thread.
#pragma once
#include "load_question_state.h"
#include "command_path.h"
#include "export_command.h"
#include "front_panel.h"
#include "master_words.h"
#include "midi_in.h"
#include "push_palette.h"
#include "push_pictures.h"
#include "scroll_command.h"
#include "start_screen.h"
#include "surface_core.h"
#include "wav_take.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace surface {

/// Whole messages for the Push 2, in the order they are to go: three-byte ones and sysex. Its memory is kept for the next.
class WireMessages {
public:
	void add(std::span<uint8_t const> message) {
		bytes_.insert(bytes_.end(), message.begin(), message.end());
		ends_.push_back(bytes_.size());
	}
	void clear() {
		bytes_.clear();
		ends_.clear();
	}
	size_t size() const { return ends_.size(); }
	std::span<uint8_t const> operator[](size_t i) const {
		size_t const from = i == 0 ? 0 : ends_[i - 1];
		return std::span(bytes_).subspan(from, ends_[i] - from);
	}

private:
	std::vector<uint8_t> bytes_;
	std::vector<size_t> ends_; ///< Where each message ends in bytes_
};

/// What the firmware shows since the last look, besides the front panel's mirror (Link::pump()).
struct FirmwareSeen {
	front_panel::Changes changes;
	/// Which ways its view scrolls; none while a scroll asked for waits, as what it said is from before it
	std::optional<scroll_command::Possible> scrolls;
	/// Screens asked for that it didn't scroll since the last look, earlier and later
	uint32_t screensRefused[2]{};
	command_path::Says says;
	load_question::State question; ///< Whether it asks before a song is loaded, and the song browser's NOT SAVED line
};

class PushSession {
public:
	struct Options {
		/// How long a command with a reply waits for it before the next one goes anyway, in seconds (Push 2 doc, General
		/// Command Format: one command at a time).
		double replyTimeoutSeconds = 0.3;
		/// Whether each message from the Push 2 is logged, but channel pressure and pitch bend, which stream.
		bool logInput = false;
		/// The build the start screen names (start_screen.h), empty if it isn't known; none: no start screen.
		std::optional<std::string> startBuild;
	};
	/// What a call gives back, good until the next one.
	struct Out {
		WireMessages toPush;
		int wavCombos = 0;            ///< Setup held and Record pressed: a WAV take started or stopped (wav_take.h)
		std::vector<std::string> log; ///< Lines for the log
		/// What the Push 2's display, and the HDMI mirror, show from now on; none if the last picture still stands
		std::optional<Picture> picture;
	};
	struct In {
		unsigned connection = 0; ///< As fromPush()'s
		/// 0 with no display, else a number of its own for each one opened: a new one gets the picture as it is
		unsigned displayConnection = 0;
		FirmwareSeen firmware;
		/// What came from the engine since the last readings, when there are any: the tracks' keys, the Device
		/// page's encoders (Core::device()) and the Mix page
		hdmi::EngineReadings const* engine = nullptr;
		popup_text::State popup;          ///< The firmware's popup, with them
		take::Take const* take = nullptr; ///< The WAV take, for Setup's light and its tag and banner; or none
	};
	/// What came from the Push 2, over all ports.
	struct Counts {
		uint64_t messages = 0;
		uint64_t sysexes = 0;
		uint64_t sysexDropped = 0; ///< Too long, or cut off
	};

	/// repeater and factoryColors: as Core's.
	PushSession(front_panel::FrontPanel& panel, note_repeat::Repeater* repeater,
	            std::optional<PushPalette::Colors> factoryColors, Options options);

	/// Bytes from the Push 2's port, as they arrive: played on the front panel. connection: 0 with no port, else a number
	/// of its own for each port opened. A port not seen before gets the start; what the last one held is let go. A new
	/// number for the same port shows it everything again: for a Push 2 that has missed some of what it was sent.
	Out const& fromPush(unsigned connection, std::span<uint8_t const> bytes, double now);
	/// What the firmware and the engine show now, often: the lights that differ, and what is due by the clock.
	Out const& step(In const& in, double now);
	/// At a clean stop: the Push 2's own palette back, everything dark, then Live mode, last, as Ableton expects it.
	/// Nothing with no port. What was held for the firmware (a bend) is let go on the front panel.
	Out const& goodbye();

	/// How long Master's value stays up after the last touch or turn, in seconds.
	static constexpr double kMasterStays = 1.5;

	/// Whether nothing is going on that the word DISK LOW waits for while no take runs (docs/ux/disk-low.md section 4), as
	/// of the last step: the start screen, a load or its question, a popup, a menu, Setup held, an encoder touched, or a
	/// button round the display pressed in the last kCalmAfter seconds. Without a Push 2 the first four count.
	bool calm() const { return calm_; }
	static constexpr double kCalmAfter = 2.0;

	bool mixShown() const { return core_.mixShown(); }
	/// As Core's: the Device page shown, and the track encoders touched.
	bool deviceShown() const { return core_.deviceShown(); }
	uint8_t touched() const { return core_.touched(); }
	Core const& core() const { return core_; }
	int windowLeft() const { return core_.windowLeft(); }
	PushPalette const& palette() const { return core_.palette(); }
	Counts counts() const;
	/// The export's line on the HDMI screen (hdmi::WavTake's export bytes): working while one is under way, whatever the Push
	/// shows; how it ended for as long as the Push's page says so.
	struct ExportLine {
		uint8_t kind = 0; ///< hdmi::ExportBlock::Kind's number
		uint8_t percent = 0;
		uint8_t things = 0;
	};
	ExportLine exportLine() const;

private:
	/// What is known of the Push 2 at one port, made anew for each.
	struct Connection {
		unsigned number = 0; ///< 0: none
		enum class Start : uint8_t { userMode, identity, done } start = Start::userMode;
		double commandSentAt = 0;
		int modeReply = -1; ///< The mode the last Set MIDI Mode reply said, or -1 for none yet
		std::vector<uint8_t> identityReply;
		uint8_t awaited = 0; ///< The palette entry awaited at the last step, 0 for none
		double awaitedSince = 0;
		uint8_t setupLed = 0; ///< As last sent; the start blanks it
		MidiInParser parser;
	};
	struct Input; ///< Where the parser's messages go

	void clear();
	void look(unsigned connection, double now);
	void leave();
	void handshake(double now);
	void retryPalette(double now);
	void setupLed(take::Take const* take, double now);
	/// What Master does now: the panel beside the OLED's picture says it, and the box on the Mix and Device pages.
	MasterPanel masterPanel(double now) const;
	bool started() const { return port_.number != 0 && port_.start == Connection::Start::done; }
	/// What the core says to the Push 2, once the start is done. Before that it is dropped, as the start shows it all.
	void emit(Output const& out);
	void say(char const* format, ...);

	front_panel::FrontPanel& panel_;
	Options const options_;
	Core core_;
	Connection port_;
	PushPictures pictures_;
	engine_status::Master master_{}; ///< As the engine last said
	uint32_t masterMoves_ = 0;       ///< As the core had them at the last step
	uint32_t deviceSaid_ = 0;        ///< Likewise (Core::deviceSaid())
	/// The synth's map of models, where it has one: as the engine last said it, and as it was when the page showed it
	struct {
		bool shown = false;
		uint8_t place = 0, placeWas = 0;
		uint32_t sound = 0, soundWas = 0;
		bool automated = false; ///< One of the other knobs is
		bool known = false;     ///< placeWas is from before a reading that came with the turn
		double wentAt = -1;     ///< When the page left it; -1: never, or it is shown
	} map_;
	double deviceSaidAt_ = -1;       ///< When that last changed; -1: never
	/// How long the Device page says whose a turn is (docs/ux/push-device-page-2.md section 1).
	static constexpr double kWhoseSeconds = 1.5;
	double masterMovedAt_ = -kMasterStays;
	start_screen::Watch start_;
	bool startBegun_ = false, startOnDisplay_ = false; ///< Begun, and once more as the first display came
	bool pressed_ = false;  ///< Anything on the Push 2 pressed, touched or turned yet
	bool calm_ = false;
	bool keyPressed_ = false;    ///< A button round the display, since the last step
	double keyPressedAt_ = -1e9; ///< The step after that
	bool menu_ = false;          ///< The firmware shows a menu
	bool wantsScreen_ = false; ///< The firmware shows a popup or an error
	unsigned display_ = 0; ///< The display's number at the last step
	export_command::Said export_; ///< As the engine last said it (export_command.h)
	uint32_t exportSeen_ = 0;
	static constexpr double kCutOffSeconds = 3; ///< As WAV SAVED
	double cutOffAt_ = -1; ///< When the banner after a power cut in an export came up; -1: not yet
	Counts counts_;
	Out out_;
};

} // namespace surface
