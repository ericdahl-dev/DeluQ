// The Push 2 Mix page's design cases (docs/ux/push-mix-page.md, sections 9, 12 and 13), drawn by the page's own render() into image
// files (PPM), one per case, for comparing with the design's renders (docs/ux/push-mix-page/*.png) with no board:
//
//     MixPageShot <folder>
//
// The pages are the ones docs/ux/push_mix_page.py draws, case for case. Its dock is a stand-in drawn on the page; here
// it is an OLED image, the Deluge's picture, with the same words in it.
#include "font5x7.h"
#include "push_mix_page.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace surface::mix;

namespace {
struct Row {
	char const* name;
	char const* kind;
	int hue;
	double db;   // NAN: silent
	double hold; // NAN: silent
	int volume;  // the volume knob's position, 0 to 128; kNoVolume: MIDI and CV
};
constexpr int kNoVolume = -1;

int heightOf(double db) {
	return std::isnan(db) ? 0 : meterHeight(db);
}
std::string peakOf(double db) {
	if (std::isnan(db) || std::nearbyint(db) < kMeterBottomDb) {
		return "";
	}
	int const n = int(std::nearbyint(db));
	char text[16];
	std::snprintf(text, sizeof text, db > 0 ? "+%d" : "%d", n);
	return text;
}

Column columnOf(int number, Row const& r, bool selected) {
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

constexpr double kNone = NAN;
std::vector<Row> const kTracks = {
    {"TR-808", "KIT", 0, -4.2, -3, 102},   {"SUB BASS", "SYNTH", 14, -11, -9, 96},
    {"SYNTH 12", "SYNTH", 32, -21, -18, 102}, {"RHODES", "SYNTH", 64, -15, -15, 87},
    {"PAD", "SYNTH", 92, -24, -23, 72},    {"MIDI 3", "MIDI", 128, kNone, kNone, kNoVolume},
    {"VOX", "AUDIO", 150, -14, -8, 92},    {"CV 1", "CV", 172, kNone, kNone, kNoVolume},
};

Page base() {
	Page p;
	p.song = "NIGHT BUS";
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
Page plain(int only = 8, int select = 2) {
	return withTracks(only, select, [](Page&) {});
}
void silence(Column& c) {
	c.level = c.hold = 0;
	c.peak.clear();
}

void write(std::string const& path, std::vector<uint16_t> const& pixels) {
	std::FILE* f = std::fopen(path.c_str(), "wb");
	if (f == nullptr) {
		std::perror(path.c_str());
		return;
	}
	std::fprintf(f, "P6\n960 160\n255\n");
	for (uint16_t const c : pixels) {
		int const r = c >> 11, g = c >> 5 & 63, b = c & 31;
		uint8_t const rgb[3] = {uint8_t(r << 3 | r >> 2), uint8_t(g << 2 | g >> 4), uint8_t(b << 3 | b >> 2)};
		std::fwrite(rgb, 1, 3, f);
	}
	std::fclose(f);
}

/// An OLED image with the design's stand-in words: SWING over 50.
std::array<uint8_t, 768> swing() {
	std::array<uint8_t, 768> oled{};
	auto plot = [&](int x, int y) {
		if (x >= 0 && x < 128 && y >= 0 && y < 48) {
			oled[(y / 8) * 128 + x] |= uint8_t(1 << (y % 8));
		}
	};
	surface::font::draw("SWING", 1, (128 - surface::font::width(5, 1)) / 2, 6, plot);
	surface::font::draw("50", 2, (128 - surface::font::width(2, 2)) / 2, 20, plot);
	return oled;
}
} // namespace

int main(int argc, char** argv) {
	if (argc != 2) {
		std::fprintf(stderr, "usage: %s <folder>\n", argv[0]);
		return 2;
	}
	std::string const folder = argv[1];
	std::array<uint8_t, 768> const oled = swing();
	std::vector<uint16_t> pixels(kPixels);
	auto shot = [&](char const* name, Page const& page) {
		render(page, oled, Pixels(pixels.data(), kPixels));
		write(folder + "/" + name + ".ppm", pixels);
	};

	shot("normal", plain());
	shot("muted-soloed", withTracks(8, 3, [](Page& p) {
		     auto& c = p.columns;
		     c[1].soloed = true;
		     for (int i : {0, 2, 3, 4, 6}) {
			     silence(c[i]);
		     }
		     c[3].muted = c[6].muted = true;
		     for (int i : {0, 2, 3, 4, 5, 6, 7}) {
			     c[i].dimmed = true; // muted, or silenced by track 2's solo
		     }
	     }));
	shot("clipping", withTracks(8, 0, [](Page& p) {
		     auto& c = p.columns;
		     c[0].level = meterHeight(2.4);
		     c[0].hold = meterHeight(3);
		     c[0].peak = "+3";
		     c[0].over = true;
		     c[1].level = meterHeight(-4);
		     c[1].hold = meterHeight(-2);
		     c[1].peak = "-2";
		     p.output = {"CLIP", Alert::alarm};
	     }));
	shot("underrun", withTracks(8, 2, [](Page& p) {
		     p.load = {"93%", Alert::alarm};
		     p.underruns = {"3", Alert::alarm};
	     }));
	shot("clips-off", withTracks(8, 2, [](Page& p) {
		     auto& c = p.columns;
		     silence(c[1]);
		     silence(c[3]);
		     c[1].dimmed = c[3].dimmed = c[7].dimmed = true;
	     }));
	shot("stopped", withTracks(8, 2, [](Page& p) {
		     for (Column& c : p.columns) {
			     silence(c);
		     }
		     p.play = Play::stopped;
		     p.position = "STOP";
		     p.output = {"-INF", Alert::quiet};
	     }));
	shot("few-tracks", plain(3));
	{
		Page p = base();
		p.song = "THE VERY LONG NAME OF A SONG 1";
		p.song = p.song.substr(0, 28);
		p.position = "128.4";
		p.bpm = "174.5";
		p.external = true;
		p.play = Play::recording;
		p.bank = "9-12/12";
		p.underruns = {"2", Alert::past};
		std::vector<Row> const second = {{"LONG PAD SOUND", "SYNTH", 20, -13, -12, 102},
		                                 {"ORCHESTRAL STR", "SYNTH", 45, -19, -16, 90},
		                                 {"FIELD REC 128", "AUDIO", 100, -33, -30, 64},
		                                 {"MIDI 16", "MIDI", 120, kNone, kNone, kNoVolume}};
		for (int i = 0; i < 4; i++) {
			p.columns[i] = columnOf(i + 9, second[i], i == 1);
		}
		shot("bank-long-names", p);
	}
	{
		Page p = base();
		p.bank = "101/108";
		std::vector<Row> const volumes = {
		    {"KICK", "KIT", 0, -6, -5, 128},          {"SNARE", "KIT", 10, -60, kNone, 0},
		    {"HATS", "KIT", 24, -30, -28, 1},         {"BASS", "SYNTH", 40, -12, -10, 32},
		    {"LEAD", "SYNTH", 64, -9, -7, 64},        {"MIDI 2", "MIDI", 128, kNone, kNone, kNoVolume},
		    {"CHOIR", "AUDIO", 150, -20, -18, 96},    {"RHODES", "SYNTH", 172, -16, -14, 127}};
		for (int i = 0; i < 8; i++) {
			p.columns[i] = columnOf(101 + i, volumes[i], i == 3);
		}
		shot("volumes", p);
	}
	shot("volume-zero-selected", withTracks(8, 2, [](Page& p) { p.columns[2].volume = 0; }));
	shot("volumes-dimmed", withTracks(8, 2, [](Page& p) {
		     auto& c = p.columns;
		     for (int i : {1, 2, 6}) {
			     silence(c[i]);
			     c[i].dimmed = true; // off, off, muted
		     }
		     c[6].muted = true;
	     }));
	shot("pans", withTracks(8, 1, [](Page& p) {
		     p.pans = true;
		     constexpr int kPans[] = {64, 64, 0, 30, 100, 0, 128, 0};
		     for (int i = 0; i < 8; i++) {
			     if (p.columns[i].volume) {
				     p.columns[i].pan = kPans[i];
			     }
		     }
		     silence(p.columns[3]);
		     p.columns[3].dimmed = true;
	     }));
	{
		Page p = base();
		p.bank = "101/108";
		p.pans = true;
		std::vector<Row> rows = kTracks;
		constexpr int kPans[] = {0, 128, 65, 63, 64, 0, 32, 0};
		for (int i = 0; i < 8; i++) {
			p.columns[i] = columnOf(101 + i, rows[i], i == 1);
			if (p.columns[i].volume) {
				p.columns[i].pan = kPans[i];
			}
		}
		shot("pans-from-101", p);
	}
	shot("popup", withTracks(8, 2, [](Page& p) { p.popup = "FILTER FREQ: 32"; }));
	shot("oled-dock", withTracks(8, 2, [](Page& p) { p.dock = true; }));
	{
		Page p = base();
		p.song.clear();
		p.play = Play::none;
		p.output = {"-INF", Alert::quiet};
		p.message = "NO SONG";
		shot("no-song", p);
	}
	return 0;
}
