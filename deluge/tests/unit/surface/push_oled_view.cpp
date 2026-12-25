#include "push_oled_view.h"
#include "font5x7.h"
#include "push_mix_page.h"
#include "readout.h"
#include "surface_mapping.h"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace surface::oled_view {
namespace color = push_page::color;
using push_page::Canvas;

namespace {
constexpr int kLeft = 10, kRight = 690, kPanelWidth = 260;
constexpr int kOledRowsHidden = 4; ///< Rows 0 to 3, and as many pixels of the picture's height go to the keys' names
/// What the keys below the display are off the pages (surface_mapping.h: CC 20 to 27).
constexpr std::string_view kKeys[push_page::kColumns] = {"KNOB 1", "KNOB 2", "SYNTH",  "KIT",
                                                         "MIDI",   "CV",     "KNOB X", "KNOB Y"};

void drawPicture(Canvas const& s, OledImage oled, bool whole) {
	constexpr int kScale = mapping::kOledScale, kX = (kDisplayWidth - 128 * kScale) / 2;
	int const first = whole ? 0 : kOledRowsHidden, top = whole ? 0 : 3;
	for (int y = first; y < 48; y++) {
		for (int x = 0; x < 128; x++) {
			if (oled[size_t(y / 8 * 128 + x)] & (1 << (y % 8))) {
				s.fill(kX + x * kScale, top + (y - first) * kScale, kScale, kScale, color::white);
			}
		}
	}
}

void drawTrack(Canvas const& s, View const& v) {
	int x = kLeft;
	if (!v.number.empty()) {
		s.text(x, 26, v.number, 2, color::dim);
		x += font::width(v.number.size(), 2) + 12;
	}
	s.text(x, 26, readout::fitName(push_page::upper(v.name), size_t((kLeft + kPanelWidth - x + 2) / 12)), 2, color::text);
	s.fill(kLeft, 44, kPanelWidth, 4, v.silent != Silent::no ? push_page::dimmed(v.color) : v.color);
	switch (v.silent) {
	case Silent::no: break;
	case Silent::muted: s.text(kLeft, 59, "MUTED", 2, color::amber); break;
	case Silent::clipOff: s.text(kLeft, 59, "CLIP OFF", 2, color::amber); break;
	case Silent::otherSolo: s.text(kLeft, 59, "OTHER SOLO", 2, color::blue); break;
	}
	if (!v.unsaved.empty()) {
		s.text(kLeft, 84, "NOT SAVED:", 2, color::text);
		s.text(kLeft, 104, v.unsaved, 2, color::text);
	}
}

void drawVolumeBar(Canvas const& s, int x, int y, int w, int position) {
	s.fill(x, y, w, 12, color::trough);
	s.fill(x, y, 1, 12, color::dim);
	s.fill(x + w - 1, y, 1, 12, color::dim);
	int const at = int(std::nearbyint(position * (w - 1) / 128.0)); // halves to even, as the design's renderer
	s.fill(x, y, at + 1, 12, color::text);
	int const gap = std::max(at - 3, 0);
	s.fill(x + gap, y, std::min(at + 4, w) - gap, 12, color::black);
	s.fill(x + std::clamp(at - 1, 0, w - 3), y, 3, 16, color::white);
}

void drawMaster(Canvas const& s, MasterPanel const& m) {
	s.text(kRight, 26, m.shift ? "SHIFT + MASTER" : "MASTER", 2, color::dim);
	if (m.volume) {
		int const position = std::clamp(*m.volume, 0, 128);
		constexpr std::string_view kWords = "SONG VOLUME";
		if (m.touched) {
			s.fill(kRight - 4, 43, font::width(kWords.size(), 2) + 8, 20, color::white);
		}
		s.text(kRight, 46, kWords, 2, m.touched ? color::black : color::white);
		s.text(kRight, 70, std::to_string(engine_status::volumeForDisplay(position)), 3, color::white);
		drawVolumeBar(s, kRight + 50, 74, kPanelWidth - 60, position);
		s.text(kRight, 108, m.under, 2, color::dim);
		return;
	}
	if (m.stops) {
		int const width = font::width(m.does.size(), 3) + 8;
		if (m.touched) {
			s.fill(kRight - 4, 46, width, 27, color::red);
		}
		else {
			s.frame(kRight - 4, 46, width, 27, color::red);
		}
	}
	s.text(kRight, 49, m.does, 3, !m.stops ? color::white : m.touched ? color::black : color::red);
	s.text(kRight, 84, m.under, 2, m.lasting ? color::amber : color::dim);
}

void drawKeys(Canvas const& s, View const& v) {
	for (int i = 0; i < push_page::kColumns; i++) {
		int const x = i * push_page::kColumnWidth + 2;
		bool const on = v.keys[size_t(i)];
		if (on) {
			s.fill(x, 140, 116, 20, color::white);
		}
		else {
			s.frame(x, 140, 116, 20, color::dim);
		}
		s.center(x, 143, 116, kKeys[i], 2, on ? color::black : color::white);
	}
}
} // namespace

View viewOf(engine_status::Status const& status) {
	View v;
	v.master.shown = status.song;
	if (!status.song || status.currentTrack < 0
	    || status.currentTrack >= std::min(status.trackCount, engine_status::kMaxTracks)) {
		return v;
	}
	engine_status::Track const& track = status.tracks[status.currentTrack];
	v.track = true;
	int const columns = std::min(status.gridCount, engine_status::kMaxTracks);
	auto const* const place = std::find(status.grid, status.grid + columns, uint8_t(status.currentTrack));
	if (place != status.grid + columns) {
		v.number = std::to_string(place - status.grid + 1);
	}
	v.name = track.name;
	v.color = push_page::trackColor(track.hue);
	if (mix::silenced(track, status)) {
		v.silent = track.muted ? Silent::muted : track.off ? Silent::clipOff : Silent::otherSolo;
	}
	return v;
}

bool needsAllRows(OledImage oled) {
	return std::ranges::any_of(oled.first(128), [](uint8_t column) { return (column & 0x0F) != 0; });
}

void render(View const& view, OledImage oled, push_page::Pixels pixels) {
	std::ranges::fill(pixels, color::black);
	Canvas const s{pixels};
	bool const whole = needsAllRows(oled);
	drawPicture(s, oled, whole);
	if (view.track) {
		drawTrack(s, view);
	}
	if (view.master.shown) {
		drawMaster(s, view.master);
	}
	if (!whole) {
		drawKeys(s, view);
	}
}

} // namespace surface::oled_view
