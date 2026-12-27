// The Push 2 Mix page's design cases (docs/ux/push-mix-page.md, sections 9, 12 and 13), drawn by the page's own render() into image
// files (PPM), one per case, for comparing with the design's renders (docs/ux/push-mix-page/*.png) with no board:
//
//     MixPageShot <folder>
//
// The pages are the ones docs/ux/push_mix_page.py draws, case for case. Its dock is a stand-in drawn on the page; here
// it is an OLED image, the Deluge's picture, with the same words in it.
#include "page_shot.h"
#include "push_mix_page_cases.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace surface::mix;
using namespace surface::mix::cases;

int main(int argc, char** argv) {
	if (argc != 2) {
		std::fprintf(stderr, "usage: %s <folder>\n", argv[0]);
		return 2;
	}
	std::string const folder = argv[1];
	std::array<uint8_t, 768> const oled = surface::page_shot::swing();
	std::vector<uint16_t> pixels(kPixels);
	auto shot = [&](char const* name, Page const& page) {
		render(page, oled, Pixels(pixels.data(), kPixels));
		surface::page_shot::writePpm(folder + "/" + name + ".ppm", pixels);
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
		     p.turns = command_path::Param::pan;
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
		p.turns = command_path::Param::pan;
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
	shot("sends", withTracks(8, 2, [](Page& p) { putSends(p, kSends); }));
	{
		Page p = base();
		p.bank = "101/108";
		for (int i = 0; i < 8; i++) {
			p.columns[i] = columnOf(101 + i, kTracks[size_t(i)], i == 1);
			p.columns[i].muted = p.columns[i].dimmed = i < 2;
		}
		putSends(p, {128, 0, 1, 2, 64, 0, 0, 0});
		shot("sends-from-101", p);
	}
	shot("popup", withTracks(8, 2, [](Page& p) { p.popup = "FILTER FREQ: 32"; }));
	shot("oled-dock", withTracks(8, 2, [](Page& p) { p.dock = true; }));
	{
		Page p = base();
		p.play = Play::none;
		p.output = {"-INF", Alert::quiet};
		p.message = "NO SONG";
		shot("no-song", p);
	}
	return 0;
}
