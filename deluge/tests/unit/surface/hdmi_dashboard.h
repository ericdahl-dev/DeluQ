// The HDMI kiosk's dashboard (Dex bypuh0jq, HDMI stage 2): what the engine is doing, large enough to read across a
// room, in the part of the screen under the Push 2's mirror. The song and the track last worked on; tiles for the
// tempo, play position, audio load, board CPU, underruns and output level; and a level meter for each of the song's
// tracks. Read-only. Pure, like hdmi_mirror.h: it draws into the kiosk's picture and says which parts changed, which is
// all the kiosk sends to the screen (ADR 0007: a busy picture costs the engine through the shared memory bus).
#pragma once
#include "hdmi_mirror.h"
#include "hdmi_shared.h"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace surface::hdmi {

// The kiosk's colors (0x00RRGGBB), on black.
constexpr uint32_t kTextColor = 0xC8C8C8;
constexpr uint32_t kLineColor = 0x303030;
constexpr uint32_t kAlertColor = 0xFF3030; ///< Underruns, and levels over full scale

/// The whole screen: the mirror and, if there is room, the dashboard under it.
struct Page {
	Layout mirror;  ///< With a dashboard, at the top of the screen, at the same scale, with an empty status band
	Rect dashboard; ///< Empty if there's no room: the mirror is then layoutFor()'s, with its status line
};
Page pageFor(int screenWidth, int screenHeight);

/// What the dashboard shows.
struct DashboardReadings {
	Readings engine{};         ///< As the status line's
	uint64_t published = 0;    ///< How many times data was published (MirrorSnapshot::dashboards): the meters move on
	                           ///< when it changes
	DashboardData data{};
};

enum class Look : uint8_t {
	plain,
	alert, ///< The value in kAlertColor
	fault, ///< The whole tile filled with kAlertColor, its text black: something went wrong just now
};

/// What went wrong lately.
struct Faults {
	bool underrun = false; ///< The sound card ran dry in the last kUnderrunHoldSeconds
	bool clip = false;     ///< The output reached full scale in the last kClipHoldSeconds
};
constexpr double kUnderrunHoldSeconds = 30;
constexpr double kClipHoldSeconds = 10;

/// Tells faults that just happened from old ones. The first count of underruns it sees is old, and so is one lower than
/// the last: another run of the engine.
class FaultWatch {
public:
	Faults update(Readings const& engine, double now);

private:
	std::optional<uint64_t> underruns_;
	std::optional<double> rose_; ///< When the count last did
	std::optional<double> over_; ///< When the output last was
};

/// Which frame the mirror shows: the engine's latest, and none while there is no engine, so that a dead one's last
/// picture doesn't look alive.
class MirrorWatch {
public:
	/// Whether this frame (counted from 1) is to be drawn. shown() says it was: a read of its pixels may fail first.
	bool wants(bool engineRunning, uint64_t frames) const;
	void shown(uint64_t frames);
	/// Whether the mirror is to be cleared now: once each time the engine goes.
	bool clears(bool engineRunning);

private:
	std::optional<uint64_t> shown_;
};

/// The engine stops and starts again every 300 s (deluq-engine.service), and at boot the kiosk may be up first: this
/// long without one is no fault yet.
constexpr double kStartingSeconds = 20;

/// A tile's three lines.
struct Tile {
	std::string label;
	std::string value;
	std::string note;
	Look look = Look::plain;
	bool operator==(Tile const&) const = default;
};
constexpr int kTiles = 5;
/// Play position (the largest, two columns wide), BPM, loads (the audio routine's over the board's CPU), underruns and
/// output level. With no engine, only the board's CPU.
std::array<Tile, kTiles> tilesFor(DashboardReadings const& readings, Faults faults = {});

/// The line over the tiles: the song's name at the left, and the track last worked on at the right.
struct Heading {
	std::string song;
	std::string track;
};
Heading headingFor(DashboardReadings const& readings);

/// The mix level that plays at full scale (0 dBFS) on its own with the song's volume at its default and its compressor
/// at rest: where the meters' 0 dB is. Measured through the engine's own render and output stage by HeadlessTests
/// (MixFullScaleIsWhereTheCodecClips), 25 dB below the mix's own 2^31. It adds up: the song's volume halves the mix,
/// the master compressor's make-up gain (its base gain and the post-FX volume) takes it to 0.146 of what it was, and
/// 2^24 after that is full scale (audio_engine.cpp: halved, then up AUDIO_OUTPUT_GAIN_DOUBLINGS, 8).
constexpr int32_t kMixFullScale = 114800000;
constexpr double kMeterBottomDb = -48; ///< An empty meter
constexpr double kMeterTopDb = 6;      ///< A full one: over 0 dB it is kAlertColor
/// How far up a meter this many pixels high this sample magnitude reaches: in dB, evenly, from bottom to top.
int meterHeight(int32_t peak, int pixels);

/// Draws the dashboard into the kiosk's picture.
class Dashboard {
public:
	/// area: where it goes in the picture (pageFor()).
	explicit Dashboard(Rect area);
	/// Draws what changed since the last draw() into canvas (stride pixels a row, black at first), and returns the
	/// parts it touched. now: seconds, on a clock that only goes forward.
	std::vector<Rect> draw(DashboardReadings const& readings, double now, std::span<uint32_t> canvas, int stride);

private:
	/// A line of text in a fixed place, drawn again only when it changes.
	struct Line {
		Rect rect{};
		int scale = 1;       ///< The largest the text is drawn at: it shrinks to fit
		bool right = false;  ///< Against the right edge
		bool center = false;
		std::string shown{};
		uint32_t color = 0;
		uint32_t background = 0;
	};
	/// A tile's place: its box, filled for a fault, and its label, value and note in it.
	struct TileBox {
		Rect box{};
		std::array<Line, 3> lines{};
		bool filled = false;
	};
	enum class Engine : uint8_t { running, starting, off };
	struct Meter {
		Rect bar{};
		Line name;
		std::string label; ///< MIDI or CV, for a track with no sound here: that, and no meter
		int height = 0;    ///< As drawn, in pixels
		double level = 0;  ///< Where it stands between publishes, in pixels
	};
	struct Canvas {
		std::span<uint32_t> pixels;
		int stride;
		void fill(Rect rect, uint32_t color) const;
	};
	/// The line over the tiles: the song and the track, or that there is no engine.
	void drawHeading(DashboardReadings const& readings, Engine engine, Canvas const& canvas,
	                 std::vector<Rect>& changed);
	void drawTile(TileBox& place, Tile const& tile, Canvas const& canvas, std::vector<Rect>& changed);
	void drawMeters(DashboardReadings const& readings, Canvas const& canvas, std::vector<Rect>& changed);
	/// Draws a track's column: its meter as it stands, or its label.
	void drawColumn(Meter const& meter, Canvas const& canvas) const;
	void drawLine(Line& line, std::string text, uint32_t color, Canvas const& canvas, std::vector<Rect>& changed);
	/// How the meters are laid out: another layout, and all of them are drawn again.
	struct Plan {
		int tracks = 0;
		int scale = 1;       ///< The names' text
		size_t letters = 0;  ///< What fits under a meter
		bool numbers = false; ///< The tracks' numbers, not their names: too many tracks for names
		bool operator==(Plan const&) const = default;
	};
	int columnWidth(int tracks) const;
	Plan planFor(std::vector<std::string> const& names) const;
	/// Draws the meters' part of the page for this plan: the scale, and room for a column per track. Tracks that were
	/// there before keep their levels.
	void layOutMeters(Plan const& plan, std::vector<std::string> const& names, Canvas const& canvas);
	void drawMeter(Meter& meter, int height, Canvas const& canvas, std::vector<Rect>& changed);
	uint32_t meterPixel(int y, int height) const;

	Rect area_;
	int unit_; ///< Screen pixels per font pixel of the smallest large text: 4 on a 1920-wide screen
	Rect heading_{};
	Line song_, track_, message_; ///< The message, with no engine, in place of the two others
	Engine engine_ = Engine::running;
	std::optional<double> goneSince_; ///< When there was first no engine
	FaultWatch faults_;
	std::array<TileBox, kTiles> tiles_;
	Rect meterArea_{};
	int barTop_ = 0, barHeight_ = 0;
	std::vector<Meter> meters_;
	Plan plan_;
	std::vector<std::string> names_; ///< The tracks' names, as last drawn
	uint64_t published_ = 0;
	bool drawn_ = false; ///< Whether the lines between the parts are
};

} // namespace surface::hdmi
