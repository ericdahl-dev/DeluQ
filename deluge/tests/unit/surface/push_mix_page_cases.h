// The Push Mix page's design cases as pages (docs/ux/push_mix_page.py draws the same), for MixPageShot and the pages that
// stand on it.
#pragma once
#include "push_mix_page.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace surface::mix::cases {
struct Row {
	char const* name;
	char const* kind;
	int hue;
	double db;   // NAN: silent
	double hold; // NAN: silent
	int volume;  // the volume knob's position, 0 to 128; kNoVolume: MIDI and CV
};
inline constexpr int kNoVolume = -1;

inline int heightOf(double db) {
	return std::isnan(db) ? 0 : meterHeight(db);
}
inline std::string peakOf(double db) {
	if (std::isnan(db) || std::nearbyint(db) < kMeterBottomDb) {
		return "";
	}
	int const n = int(std::nearbyint(db));
	char text[16];
	std::snprintf(text, sizeof text, db > 0 ? "+%d" : "%d", n);
	return text;
}

inline Column columnOf(int number, Row const& r, bool selected) {
	Column c;
	c.shown = true;
	c.heading = r.volume == kNoVolume ? std::to_string(number) + " " + r.kind : std::to_string(number);
	if (r.volume != kNoVolume) {
		c.volume = r.volume;
	}
	c.name = readout::fitName(r.name, 9);
	c.color = trackColor(r.hue);
	c.selected = selected;
	c.metered = std::string(r.kind) != "MIDI" && std::string(r.kind) != "CV";
	c.level = heightOf(r.db);
	c.hold = heightOf(r.hold);
	c.peak = peakOf(r.hold);
	return c;
}

inline constexpr double kNone = NAN;
inline std::vector<Row> const kTracks = {
    {"TR-808", "KIT", 0, -4.2, -3, 102},   {"SUB BASS", "SYNTH", 14, -11, -9, 96},
    {"SYNTH 12", "SYNTH", 32, -21, -18, 102}, {"RHODES", "SYNTH", 64, -15, -15, 87},
    {"PAD", "SYNTH", 92, -24, -23, 72},    {"MIDI 3", "MIDI", 128, kNone, kNone, kNoVolume},
    {"VOX", "AUDIO", 150, -14, -8, 92},    {"CV 1", "CV", 172, kNone, kNone, kNoVolume},
};

inline Page base() {
	Page p;
	p.load = {"5%", Alert::quiet};
	p.underruns = {"0", Alert::quiet};
	p.output = {"-12", Alert::quiet};
	p.play = Play::playing;
	p.position = "12.3";
	p.bpm = "100.0";
	return p;
}

/// The design's case(): the 8 tracks (or the first few), one selected, with changes to some.
template <class Change>
Page withTracks(int only, int select, Change change) {
	Page p = base();
	std::vector<Row> rows = kTracks;
	for (int i = 0; i < only; i++) {
		p.columns[i] = columnOf(i + 1, rows[i], i == select);
	}
	change(p);
	return p;
}
inline Page plain(int only = 8, int select = 2) {
	return withTracks(only, select, [](Page&) {});
}
inline void silence(Column& c) {
	c.level = c.hold = 0;
	c.peak.clear();
}
/// With the encoders on the sends to HAZE (docs/ux/push-haze.md section 4), these.
inline void putSends(Page& p, std::array<int, 8> const& sends) {
	p.turns = command_path::Param::haze;
	for (int i = 0; i < 8; i++) {
		if (p.columns[i].volume) {
			p.columns[i].send = sends[size_t(i)];
		}
	}
}
inline constexpr std::array<int, 8> kSends{31, 0, 64, 0, 97, 0, 51, 0}; ///< 12, OFF, 25, OFF, 38, none, 20, none

} // namespace surface::mix::cases
