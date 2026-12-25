// beat <out.f32> [solo]: the listening clip; "solo" writes each sound alone, one hit a second, for measuring
#include "drum_reference.h"
#include <cstdio>
#include <cstring>
#include <vector>
using drum::Patch;
enum { KICK, SNARE, CHH, OHH, CLAP, TOM, ZAP, METAL, N };
static Patch kit(int i) {
	Patch p;
	switch (i) {
	case KICK: p.wave = 0; p.pitchHz = 49; p.dropSemis = 30; p.dropTime = 0.032f; p.toneDecay = 0.115f; p.filterMorph = 1.6f; p.filterHz = 2600; p.filterQ = 0.7f; p.noiseDecay = 0.006f; p.mix = 0.34f; p.drive = 0.16f; p.level = 1.0f; break;
	case SNARE: p.wave = 1; p.pitchHz = 185; p.dropSemis = 9; p.dropTime = 0.012f; p.toneDecay = 0.07f; p.filterMorph = 1.45f; p.filterHz = 3800; p.filterQ = 0.7f; p.noiseDecay = 0.085f; p.mix = 0.6f; p.drive = 0.3f; p.level = 0.72f; break;
	case CHH: p.wave = 3; p.pitchHz = 6000; p.dropSemis = 0; p.toneDecay = 0.01f; p.filterMorph = 2.0f; p.filterHz = 8200; p.filterQ = 1.1f; p.noiseDecay = 0.022f; p.mix = 1.0f; p.drive = 0.1f; p.level = 0.36f; break;
	case OHH: p.wave = 3; p.pitchHz = 6000; p.dropSemis = 0; p.toneDecay = 0.01f; p.filterMorph = 2.0f; p.filterHz = 7600; p.filterQ = 1.3f; p.noiseAttack = 0.002f; p.noiseDecay = 0.13f; p.mix = 1.0f; p.drive = 0.1f; p.level = 0.34f; break;
	case CLAP: p.wave = 0; p.pitchHz = 200; p.toneDecay = 0.01f; p.filterMorph = 1.0f; p.filterHz = 1250; p.filterQ = 1.6f; p.noiseDecay = 0.11f; p.clap = 3; p.mix = 1.0f; p.drive = 0.35f; p.level = 0.5f; break;
	case TOM: p.wave = 0; p.pitchHz = 98; p.dropSemis = 9; p.dropTime = 0.05f; p.toneDecay = 0.10f; p.filterMorph = 0.6f; p.filterHz = 900; p.filterQ = 0.9f; p.noiseDecay = 0.012f; p.mix = 0.22f; p.drive = 0.2f; p.level = 0.7f; break;
	case ZAP: p.wave = 2; p.pitchHz = 110; p.dropSemis = 52; p.dropTime = 0.035f; p.toneDecay = 0.09f; p.filterMorph = 2.0f; p.filterHz = 5000; p.noiseDecay = 0.01f; p.mix = 0.06f; p.drive = 0.4f; p.level = 0.42f; break;
	case METAL: p.wave = 3; p.pitchHz = 587; p.dropSemis = 0; p.toneDecay = 0.11f; p.vibratoHz = 823; p.vibratoSemis = 9.5f; p.filterMorph = 1.0f; p.filterHz = 6500; p.filterQ = 4.0f; p.noiseDecay = 0.05f; p.mix = 0.22f; p.drive = 0.2f; p.level = 0.34f; break;
	}
	return p;
}
// sixteen steps a bar; a letter is a hit: X loud, x medium, o soft
static const char* kPattern[N] = {
    "X.....x...X..x..", // kick
    "....X.......X..o", // snare
    "x.x.x.x.x.x.x.x.", // closed hat
    "..............X.", // open hat (cuts the closed one's last)
    "....X.......X...", // clap
    "..........x..x.X", // tom
    "...x......x.....", // zap
    ".x....x..x....x.", // metal
};
static float vel(char c) { return c == 'X' ? 1.0f : (c == 'x' ? 0.78f : (c == 'o' ? 0.5f : 0.0f)); }
int main(int argc, char** argv) {
	const double step = 60.0 / 124.0 / 4.0 * 44100.0;
	std::vector<float> out;
	drum::Voice v[N];
	for (int i = 0; i < N; i++) v[i].p = kit(i);
	if (argc > 2 && !std::strcmp(argv[2], "solo")) {
		for (int i = 0; i < N; i++) {
			v[i].hit(1.0f);
			for (int n = 0; n < 44100; n++) out.push_back(v[i].next());
		}
	}
	else {
		// which bar each sound enters; from bar 10 on all play
		const int enter[N] = {0, 1, 3, 4, 5, 6, 7, 9};
		const int bars = 16;
		long at = 0;
		for (int bar = 0; bar < bars; bar++) {
			for (int s = 0; s < 16; s++) {
				const long until = static_cast<long>((bar * 16 + s + 1) * step);
				for (int i = 0; i < N; i++) {
					char c = kPattern[i][s];
					// the entering bars show the new sound more: the snare and the zap get extra hits while a knob moves
					if (i == SNARE && (bar == 1 || bar == 2)) c = "X..x..x.X..x..x."[s];
					if (i == ZAP && (bar == 7 || bar == 8)) c = "x..x..x..x..x.x."[s];
					if (bar < enter[i] || vel(c) == 0.0f) continue;
					if (i == SNARE && (bar == 1 || bar == 2)) v[i].p.noiseDecay = 0.02f + 0.24f * ((bar - 1) * 16 + s) / 31.0f; // short to long
					else if (i == SNARE) v[i].p.noiseDecay = 0.085f;
					if (i == ZAP && (bar == 7 || bar == 8)) v[i].p.dropSemis = 12.0f + 52.0f * ((bar - 7) * 16 + s) / 31.0f;
					else if (i == ZAP) v[i].p.dropSemis = 52.0f;
					v[i].hit(vel(c));
				}
				// a closed hat chokes the open one
				if (vel(kPattern[CHH][s]) > 0 && bar >= enter[CHH] && !(vel(kPattern[OHH][s]) > 0 && bar >= enter[OHH])) {
					v[OHH].p.noiseDecay = 0.006f;
					v[OHH].rekey();
					v[OHH].p.noiseDecay = 0.13f;
				}
				for (; at < until; at++) {
					float x = 0.0f;
					for (auto& voice : v) x += voice.next();
					out.push_back(x);
				}
			}
		}
		for (int n = 0; n < 30000; n++) { float x = 0; for (auto& voice : v) x += voice.next(); out.push_back(x); }
	}
	FILE* f = std::fopen(argv[1], "wb");
	std::fwrite(out.data(), 4, out.size(), f);
	std::fclose(f);
	return 0;
}
