// The Push 2's Mix page (Dex hkilmnqg; the design: docs/ux/push-mix-page.md): the first page the host draws itself on
// the Push's display, in place of the Deluge's OLED. Display only: a status line (what the encoders turn, the engine's health, the
// transport, the bank), then a column under each encoder for the 8 tracks of the Push's window, in the Session grid's
// order: the track's number and type, its color, its level and peak, MUTE and SOLO, and its name; a popup over them, or
// the OLED's picture docked in the middle while the Deluge shows something the host can't draw.
//
// Two parts, both pure: Model turns what the engine says over time (Input, ten times a second) into what the page
// shows now (Page: the meters' fall and hold, the readouts' warnings and how long they last); render() draws a Page
// into a 960x160 RGB565 picture. The surface runner (surface_runner.h) runs both on its own thread, never the
// firmware's, and gives the picture to the Push screen and the HDMI mirror.
#pragma once
#include "command.h"
#include "engine_status.h"
#include "popup_text.h"
#include "push2_frame.h"
#include "push_page.h"
#include "readout.h"
#include "surface_core.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace surface::mix {

using push_page::kColumns;
using push_page::kColumnWidth;
using push_page::kPixels;
using push_page::Pixels;
namespace color = push_page::color;
using push_page::Alert;
using push_page::dimmed;
using push_page::Play;
using push_page::Readout;
using push_page::trackColor;

/// The meters' scale: even in dB, -48 to +6, 1.5 pixels a dB, 81 pixels in all; 0 dB is 72 pixels up.
constexpr int kMeterPixels = 81;
constexpr double kMeterBottomDb = -48;
constexpr double kMeterTopDb = 6;
/// How many pixels of a meter a level in dB lights.
int meterHeight(double db);

/// The fader mark's height on the meter for a volume knob position, 0 to 128 (design, section 13): the knob's gain goes
/// as the position squared, so 40 x log10(position / 102) dB against position 102 (the Deluge's 40), at the meter's
/// own height for that dB. Position 0 (silence) is 0. From a table made once: no floating point per frame.
int faderMarkHeight(int position);

/// A track's column, as shown: its name key, and what is over it.
struct Column : push_page::NameKey {
	/// Its number in the Session grid, from 1: "2"; and its type when it has no volume: "6 MIDI"
	std::string heading;
	bool metered = false;  ///< Its sound is in the mix: not MIDI or CV
	bool muted = false;
	bool soloed = false;
	int level = 0;         ///< Meter pixels lit, 0 to 81
	int hold = 0;          ///< Where the peak line is, in meter pixels (not drawn under 2)
	std::string peak;      ///< The peak in whole dB: "-12", "0", "+3"; empty under -48
	bool over = false;     ///< Over 0 dB lately: the peak on a red box
	/// Its volume as its knob position, 0 to 128 (engine_status::Track::volume): a number under its encoder (design,
	/// section 12) and a fader mark beside its meter (section 13). None for MIDI and CV
	std::optional<int> volume;
	/// Its pan, 0 (left) to 128 (right), 64 the center, when the encoders turn the pans (Page::turns): in the volume's
	/// place under its encoder, with a bar from the center. None with no volume
	std::optional<int> pan;
	/// What it sends to HAZE, 0 to 128 (engine_status::Haze::trackSends), when the encoders turn the sends: likewise
	std::optional<int> send;
	bool operator==(Column const&) const = default;
};

/// The page as shown: everything render() draws. The strip is the top's right.
struct Page : push_page::Strip {
	command_path::Param turns = command_path::Param::volume; ///< What the encoders turn: its key is the one filled
	/// While they turn the sends to HAZE, what is to be said of that (docs/ux/push-haze.md section 4)
	enum class Sends : uint8_t {
		plain,
		notRecorded, ///< Record is on: NO AUTO, in the bank's place
		notPerStep,  ///< A step is held, and no send turns: all dim, and drawNotPerStep()
	} sends = Sends::plain;
	std::string message;   ///< "NO SONG" or "STARTING" in the middle, or empty
	std::array<Column, kColumns> columns{};
	std::string popup;     ///< The popup banner's text, or empty
	bool dock = false;     ///< The OLED's picture in the middle (and no banner)
	bool operator==(Page const&) const = default;
};

/// Draws the page on black into pixels: the status line, the columns, then the popup or the dock, which shows oled.
void render(Page const& page, OledImage oled, Pixels pixels);

/// NOT PER STEP over the last two columns of the strip, as wide as Master's box with Shift: for Sends::notPerStep, where no box
/// of Master's is.
void drawNotPerStep(push_page::Canvas const& s);

/// The selected track, wherever it is in the grid, for Mute's and Solo's lights and taps (Core::selected()). Not there:
/// none.
TrackKey selectedKey(engine_status::Status const& status);

/// A popup's text as both screens show it (design, section 9; the HDMI screen's section 8): capitals, each newline a
/// space, cut to this many characters. Empty for no popup, and for one with no text (the OLED's picture shows it).
std::string popupText(popup_text::State const& popup, size_t characters);

/// What the engine says, ten times a second: its state, its levels since the last input (EngineFeed's readings),
/// the popup and the Push's window.
struct Input {
	bool engine = false; ///< Whether the engine's state has been read yet: without it the page says STARTING
	engine_status::Status status{};
	/// Each track's loudest sample since the last input, by status.tracks' index, as a magnitude of what it adds to
	/// the mix (output_meters.h): readout::kMixFullScale is 0 dB.
	std::array<int32_t, engine_status::kMaxTracks> peaks{};
	uint64_t underruns = 0;    ///< The sound card's, so far
	int32_t outputPeak = 0;    ///< The loudest output sample since the last input, as a magnitude
	double audioSeconds = 0;   ///< Time spent in the audio routine since the last input
	double seconds = 0;        ///< The time since the last input: the audio load is audioSeconds over it
	popup_text::State popup{}; ///< The firmware's popup now
	command_path::Param turns = command_path::Param::volume; ///< What the encoders turn (Core::mixParam())
	int window = 0;            ///< The Push's window: grid columns between the Deluge's left edge and the Push's (0 or 8)
};

/// A send as it is written: "OFF", or numbered as a volume is, 1 to 50.
std::string sendText(int send);

/// Whether the engine wouldn't play the track: muted, off, or silenced by another's solo. Its color dims.
bool silenced(engine_status::Track const& track, engine_status::Status const& status);

/// The tracks under the page's keys, for their lights (Core::tracks()), by the grid's column from the Deluge's left edge.
/// A track with no color yet is white.
TrackKeys trackKeys(engine_status::Status const& status);

/// The page over time: the meters fall and hold, warnings come and go (design, sections 5 and 6; the rules are
/// readout.h's).
class Model {
public:
	/// The page for this input at now (seconds, on a clock that only goes forward). Before any input: STARTING.
	Page const& update(Input const& input, double now);
	Page const& page() const { return page_; }
	/// The page says STARTING.
	bool starting() const { return page_.message == kStarting; }
	static constexpr char const* kStarting = "STARTING";
	/// The engine's state the page shows: the last with a song, for kNoSongSeconds after it goes.
	engine_status::Status const& status() const { return shown_; }

	static constexpr double kReadoutSeconds = 0.25; ///< Audio load and output change at most this often
	static constexpr double kClipSeconds = 3;
	static constexpr double kUnderrunAlarmSeconds = 10;
	static constexpr double kUnderrunPastSeconds = 60;
	static constexpr double kNoSongSeconds = 0.5; ///< Without a song this long before NO SONG: a load doesn't flash

private:
	void readouts(Input const& input, double now);
	Column column(Input const& input, int i) const;

	Page page_{};
	std::array<readout::Ballistics, engine_status::kMaxTracks> meters_{};
	engine_status::Status shown_{}; ///< The status shown: the last with a song, for kNoSongSeconds after it goes
	std::optional<double> songGone_;
	// The readouts
	bool readoutsStarted_ = false;
	double readoutAt_ = 0;       ///< When the load and output last changed
	double busy_ = 0, span_ = 0; ///< The audio routine's time, and all the time, since then
	int32_t outputWindow_ = 0;   ///< The loudest output sample since then
	readout::LoadAlert load_;
	readout::Ballistics output_;
	readout::ClipWatch clip_{kClipSeconds};
	readout::UnderrunWatch underruns_{kUnderrunAlarmSeconds, kUnderrunPastSeconds};
};

} // namespace surface::mix
