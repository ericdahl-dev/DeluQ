#include "push_page.h"
#include "font5x7.h"
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace surface::push_page {
namespace {
constexpr int W = kDisplayWidth;
constexpr int H = kDisplayHeight;

// --- Colors, as the design's renderer computes them (docs/ux/push_mix_page.py) ---
uint16_t to565(int r, int g, int b) {
	return uint16_t(r >> 3 << 11 | g >> 2 << 5 | b >> 3);
}
/// Python's round(): halves to even, as nearbyint() in the default rounding mode.
int roundEven(double v) {
	return int(std::nearbyint(v));
}
double luminance(uint16_t c) {
	Rgb const rgb = rgbOf(c);
	auto linear = [](int v) {
		double const s = v / 255.0;
		return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
	};
	return 0.2126 * linear(rgb.r) + 0.7152 * linear(rgb.g) + 0.0722 * linear(rgb.b);
}
double contrastOnBlack(uint16_t c) {
	return (luminance(c) + 0.05) / 0.05;
}

/// The table of track colors, made once.
std::array<uint16_t, 192> const& trackColors() {
	static std::array<uint16_t, 192> const colors = [] {
		std::array<uint16_t, 192> table{};
		for (int hue = 0; hue < 192; hue++) {
			// RGB::fromHue(): a raised cosine for each channel, red at 0, green 64, blue 128; scaled so the largest is 255.
			double parts[3];
			for (int channel = 0; channel < 3; channel++) {
				int const d = std::abs(hue - channel * 64);
				int const away = std::min(d, 192 - d);
				parts[channel] = away < 64 ? (1 + std::cos(std::numbers::pi * away / 64)) / 2 : 0;
			}
			double const top = std::max({parts[0], parts[1], parts[2]});
			int rgb[3];
			for (int channel = 0; channel < 3; channel++) {
				rgb[channel] = roundEven(255 * parts[channel] / top);
			}
			table[hue] = color::white;
			for (int step = 0; step <= 8; step++) {
				auto toward = [&](int v) { return roundEven(v + (255 - v) * step / 8.0); };
				uint16_t const c = to565(toward(rgb[0]), toward(rgb[1]), toward(rgb[2]));
				if (contrastOnBlack(c) >= 7) {
					table[hue] = c;
					break;
				}
			}
		}
		return table;
	}();
	return colors;
}

void drawDock(Canvas const& s, OledImage oled) {
	constexpr int kLeft = 352, kTop = 44;
	s.fill(351, kTop, 258, 96, color::black);
	for (int y = 0; y < 48; y++) {
		for (int x = 0; x < 128; x++) {
			if (oled[(y / 8) * 128 + x] & (1 << (y % 8))) {
				s.fill(kLeft + 2 * x, kTop + 2 * y, 2, 2, color::white);
			}
		}
	}
	s.frame(351, kTop, 258, 96, color::white);
}
} // namespace

Rgb rgbOf(uint16_t c) {
	int const r = c >> 11, g = c >> 5 & 63, b = c & 31;
	return {r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2};
}

uint16_t trackColor(int hue) {
	return trackColors()[size_t(((hue % 192) + 192) % 192)];
}

uint16_t dimmed(uint16_t rgb565) {
	Rgb const c = rgbOf(rgb565);
	return to565(c.r * 3 / 5, c.g * 3 / 5, c.b * 3 / 5);
}

std::string upper(std::string_view text) {
	std::string out(text);
	for (char& c : out) {
		c = char(std::toupper(static_cast<unsigned char>(c)));
	}
	return out;
}

void Canvas::fill(int x, int y, int w, int h, uint16_t c) const {
	int const x0 = std::max(x, 0), x1 = std::min(x + w, W);
	for (int row = std::max(y, 0); row < std::min(y + h, H); row++) {
		std::fill(&pixels[size_t(row) * W + x0], &pixels[size_t(row) * W + std::max(x0, x1)], c);
	}
}

void Canvas::frame(int x, int y, int w, int h, uint16_t c) const {
	fill(x, y, w, 1, c);
	fill(x, y + h - 1, w, 1, c);
	fill(x, y, 1, h, c);
	fill(x + w - 1, y, 1, h, c);
}

void Canvas::text(int x, int y, std::string_view text, int scale, uint16_t c) const {
	font::draw(text, scale, x, y, [&](int px, int py) {
		if (px >= 0 && px < W && py >= 0 && py < H) {
			pixels[size_t(py) * W + px] = c;
		}
	});
}

void Canvas::right(int x, int y, std::string_view t, int scale, uint16_t c) const {
	text(x - font::width(t.size(), scale), y, t, scale, c);
}

void Canvas::center(int x, int y, int w, std::string_view t, int scale, uint16_t c) const {
	text(x + (w - font::width(t.size(), scale)) / 2, y, t, scale, c);
}

void drawReadout(Canvas const& s, int x, int w, std::string_view top, std::string_view bottom, Readout const& r) {
	uint16_t color = color::dim;
	switch (r.alert) {
	case Alert::quiet: break;
	case Alert::past: color = color::amber; break;
	case Alert::warning:
		s.fill(x, 0, w, 20, color::amber);
		color = color::black;
		break;
	case Alert::alarm:
		s.fill(x, 0, w, 20, color::red);
		color = color::black;
		break;
	}
	s.text(x + 3, 2, top, 1, color);
	s.text(x + 3, 11, bottom, 1, color);
	s.text(x + 7 + font::width(std::max(top.size(), bottom.size()), 1), 3, r.value, 2, color);
}

void drawStrip(Canvas const& s, Strip const& p) {
	drawReadout(s, 346, 85, "AUDIO", "LOAD", p.load);
	drawReadout(s, 434, 75, "UNDER", "RUNS", p.underruns);
	drawReadout(s, 512, 81, "OUT", "DBFS", p.output);
	drawTransport(s, p);
}

bool anyReadout(Strip const& p) {
	return p.underruns.alert != Alert::quiet || p.output.alert != Alert::quiet || p.load.alert != Alert::quiet;
}

bool drawWorstReadout(Canvas const& s, Strip const& p) {
	if (p.underruns.alert != Alert::quiet) {
		drawReadout(s, 512, 81, "UNDER", "RUNS", p.underruns);
	}
	else if (p.output.alert != Alert::quiet) {
		drawReadout(s, 512, 81, "OUT", "DBFS", p.output);
	}
	else if (p.load.alert != Alert::quiet) {
		drawReadout(s, 512, 81, "AUDIO", "LOAD", p.load);
	}
	return anyReadout(p);
}

void drawKey(Canvas const& s, int i, std::string_view name, bool chosen) {
	int const x = i * kColumnWidth + 2;
	if (chosen) {
		s.fill(x, 0, kColumnWidth - 4, 20, color::white);
	}
	else {
		s.frame(x, 0, kColumnWidth - 4, 20, color::dim);
	}
	s.center(x, 3, kColumnWidth - 4, name, 2, chosen ? color::black : color::white);
}

void drawTransport(Canvas const& s, Strip const& p) {
	switch (p.play) {
	case Play::none: break;
	case Play::playing:
		for (int i = 0; i < 12; i++) {
			s.fill(606, 4 + i, 12 - std::abs(i * 2 - 11) / 2 * 2, 1, color::green);
		}
		break;
	case Play::recording: {
		constexpr int widths[12] = {4, 8, 10, 12, 12, 12, 12, 12, 12, 10, 8, 4};
		for (int i = 0; i < 12; i++) {
			s.fill(606 + (12 - widths[i]) / 2, 4 + i, widths[i], 1, color::red);
		}
		break;
	}
	case Play::stopped: s.fill(606, 4, 12, 12, color::dim); break;
	}
	if (p.play != Play::none) {
		s.text(626, 3, p.position, 2, p.play == Play::stopped ? color::dim : color::white);
		s.right(814, 3, p.bpm, 2, color::white);
		s.text(818, 10, p.external ? "EXT" : "BPM", 1, color::dim);
	}
	s.right(956, 3, p.bank, 2, color::text);
}

void drawNameKey(Canvas const& s, int i, NameKey const& c) {
	int const x = i * kColumnWidth;
	if (c.tapped) {
		s.fill(x + 2, 140, 116, 20, color::white);
		s.center(x + 2, 143, 116, c.name, 2, color::black);
	}
	else if (c.selected && c.outlined) {
		s.fill(x + 2, 140, 116, 20, c.dimmed ? dimmed(c.color) : c.color);
		s.fill(x + 4, 142, 112, 16, color::black);
		s.center(x + 2, 143, 116, c.name, 2, c.dimmed ? color::dim : color::white);
	}
	else if (c.selected) {
		s.fill(x + 2, 140, 116, 20, c.color);
		if (c.dimmed) {
			s.fill(x + 4, 142, 112, 16, color::black);
		}
		s.center(x + 2, 143, 116, c.name, 2, c.dimmed ? color::dim : color::black);
	}
	else {
		s.frame(x + 2, 140, 116, 20, c.dimmed ? dimmed(c.color) : c.color);
		s.center(x + 2, 143, 116, c.name, 2, c.dimmed ? color::dim : color::white);
	}
}

void drawMessage(Canvas const& s, std::string_view message) {
	s.center(0, 81, W, message, 3, color::text);
}

void drawOver(Canvas const& s, bool dock, std::string_view popup, OledImage oled) {
	if (dock) {
		drawDock(s, oled);
	}
	else if (!popup.empty()) {
		s.fill(0, 44, W, 28, color::white);
		s.fill(2, 46, W - 4, 24, color::black);
		s.center(0, 48, W, popup, 3, color::white);
	}
}

} // namespace surface::push_page
