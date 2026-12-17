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

/// A tile's three lines.
struct Tile {
	std::string label;
	std::string value;
	std::string note;
	bool alert = false; ///< The value in kAlertColor
	bool operator==(Tile const&) const = default;
};
constexpr int kTiles = 6;
/// BPM, play position, audio load, board CPU, underruns and output level. With no engine, only the board's CPU has a
/// value.
std::array<Tile, kTiles> tilesFor(DashboardReadings const& readings);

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
	/// parts it touched.
	std::vector<Rect> draw(DashboardReadings const& readings, std::span<uint32_t> canvas, int stride);

private:
	/// A line of text in a fixed place, drawn again only when it changes.
	struct Line {
		Rect rect{};
		int scale = 1;       ///< The largest the text is drawn at: it shrinks to fit
		bool right = false;  ///< Against the right edge
		bool center = false;
		std::string shown{};
		uint32_t color = 0;
	};
	struct Meter {
		Rect bar{};
		Line name;
		int height = 0;    ///< As drawn, in pixels
		double level = 0;  ///< Where it stands between publishes, in pixels
	};
	struct Canvas {
		std::span<uint32_t> pixels;
		int stride;
		void fill(Rect rect, uint32_t color) const;
	};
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
	/// Draws the empty meters' part of the page for this plan: the scale and a column per track. Tracks that were there
	/// before keep their levels.
	void layOutMeters(Plan const& plan, std::vector<std::string> const& names, Canvas const& canvas);
	void drawMeter(Meter& meter, int height, Canvas const& canvas, std::vector<Rect>& changed);
	uint32_t meterPixel(int y, int height) const;

	Rect area_;
	int unit_; ///< Screen pixels per font pixel of the smallest large text: 4 on a 1920-wide screen
	Line song_, track_;
	std::array<std::array<Line, 3>, kTiles> tiles_; ///< Label, value, note
	Rect meterArea_{};
	int barTop_ = 0, barHeight_ = 0;
	std::vector<Meter> meters_;
	Plan plan_;
	std::vector<std::string> names_; ///< The tracks' names, as last drawn
	uint64_t published_ = 0;
	bool drawn_ = false; ///< Whether the lines between the parts are
};

} // namespace surface::hdmi
