#include "surface_mapping.h"

namespace surface::mapping {

namespace {
struct PaletteEntry {
	uint8_t index, r, g, b;
};
/// Push 2 doc, Default Color Palettes (subset): the RGB entries Ableton says will most likely be kept.
constexpr PaletteEntry kPalette[] = {
    {0, 0, 0, 0},         // black
    {122, 204, 204, 204}, // white
    {123, 64, 64, 64},    // light gray
    {124, 20, 20, 20},    // dark gray
    {125, 0, 0, 255},     // blue
    {126, 0, 255, 0},     // green
    {127, 255, 0, 0},     // red
};
} // namespace

uint8_t paletteIndex(uint8_t r, uint8_t g, uint8_t b) {
	uint8_t best = 0;
	int bestDistance = -1;
	for (auto const& e : kPalette) {
		int dr = r - e.r;
		int dg = g - e.g;
		int db = b - e.b;
		int distance = dr * dr + dg * dg + db * db;
		if (bestDistance < 0 || distance < bestDistance) {
			best = e.index;
			bestDistance = distance;
		}
	}
	return best;
}

} // namespace surface::mapping
