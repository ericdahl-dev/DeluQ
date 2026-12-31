// The HDMI screen (Dex h7kcfnoi; the design: docs/ux/hdmi-mix-page.md): the UNO Q's 1920 x 1080 kiosk page. A header
// with the dashboard's information (song, Session or Arranger and the count, the selected track, the transport, BPM and
// four health tiles), then a Mix page in track colors with a strip for each of up to 64 tracks in the Session grid's
// order; over it the popup's banner or, while the Deluge shows a menu, the Push's picture as a panel; ENGINE STARTING,
// ENGINE NOT RUNNING and NO SONG in its place. Read-only, as the screen has no input.
//
// Two parts, both pure, as the Push's Mix page is split (push_mix_page.h): Model turns what the kiosk reads from the
// shared memory over time (hdmi_shared.h's MirrorSnapshot, the board's CPU) into what the screen shows now (View: the
// meters' fall and hold, the readouts' warnings and holds, the overlays); Painter draws a View into the kiosk's
// 1920 x 1080 XRGB picture and says which rectangles it changed, which is all the kiosk sends (ADR 0007). The rules for
// levels, holds and names are readout.h's, the colors the Push page's (push_mix_page.h), the font font5x7.h's.
#pragma once
#include "engine_status.h"
#include "hdmi_help.h"
#include "hdmi_mirror.h"
#include "hdmi_shared.h"
#include "popup_text.h"
#include "push_mix_page.h"
#include "readout.h"
#include "reduction_hold.h"
#include "start_screen.h"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace surface::hdmi::mixpage {

constexpr int kWidth = 1920; ///< The board's HDMI screen; on any other size the kiosk shows the mirror (layoutFor())
constexpr int kHeight = 1080;
constexpr int kMinScale = 4; ///< 28 px: the smallest text drawn, but in the panel (the Push's own picture)

// --- The layout (section 5) ---
enum class Template : uint8_t { wide, full, half, quarter, mini };
/// How the strips are laid out for this many places: columns, rows, and each strip's template.
struct Plan {
	int columns = 8;
	int rows = 1;
	Template kind = Template::full;
	int places = 8; ///< Laid out: one row with fewer than its columns is centered
	bool operator==(Plan const&) const = default;
};
/// The plan for this many places (min(gridCount, 64)): 0-4 wide, 5-8 full, 9-16 half, 17-32 quarter, 33-64 mini.
Plan planFor(int places);
/// Strip i's box (grid column i), before its contents' 4 px inset each side. One row with fewer places than columns is
/// centered: it moves right by half the empty columns.
Rect stripRect(int i, Plan const& plan);
/// Pixels lit of a meter this many pixels tall by a level in dB: floor((clamp(dB, -48, 6) + 48) x pixels / 54 + 0.5).
int meterHeight(double db, int pixels);
/// The fader mark's height on a meter this many pixels tall for a volume knob position, 0 to 128: the Push page's curve
/// (mix::faderMarkHeight(); docs/ux/push-mix-page.md section 13), 40 x log10(position / 102) dB. 0 for silence.
int faderHeight(int position, int pixels);
/// A track's name (capitals) in at most this many lines of this many characters: whole words where they fit, the
/// last line cut keeping its number (readout::fitName()); the reference renderer's name_lines().
std::vector<std::string> nameLines(std::string_view name, int lines, size_t characters);
/// A full, half or wide strip's heading: its grid column and type (`1 KIT`), or `TRACK 1` when the name's first whole
/// word, in capitals, is the type (a default name, `SYNTH 0`), so a number over a number never reads as swapped; the
/// reference renderer's heading().
std::string heading(int number, engine_status::Kind kind, std::string_view name);

// --- The overlays (sections 2 and 8) ---
struct Banner {
	std::string text; ///< Capitals, at most 38 characters
	int scale = 10;   ///< 10, or 8 for text longer than 30 characters
	bool operator==(Banner const&) const = default;
};
/// The popup's banner: none without a popup, or for one with no text (the panel's).
std::optional<Banner> bannerFor(popup_text::State const& popup);
/// Whether the Push's picture shows as the panel: a menu is open, or a popup shows with no text.
bool panelFor(popup_text::State const& popup, bool menu);

// --- What shows ---
enum class Message : uint8_t { none, starting, notRunning, noSong };
using readout::Alert;

/// A health tile: its value, and how it shows (quiet, past, warning, alarm).
struct Tile {
	std::string value;
	Alert alert = Alert::quiet;
	bool operator==(Tile const&) const = default;
};

/// A strip, as shown.
struct Strip {
	bool shown = false;   ///< A track: black without one
	int number = 0;       ///< Its grid column, from 1
	engine_status::Kind kind = engine_status::Kind::none;
	std::string name;     ///< Capitals, whole
	uint16_t color = 0;   ///< trackColor(), full
	bool selected = false;
	bool dimmed = false;  ///< The engine wouldn't play it: muted, off, or silenced by another's solo
	bool metered = false; ///< Its sound is in the mix: not MIDI or CV
	bool muted = false;
	bool soloed = false;
	bool off = false;     ///< Session: its active clip is off
	double level = readout::kSilent; ///< The meter, dB
	double peak = readout::kSilent;  ///< The peak line, dB
	std::optional<int> volume; ///< Its volume knob's position, 0 to 128: the fader mark. None for one without a volume
	std::string peakText;  ///< "-12", "0", "+3"; empty for silence (drawn "--")
	std::string levelText; ///< The same, at most 4 changes a second
	bool over = false;     ///< The peak on a red box: an over lately, and nothing covering the strips
	bool operator==(Strip const&) const = default;
};

/// The WAV take's block in the header (docs/ux/master-record.md section 5), in place of the mode and SELECTED lines.
struct WavBlock {
	uint8_t state = 0; ///< take::State: 0 idle (no block), 1 starting, 2 recording, 3 stopping, 4 error
	bool gap = false;
	uint8_t error = 0; ///< take::Error
	std::string time;  ///< The elapsed time, M:SS or H:MM:SS
	std::string name;  ///< The file's name without .WAV, at most 23 characters
	std::string detail;
	uint8_t low = 0;   ///< The disk is low (docs/ux/disk-low.md): 0 no, 1 yes, 2 its word shows. Not 0: also with state 0
	uint32_t left = 0; ///< Seconds of WAV left, with it
	bool operator==(WavBlock const&) const = default;
};
/// An export's block, there too (docs/ux/push-export-page.md section 5), ahead of the take's and HAZE's. Nothing sets it yet: the shared
/// memory comes with the page's way in.
struct ExportBlock {
	enum class Kind : uint8_t { none, working, done, failed } kind = Kind::none;
	int percent = 0; ///< Working: 99 at most
	int things = 0;  ///< Done, but so many things to check
	bool operator==(ExportBlock const&) const = default;
};
/// The screen as shown: everything Painter draws.
struct View {
	Message message = Message::starting;
	/// The start screen (start_screen.h) in the mix's place: the build it names, empty if it isn't known
	std::optional<std::string> start;
	// The header (section 5)
	std::string song;     ///< At most 16 characters; empty with no engine
	bool songDim = false; ///< NO SONG
	std::string mode;     ///< "SESSION - 8 TRACKS"; empty with no song
	std::string selected; ///< The selected track's name, at most 10; empty for none
	bool frozen = false;  ///< HAZE is: said in SELECTED's place, or in the second line of the WAV take's
	WavBlock wav;         ///< The WAV take: shown in place of mode and selected when its state isn't idle
	ExportBlock exporting; ///< Shown in place of all three
	mix::Play play = mix::Play::none; ///< none: no transport (no engine, no song)
	std::string position; ///< "12.3", "COUNT", "STOP"
	std::string bpm;
	bool external = false; ///< EXT CLOCK
	Tile load, cpu, underruns, output;
	// The mix area
	int places = 0; ///< Strips laid out: min(gridCount, 64)
	std::array<Strip, engine_status::kMaxTracks> strips{};
	/// What the song's compressor takes off, whole dB, the most of the last 1.5 s: "-3", "0"; empty while it is off
	std::string reduction;
	std::optional<Banner> banner;
	bool panel = false;
	/// The help page in the mix's place (hdmi_help.h), or none. The panel doesn't show with it
	help::View help = help::View::none;
	uint64_t frames = 0; ///< The Push picture's: the panel is drawn again when it moves on
	bool operator==(View const&) const = default;
};

/// A string as drawn, for checking the rules about text (Painter::log()).
struct Drawn {
	int x, y;
	std::string text;
	int scale;
	uint16_t color; ///< RGB565
	uint16_t on;    ///< What it is drawn on, RGB565
	bool inStrip;
};

/// Draws a View into the kiosk's picture.
class Painter {
public:
	/// Draws what changed since the last draw() into canvas (kWidth x kHeight XRGB, row by row, black at first) and
	/// returns the rectangles it touched. push: the Push's picture (MirrorSnapshot::pixels, the Push's own order), for
	/// the panel; empty: the panel is black.
	std::vector<Rect> draw(View const& view, std::span<uint16_t const> push, std::span<uint32_t> canvas);
	/// Every string drawn from now on is added to log (none: not kept).
	void log(std::vector<Drawn>* log) { log_ = log; }
	/// Every meter the last draw() drew whole, for the tests: x, y, w, h.
	std::vector<Rect> const& meters() const { return meters_; }

private:
	std::vector<Drawn>* log_ = nullptr;
	std::vector<Rect> meters_;
	std::vector<std::string> keys_; ///< What each redraw unit shows, as last drawn
	std::optional<std::string> mixKey_; ///< The mix area's layout as last drawn: another, and all of it is drawn again
	std::optional<Rect> overlay_;       ///< The banner's or panel's rectangle as last drawn
};

/// The screen over time (sections 6 to 8, 10 and 12; the rules are readout.h's).
class Model {
public:
	/// startBuild: the build the start screen names, empty if it isn't known; none: no start screen.
	explicit Model(std::optional<std::string> startBuild = std::nullopt) : startBuild_(std::move(startBuild)) {}

	/// What shows for this read of the shared memory at now (seconds, on a clock that only goes forward). running: an
	/// engine publishes (engineRunning()); boardCpu: the board's CPU, percent, the kiosk's own.
	View const& update(MirrorSnapshot const& snapshot, bool running, double boardCpu, double now);
	View const& view() const { return view_; }

	static constexpr double kStartingSeconds = 20;   ///< Without an engine this long: ENGINE NOT RUNNING
	static constexpr double kNoSongSeconds = 0.5;    ///< Without a song this long: NO SONG (a load doesn't flash)
	static constexpr double kLevelSeconds = 0.25;    ///< A level number changes at most this often
	static constexpr double kUnderrunAlarmSeconds = 30;
	static constexpr double kUnderrunPastSeconds = 60;
	static constexpr double kClipSeconds = 10;

private:
	/// A level number that changes at most every kLevelSeconds, up or down, so it can be read.
	struct LevelNumber {
		std::optional<int> shown;
		std::optional<double> at;
		void update(double db, double now);
	};
	Strip strip(int g, bool covered) const;
	/// update() but for the start screen.
	void look(MirrorSnapshot const& snapshot, bool running, double boardCpu, double now);

	std::optional<std::string> startBuild_;
	start_screen::Watch start_;
	bool starting_ = false; ///< The engine was starting at the last update
	bool updated_ = false;

	View view_{};
	std::optional<double> goneSince_; ///< When there was first no engine
	engine_status::Status shown_{};   ///< The status shown: the last with a song, for kNoSongSeconds after it goes
	std::optional<double> songGone_;
	std::optional<double> heartbeat_;  ///< The levels' last publish seen
	std::optional<uint64_t> dashboards_; ///< The dashboard's last publish seen
	std::array<readout::Ballistics, engine_status::kMaxTracks> meters_{};
	std::array<LevelNumber, engine_status::kMaxTracks> levels_{};
	ReductionHold reduction_;
	int reductionHeld_ = 0;
	readout::LoadAlert loadAlert_;
	readout::Ballistics output_;
	readout::ClipWatch clip_{kClipSeconds};
	readout::UnderrunWatch underruns_{kUnderrunAlarmSeconds, kUnderrunPastSeconds};
	Tile load_{"0%", Alert::quiet};
};

} // namespace surface::hdmi::mixpage
