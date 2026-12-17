// The HDMI kiosk's page as an image, with made-up readings, drawn by the kiosk's own code (hdmi_dashboard.h): for
// looking at the layout with no board, no X and no engine.
//   HdmiPageShot <out.ppm> [tracks, default 8] [state, default playing] [width height]
// States: playing, stopped, long (names), silent (an audio track, beside a MIDI one), starting and off (no engine),
// underrun, underrun-old, clip, faults (both, recording on an external clock).
#include "hdmi_dashboard.h"
#include "push2_frame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace hdmi = surface::hdmi;
using engine_status::Kind;

namespace {
struct Named {
	char const* name;
	Kind kind;
};
constexpr Named kUsual[] = {{"TR-808", Kind::kit},     {"Sub Bass", Kind::synth}, {"SYNTH 12", Kind::synth},
                            {"Rhodes", Kind::synth},   {"Pad", Kind::synth},      {"MIDI 3", Kind::midi},
                            {"Vox", Kind::audio},      {"CV 1", Kind::cv}};
constexpr Named kLong[] = {
    {"Wobbly Analog_B", Kind::synth}, {"Vinyl Drums (2)", Kind::kit}, {"Choir & Strings", Kind::synth}};

// The Push 2's display as the surface makes it from an OLED picture: text, drawn in the kiosk's font.
std::vector<uint16_t> sampleMirror() {
	constexpr int width = 128, height = 48;
	std::vector<uint32_t> oled(width * height);
	hdmi::drawText("SONG VIEW", 2, 1, oled, width, 10, 8);
	hdmi::drawText("100.0 BPM", 1, 1, oled, width, 36, 32);
	std::array<uint8_t, 768> image{};
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			image[size_t(y / 8 * width + x)] |= uint8_t(oled[size_t(y * width + x)] << (y % 8));
		}
	}
	return hdmi::framePixels(surface::displayFrame(image));
}

void name(engine_status::Track& track, Named const& as) {
	std::snprintf(track.name, sizeof track.name, "%s", as.name);
	track.kind = as.kind;
}
} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s <out.ppm> [tracks] [state] [width height]\n", argv[0]);
		return 2;
	}
	int const tracks = argc > 2 ? std::atoi(argv[2]) : 8;
	std::string const what = argc > 3 ? argv[3] : "playing";
	int const width = argc > 5 ? std::atoi(argv[4]) : 1920;
	int const height = argc > 5 ? std::atoi(argv[5]) : 1080;
	if (width < 1 || height < 1) {
		return 2;
	}

	hdmi::DashboardReadings r;
	bool const engine = what != "off" && what != "starting";
	r.engine = {.engineRunning = engine,
	            .audioLoad = 5.2,
	            .boardCpu = 29.7,
	            .underruns = 0,
	            .outputPeak = 1 << 29,
	            .fps = 0};
	r.published = 1;
	auto& status = r.data.status;
	status.song = status.playing = true;
	char const* const song = what == "long" ? "Slow Train To Nowhere (Take 12)" : "Night Bus";
	std::snprintf(status.songName, sizeof status.songName, "%s", song);
	status.bpm = 100;
	status.bar = 12;
	status.beat = 3;
	status.trackCount = tracks;
	for (int i = 0; i < std::min(tracks, engine_status::kMaxTracks); i++) {
		name(status.tracks[i], what == "long" ? kLong[i % std::size(kLong)] : kUsual[i % std::size(kUsual)]);
		double const db = -4 - 5 * (i * 7 % 8);
		bool const audible = status.tracks[i].kind != Kind::midi && status.tracks[i].kind != Kind::cv;
		r.data.peaks[i] = !audible ? 0 : int32_t(hdmi::kMixFullScale * std::pow(10, db / 20));
	}
	status.current = status.tracks[0];
	if (what == "stopped") {
		status.playing = false;
		std::fill(std::begin(r.data.peaks), std::end(r.data.peaks), 0);
		r.engine.outputPeak = 0;
	}
	if (what == "silent" && tracks >= 2) {
		name(status.tracks[0], {"Vox", Kind::audio});
		name(status.tracks[1], {"MIDI 3", Kind::midi});
		r.data.peaks[0] = r.data.peaks[1] = 0;
	}
	if (what == "underrun-old") {
		r.engine.underruns = 12;
	}
	bool const underrun = what == "underrun" || what == "faults";
	if (what == "clip" || what == "faults") {
		r.engine.outputPeak = INT32_MAX;
		r.data.peaks[0] = hdmi::kMixFullScale / 2 * 3;
	}
	status.externalClock = status.recording = what == "faults";

	std::vector<uint32_t> picture(size_t(width) * height);
	hdmi::Page const page = hdmi::pageFor(width, height);
	std::vector<uint32_t> scaled;
	hdmi::drawBorder(page.mirror, picture, width);
	if (engine) {
		hdmi::drawFrame(sampleMirror(), page.mirror, scaled, picture, width);
	}
	if (page.dashboard.height > 0) {
		hdmi::Dashboard dashboard(page.dashboard);
		dashboard.draw(r, 0, picture, width);
		r.engine.underruns += underrun ? 12 : 0;
		dashboard.draw(r, what == "off" ? hdmi::kStartingSeconds : 1, picture, width);
	}

	std::FILE* file = std::fopen(argv[1], "wb");
	if (file == nullptr) {
		std::perror(argv[1]);
		return 1;
	}
	std::fprintf(file, "P6\n%d %d\n255\n", width, height);
	for (uint32_t const p : picture) {
		uint8_t const rgb[3] = {uint8_t(p >> 16), uint8_t(p >> 8), uint8_t(p)};
		std::fwrite(rgb, 1, 3, file);
	}
	std::fclose(file);
	return 0;
}
