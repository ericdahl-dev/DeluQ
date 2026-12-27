// What every page the host draws on the Push 2's display shares (the designs: docs/ux/push-mix-page.md, sections 2 to 4
// and 7 to 9, and docs/ux/push-device-page.md): the picture and drawing on it, the colors, and the parts that are the
// same on each page, in the same places: the engine's health and the transport on the right of the top strip, the
// tracks' name keys over the buttons below the display, the popup's banner and the OLED's dock. Pure: the pages
// themselves are push_mix_page.h and push_device_page.h.
#pragma once
#include "push2_frame.h"
#include "readout.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace surface::push_page {

constexpr int kColumns = 8;       ///< One under each encoder
constexpr int kColumnWidth = 120; ///< Column i starts at x 120i
constexpr size_t kPixels = size_t(kDisplayWidth) * kDisplayHeight;
/// A page's picture: RGB565 (red in the top 5 bits), row by row, 960 a row.
using Pixels = std::span<uint16_t, kPixels>;

/// The pages' colors, RGB565 (Mix page design, section 4).
namespace color {
constexpr uint16_t black = 0x0000;
constexpr uint16_t white = 0xFFFF;  ///< Names, song, position, BPM, peak line, volume, fader mark
constexpr uint16_t text = 0xCE59;   ///< Peak values, bank
constexpr uint16_t dim = 0x8C71;    ///< Types, quiet readouts, labels, ticks, a dimmed track's volume and fader mark
constexpr uint16_t green = 0x4E2D;  ///< Level to -6 dB, play
constexpr uint16_t amber = 0xFD00;  ///< Level -6 to 0 dB, MUTE, warnings
constexpr uint16_t red = 0xFACA;    ///< Level over 0 dB, alarms, record
constexpr uint16_t blue = 0x5D7F;   ///< SOLO
constexpr uint16_t trough = 0x2124; ///< An empty meter
constexpr uint16_t line = 0x4208;   ///< Rules and quiet outlines: decoration only (the HDMI screen's)
} // namespace color

/// An RGB565 color as 8 bits a channel, each widened by repeating its top bits.
struct Rgb {
	int r, g, b;
};
Rgb rgbOf(uint16_t rgb565);

/// A track's color from its hue (engine_status::Track::hue, 0 to 191): the hue at full brightness, then mixed toward
/// white an eighth at a time until it has 7:1 contrast on black, so it works as an outline and as a fill under black.
uint16_t trackColor(int hue);
/// A color dimmed: each channel times 3/5. For a track the engine wouldn't play.
uint16_t dimmed(uint16_t rgb565);

/// Text as the pages show it: the font has capitals only.
std::string upper(std::string_view text);

/// Drawing on a picture. What is outside it isn't drawn.
struct Canvas {
	Pixels pixels;
	void fill(int x, int y, int w, int h, uint16_t c) const;
	void frame(int x, int y, int w, int h, uint16_t c) const;
	void text(int x, int y, std::string_view text, int scale, uint16_t c) const;
	void right(int x, int y, std::string_view text, int scale, uint16_t c) const;
	void center(int x, int y, int w, std::string_view text, int scale, uint16_t c) const;
};

using readout::Alert;
/// A health readout: quiet is DIM text, past AMBER text, a warning an AMBER box, an alarm a RED box.
struct Readout {
	std::string value;
	Alert alert = Alert::quiet;
	bool operator==(Readout const&) const = default;
};

enum class Play : uint8_t { none, playing, recording, stopped };

/// The right of the top strip, from x 346 on.
struct Strip {
	Readout load; ///< The audio routine's share of real time
	Readout underruns;
	Readout output; ///< The output's peak in dBFS, or CLIP
	Play play = Play::none;
	std::string position; ///< "12.3", "COUNT", "STOP"
	std::string bpm;
	bool external = false; ///< Playing to a clock from outside: EXT, not BPM
	std::string bank;      ///< "9-16/24", or empty when the window shows every track
	bool operator==(Strip const&) const = default;
};
void drawStrip(Canvas const& s, Strip const& strip);
/// Its parts, for a page that lays the strip out its own way: one health readout with its two small labels, in a box
/// when it warns; and the play state, position, BPM and bank, from x 606 on.
void drawReadout(Canvas const& s, int x, int w, std::string_view top, std::string_view bottom, Readout const& readout);
void drawTransport(Canvas const& s, Strip const& strip);
/// On a page whose strip has room for one readout, at x 512: the most serious that isn't quiet, an underrun, then the output,
/// then the load; or none. False: none is drawn.
bool drawWorstReadout(Canvas const& s, Strip const& strip);
bool anyReadout(Strip const& strip);
/// A key over column i, for what the button above it chooses (the Mix page's VOLUME and PAN, the Device page's
/// pages): the one chosen filled.
void drawKey(Canvas const& s, int i, std::string_view name, bool chosen);

/// A track's name over its button below the display.
struct NameKey {
	bool shown = false;    ///< A track: the column is black without one
	std::string name;      ///< At most 9 characters (readout::fitName())
	uint16_t color = 0;    ///< trackColor(), full
	bool selected = false; ///< The current clip's track
	bool dimmed = false;   ///< The engine wouldn't play it: muted, off, or silenced by another's solo
	/// Letting go of Mute or Solo now switches it: black on white (docs/ux/push-everyday.md section 3)
	bool tapped = false;
	/// Selected, but it isn't what the page shows: the wide outline and white words, not filled
	bool outlined = false;
	bool operator==(NameKey const&) const = default;
};
/// What the key of a tap's target says when the tap switches its clip on, in place of its name.
constexpr std::string_view kStartNow = "START NOW";
/// Column i's. The caller checks shown.
void drawNameKey(Canvas const& s, int i, NameKey const& key);

/// Words in place of the page's columns: "NO SONG".
void drawMessage(Canvas const& s, std::string_view message);

/// What lies over a page: the OLED's picture docked in the middle, or else a popup's banner, or neither (no text).
void drawOver(Canvas const& s, bool dock, std::string_view popup, OledImage oled);

} // namespace surface::push_page
