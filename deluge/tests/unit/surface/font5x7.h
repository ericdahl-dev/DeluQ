// The host's one font (Dex hkilmnqg): 5x7 capitals, digits and some punctuation, in 6x8 cells. The HDMI kiosk draws it
// as 32-bit pixels (hdmi_mirror.h, drawText()), the Push's Mix page as RGB565 (push_mix_page.h): the glyphs are here,
// once, and each draws them its own way through draw(). Pure, no I/O.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace surface::font {

constexpr int kCellWidth = 6; ///< A glyph's 5 columns and a blank one
constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;

/// A character's 7 rows, top first, each row's 5 bits leftmost first (bit 4 the left column); null for a character the
/// font doesn't draw (lower case among them, and space).
uint8_t const* glyph(char c);

/// How wide this many characters are at this scale: the last cell's blank column isn't counted.
constexpr int width(size_t characters, int scale) {
	return characters == 0 ? 0 : (kCellWidth * int(characters) - 1) * scale;
}

/// Calls plot(x, y) for each screen pixel the text lights at this scale, character i's cell at (x + i * 6 * scale, y).
/// A character with no glyph leaves its cell empty. plot is given every pixel, on the screen or not.
template <class Plot>
void draw(std::string_view text, int scale, int x, int y, Plot&& plot) {
	for (size_t i = 0; i < text.size(); i++) {
		uint8_t const* const rows = glyph(text[i]);
		if (rows == nullptr) {
			continue;
		}
		int const left = x + int(i) * kCellWidth * scale;
		for (int row = 0; row < kGlyphHeight; row++) {
			for (int column = 0; column < kGlyphWidth; column++) {
				if (!(rows[row] & (0x10 >> column))) {
					continue;
				}
				for (int dy = 0; dy < scale; dy++) {
					for (int dx = 0; dx < scale; dx++) {
						plot(left + (column * scale) + dx, y + row * scale + dy);
					}
				}
			}
		}
	}
}

} // namespace surface::font
