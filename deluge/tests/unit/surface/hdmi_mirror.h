// The HDMI mirror's pure parts: the Push 2 display frames (displayFrame()'s 960x160) as pixels, scaled up for the UNO
// Q's HDMI output, with a status line under them. No I/O: the X11 window is hdmi_kiosk.cpp's.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace surface::hdmi {

constexpr int kFrameWidth = 960;  ///< The Push 2 display's
constexpr int kFrameHeight = 160;
constexpr int kCellWidth = 6;      ///< The status line's font: 5x7 glyphs in 6x8 cells
constexpr int kCellHeight = 8;
constexpr int kStatusColumns = 80; ///< Characters the status line has room for across the screen

/// A Push 2 display frame (displayFrame()'s 160 lines of 2048 bytes, mask applied) as its 960x160 pixels, RGB565, row
/// by row: the mask taken off and each line's 128 filler bytes dropped. Empty if the frame isn't kDisplayFrameBytes.
std::vector<uint16_t> framePixels(std::span<uint8_t const> frame);

/// An RGB565 color (red in the top 5 bits) as the kiosk's 32-bit XRGB (0x00RRGGBB), each channel widened by repeating
/// its top bits: red r << 3 | r >> 2, green g << 2 | g >> 4, blue b << 3 | b >> 2.
constexpr uint32_t xrgb(uint16_t rgb565) {
	uint32_t const red = rgb565 >> 11, green = (rgb565 >> 5) & 0x3F, blue = rgb565 & 0x1F;
	return (red << 3 | red >> 2) << 16 | (green << 2 | green >> 4) << 8 | (blue << 3 | blue >> 2);
}
/// A pixel in the Push's own order (blue in the top 5 bits, red in the bottom 5: framePixels()) as RGB565.
constexpr uint16_t fromPushOrder(uint16_t pixel) {
	return uint16_t((pixel & 0x1F) << 11 | (pixel & 0x07E0) | pixel >> 11);
}

struct Rect {
	int x, y, width, height;
	bool operator==(Rect const&) const = default;
};

/// Where things go on a screen: the frame at the largest whole scale that fits the width (at least 1), with the status
/// line's band under it (one text line, a gap of one line above it), the two centered as a block. On a screen too small
/// for them, the frame is cropped to the screen, keeping its middle, and the block starts at the top: every rect is on
/// the screen (an empty status band if there's no room for it).
struct Layout {
	int scale;      ///< Each frame pixel is scale x scale screen pixels
	Rect frame;     ///< Where the scaled frame shows, on the screen
	int frameLeft;  ///< Where in the scaled frame (960 x scale by 160 x scale) that shown part starts
	int frameTop;
	Rect status;    ///< The status line's band: the screen's width, one text line high
	int textScale;  ///< Each font pixel is textScale x textScale screen pixels: 80 characters fit the width
};
Layout layoutFor(int screenWidth, int screenHeight);

/// Draws a frame's pixels (framePixels(): 960x160, the Push 2's 16-bit pixels, blue in the top 5 bits and red in the
/// bottom 5, as spike 01 drew them) at this scale into 32-bit XRGB pixels (0x00RRGGBB), as an X11 24-bit image holds
/// them: frame pixel (x, y) fills out[(y * scale + dy) * stride + x * scale + dx] for dx, dy below scale. Draws nothing if
/// the pixels aren't 960x160 or out is too small.
void scaleFrame(std::span<uint16_t const> pixels, int scale, std::span<uint32_t> out, int stride);

/// Draws the mirror's border into the whole screen's picture: dim, 2 pixels, just outside the frame, so the mirror's
/// edges show while the Push 2's display is black.
void drawBorder(Layout const& layout, std::span<uint32_t> screen, int stride);

/// Draws a frame's pixels into the whole screen's picture where the layout puts them, scaled: all of it, or the part that
/// fits a small screen. scaled is the caller's scratch space, kept between frames.
void drawFrame(std::span<uint16_t const> pixels, Layout const& layout, std::vector<uint32_t>& scaled,
               std::span<uint32_t> screen, int stride);

/// What the status line says.
struct Readings {
	bool engineRunning;     ///< Whether an engine is publishing frames (its heartbeat is fresh)
	double audioLoad;       ///< The audio routine's share of real time, percent: the engine's headroom figure
	double boardCpu;        ///< The whole board's CPU, percent of all its cores
	uint64_t underruns;     ///< Times the sound card ran dry since the engine started playing
	int32_t outputPeak;     ///< The loudest sample lately, as a magnitude (full scale 2^31 - 1); 0 for silence
	double fps;             ///< How often the HDMI picture was redrawn lately, per second
};

/// The status line: upper case (the font has no lower case), at most kStatusColumns characters.
std::string statusLine(Readings const& readings);

/// Draws text in the built-in 5x7 font (upper case, digits, space and . % - : / _ + # & ' , ! ( ); anything else is a blank cell) at
/// this scale, in this XRGB color, into out (stride pixels a row): character i's 6x8 cell has its top-left at
/// (x + i * 6 * scale, y). Only lit font pixels are drawn; what falls outside out is skipped.
void drawText(std::string_view text, int scale, uint32_t color, std::span<uint32_t> out, int stride, int x, int y);

/// Whether the font draws this character at all (upper case, digits and the punctuation above; not a space).
bool hasGlyph(char c);

/// The whole board's CPU time from /proc/stat's text, in clock ticks: busy (all but idle and iowait) and total, from
/// its first line ("cpu  user nice system idle iowait irq softirq steal ..."). None if that line isn't there.
struct CpuTimes {
	uint64_t busy;
	uint64_t total;
};
std::optional<CpuTimes> boardCpuTimes(std::string_view procStat);

} // namespace surface::hdmi
