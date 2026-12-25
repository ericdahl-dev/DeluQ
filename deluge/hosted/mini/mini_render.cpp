/* SPDX-License-Identifier: GPL-3.0-or-later */
// Plays the MINI voice to a WAV file for listening: a 16-bar phrase at 110 BPM with three presets (FAT BASS, PLUCK
// BASS, SAW LEAD), two tracks of it as a song would have them. The notes are DeluQ's own.
// Usage: mini_render out.wav | --hash | --bench <seconds>
//   --hash   prints a hash of the phrase's samples, to compare one build with another (armhf.sh)
//   --bench  renders that many seconds of a held FAT BASS line and prints nothing: for counting what a voice costs
#include "mini_hosted.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

using hosted::Mini;

namespace {
constexpr int kRate = 44100;
constexpr double kStepFrames = kRate * 60.0 / 110.0 / 4.0; // a sixteenth at 110 BPM
constexpr int kBars = 16;

struct Step {
	int at;      // in sixteenths from the bar's start
	int note;    // semitones above the bar's root for the bass, a MIDI note for the lead
	double held; // in sixteenths; more than the gap to the next note overlaps it, which is legato
};
// A minor: A, A, F, G
constexpr int kRoot[4] = {33, 33, 29, 31};
constexpr Step kBass[] = {{0, 0, 1.6},  {2, 0, 0.5},  {3, 12, 0.5},  {6, 0, 0.5},   {7, 7, 1.2},  {8, 12, 0.5},
                          {10, 0, 0.6}, {12, 10, 1.2}, {13, 12, 0.5}, {14, 7, 0.5}, {15, 3, 0.5}};
constexpr Step kPluck[] = {{0, 0, 0.5},  {1, 12, 0.4}, {3, 0, 0.5},  {4, 7, 0.4},   {6, 12, 0.5}, {7, 0, 0.4},
                           {8, 0, 0.5},  {9, 15, 0.4}, {11, 12, 0.5}, {12, 7, 0.4}, {14, 10, 0.5}, {15, 12, 0.4}};
constexpr Step kLead[8][4] = {
    {{0, 76, 8.2}, {8, 74, 4.2}, {12, 72, 3.5}, {-1, 0, 0}},  {{0, 69, 6.2}, {6, 72, 2.2}, {8, 76, 7.0}, {-1, 0, 0}},
    {{0, 77, 8.2}, {8, 76, 4.2}, {12, 72, 3.5}, {-1, 0, 0}},  {{0, 74, 8.2}, {8, 71, 4.2}, {12, 67, 3.5}, {-1, 0, 0}},
    {{0, 69, 4.2}, {4, 72, 4.2}, {8, 76, 4.2}, {12, 81, 3.5}}, {{0, 79, 6.2}, {6, 76, 2.2}, {8, 72, 7.0}, {-1, 0, 0}},
    {{0, 77, 4.2}, {4, 81, 4.2}, {8, 84, 7.0}, {-1, 0, 0}},   {{0, 83, 8.2}, {8, 81, 7.0}, {-1, 0, 0}, {-1, 0, 0}},
};

struct Event {
	int frame;
	int note; // negative: that note off
	bool operator<(const Event& other) const { return frame < other.frame; }
};

// Renders one track: its events in time order (a note's start before an earlier note's end when they overlap)
void track(Mini& e, std::vector<Event> events, std::vector<int32_t>& mix, int total, int cutoffFrom = -1, int cutoffTo = -1) {
	for (size_t i = 1; i < events.size(); i++) { // insertion sort, stable
		for (size_t j = i; j > 0 && events[j].frame < events[j - 1].frame; j--) {
			std::swap(events[j], events[j - 1]);
		}
	}
	int at = 0;
	size_t next = 0;
	while (at < total) {
		while (next < events.size() && events[next].frame <= at) {
			if (events[next].note >= 0) {
				e.noteOn(events[next].note, 100);
			}
			else {
				e.noteOff(-events[next].note);
			}
			next++;
		}
		int to = next < events.size() && events[next].frame < total ? events[next].frame : total;
		to = to - at > 128 ? at + 128 : to;
		if (cutoffFrom >= 0) { // the filter opens over the track, as a hand on the knob would
			e.setParam(Mini::kCutoff, cutoffFrom + (cutoffTo - cutoffFrom) * at / total);
		}
		e.renderAdd(mix.data() + 2 * at, static_cast<size_t>(to - at));
		at = to;
	}
}

void add(std::vector<Event>& events, int bar, const Step& step, int note) {
	const double start = (bar * 16 + step.at) * kStepFrames;
	events.push_back({static_cast<int>(start), note});
	events.push_back({static_cast<int>(start + step.held * kStepFrames), -note});
}

std::vector<int32_t> phrase() {
	const int total = static_cast<int>(kBars * 16 * kStepFrames) + 2 * kRate; // and the last tail
	std::vector<int32_t> mix(static_cast<size_t>(total) * 2, 0);
	std::vector<Event> bass, pluck, lead;
	for (int bar = 0; bar < kBars; bar++) {
		const int root = kRoot[bar % 4];
		if (bar < 4 || bar >= 8) { // FAT BASS: bars 1 to 4 alone, 9 to 16 under the lead
			for (const Step& step : kBass) {
				add(bass, bar, step, root + step.note);
			}
		}
		else { // PLUCK BASS: bars 5 to 8
			for (const Step& step : kPluck) {
				add(pluck, bar, step, root + 12 + step.note);
			}
		}
		if (bar >= 8) { // SAW LEAD: bars 9 to 16
			for (const Step& step : kLead[bar - 8]) {
				if (step.at >= 0) {
					add(lead, bar, step, step.note);
				}
			}
		}
	}
	Mini fat, plucked, saw;
	plucked.loadPreset(2);
	saw.loadPreset(4);
	track(fat, bass, mix, total, 34, 52);
	track(plucked, pluck, mix, total);
	track(saw, lead, mix, total);
	return mix;
}

void put32(std::FILE* f, uint32_t v) {
	std::fputc(v & 255, f), std::fputc((v >> 8) & 255, f), std::fputc((v >> 16) & 255, f), std::fputc(v >> 24, f);
}
} // namespace

int main(int argc, char** argv) {
	if (argc == 3 && std::string_view(argv[1]) == "--bench") {
		Mini e;
		const int frames = std::atoi(argv[2]) * kRate;
		std::vector<int32_t> block(2 * 128, 0);
		for (int at = 0; at < frames; at += 128) {
			if (at % (128 * 86) == 0) { // a new note four times a second, each overlapping the last
				e.noteOn(33 + (at / (128 * 86)) % 12, 100);
			}
			e.renderAdd(block.data(), 128);
		}
		return block[0] == 12345 ? 1 : 0;
	}
	if (argc == 2 && std::string_view(argv[1]) == "--hash") {
		uint64_t hash = 1469598103934665603ull;
		for (int32_t v : phrase()) {
			for (int byte = 0; byte < 4; byte++) {
				hash = (hash ^ ((static_cast<uint32_t>(v) >> (8 * byte)) & 255)) * 1099511628211ull;
			}
		}
		std::printf("mini %016llx\n", static_cast<unsigned long long>(hash));
		return 0;
	}
	if (argc != 2) {
		std::fprintf(stderr, "usage: %s out.wav | --hash | --bench <seconds>\n", argv[0]);
		return 2;
	}
	const std::vector<int32_t> mix = phrase();
	// to 16 bits at -18 dB RMS over the 16 bars, or lower if a peak would clip
	double sum = 0, top = 0;
	const size_t body = static_cast<size_t>(kBars * 16 * kStepFrames) * 2;
	for (size_t i = 0; i < mix.size(); i++) {
		const double v = mix[i] / 2147483648.0;
		sum += i < body ? v * v : 0;
		top = std::fabs(v) > top ? std::fabs(v) : top;
	}
	const double level = std::sqrt(sum / body);
	double gain = std::pow(10.0, -18.0 / 20.0) / level;
	gain = top * gain > 0.98 ? 0.98 / top : gain;
	std::printf("the engine's own level: rms %.1f dBFS, peak %.1f dBFS of the Q31; written at rms %.1f dBFS, peak %.1f dBFS\n",
	            20 * std::log10(level), 20 * std::log10(top), 20 * std::log10(level * gain), 20 * std::log10(top * gain));
	std::FILE* f = std::fopen(argv[1], "wb");
	if (f == nullptr) {
		return 1;
	}
	const auto bytes = static_cast<uint32_t>(mix.size() * 2);
	std::fputs("RIFF", f), put32(f, 36 + bytes), std::fputs("WAVEfmt ", f), put32(f, 16);
	put32(f, 1 | (2 << 16)), put32(f, kRate), put32(f, kRate * 4), put32(f, 4 | (16 << 16));
	std::fputs("data", f), put32(f, bytes);
	for (int32_t v : mix) {
		const auto s = static_cast<int16_t>(std::lrint(v / 2147483648.0 * gain * 32767.0));
		std::fputc(s & 255, f), std::fputc((s >> 8) & 255, f);
	}
	std::fclose(f);
	return 0;
}
