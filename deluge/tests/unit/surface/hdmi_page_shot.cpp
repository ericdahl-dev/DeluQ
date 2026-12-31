// The HDMI screen's states (docs/ux/hdmi-mix-page.md, section 10) as images, drawn by the kiosk's own code
// (hdmi_mix_page.h): for looking at the page with no board, no X and no engine, beside the design's pictures
// (docs/ux/hdmi-mix-page/*.png).
//   HdmiPageShot <folder> [state...]
// writes <folder>/<state>.png, 1920 x 1080, for each state named, or all of them: normal, few-tracks, one-track,
// four-tracks, two-tracks, tracks-16, tracks-32, tracks-48, solo-mute-arranger, clips-off-session, clipping,
// overload, underrun-past, recording-long-names, stopped, no-song, popup, menu, no-song-menu, engine-starting,
// engine-not-running, haze-frozen (docs/ux/push-haze.md), and help-1 to help-11, the help pages in help::View's order over 32
// tracks (docs/ux/hdmi-help-page.md). Each is the kiosk's Model fed made-up shared memory over made-up time (hdmi_mix_page_cases.h), then its Painter. The PNGs
// are uncompressed.
#include "hdmi_mix_page.h"
#include "hdmi_mix_page_cases.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace page = surface::hdmi::mixpage;

namespace {
uint32_t crc(uint32_t c, uint8_t const* data, size_t size) {
	static auto const table = [] {
		std::array<uint32_t, 256> t{};
		for (uint32_t n = 0; n < 256; n++) {
			uint32_t v = n;
			for (int k = 0; k < 8; k++) {
				v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
			}
			t[n] = v;
		}
		return t;
	}();
	c = ~c;
	for (size_t i = 0; i < size; i++) {
		c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
	}
	return ~c;
}

void put32(std::vector<uint8_t>& out, uint32_t v) {
	for (int shift = 24; shift >= 0; shift -= 8) {
		out.push_back(uint8_t(v >> shift));
	}
}

void chunk(std::FILE* file, char const* kind, std::vector<uint8_t> const& data) {
	std::vector<uint8_t> out;
	put32(out, uint32_t(data.size()));
	out.insert(out.end(), kind, kind + 4);
	out.insert(out.end(), data.begin(), data.end());
	put32(out, crc(0, out.data() + 4, out.size() - 4));
	std::fwrite(out.data(), 1, out.size(), file);
}

/// An RGB PNG of 0x00RRGGBB pixels, its zlib stream in stored (uncompressed) blocks: no zlib needed.
bool writePng(std::string const& path, std::vector<uint32_t> const& px, int w, int h) {
	std::vector<uint8_t> raw;
	raw.reserve(size_t(h) * (1 + 3 * size_t(w)));
	for (int y = 0; y < h; y++) {
		raw.push_back(0); // filter: none
		for (int x = 0; x < w; x++) {
			uint32_t const p = px[size_t(y) * w + x];
			raw.push_back(uint8_t(p >> 16));
			raw.push_back(uint8_t(p >> 8));
			raw.push_back(uint8_t(p));
		}
	}
	std::vector<uint8_t> z = {0x78, 0x01};
	for (size_t at = 0; at < raw.size(); at += 65535) {
		size_t const n = std::min<size_t>(65535, raw.size() - at);
		z.push_back(at + n == raw.size() ? 1 : 0);
		z.push_back(uint8_t(n));
		z.push_back(uint8_t(n >> 8));
		z.push_back(uint8_t(~n));
		z.push_back(uint8_t(~n >> 8));
		z.insert(z.end(), raw.begin() + long(at), raw.begin() + long(at + n));
	}
	uint32_t a = 1, b = 0; // Adler-32
	for (uint8_t const v : raw) {
		a = (a + v) % 65521;
		b = (b + a) % 65521;
	}
	put32(z, b << 16 | a);
	std::FILE* file = std::fopen(path.c_str(), "wb");
	if (file == nullptr) {
		std::perror(path.c_str());
		return false;
	}
	std::fwrite("\x89PNG\r\n\x1a\n", 1, 8, file);
	std::vector<uint8_t> header;
	put32(header, uint32_t(w));
	put32(header, uint32_t(h));
	header.insert(header.end(), {8, 2, 0, 0, 0});
	chunk(file, "IHDR", header);
	chunk(file, "IDAT", z);
	chunk(file, "IEND", {});
	return std::fclose(file) == 0;
}
} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s <folder> [state...]\n", argv[0]);
		return 2;
	}
	std::vector<std::string> states(argv + 2, argv + argc);
	if (states.empty()) {
		states = page::cases::names();
	}
	std::vector<std::string> known = page::cases::names();
	constexpr char const* kHaze = "haze-frozen"; // The normal state, with HAZE frozen
	known.emplace_back(kHaze);
	auto const helpOf = [](int n) { return "help-" + std::to_string(n); };
	std::vector<std::string> helps;
	for (int n = 1; n <= int(surface::hdmi::help::View::menu); n++) {
		helps.push_back(helpOf(n));
	}
	known.insert(known.end(), helps.begin(), helps.end());
	for (std::string const& state : states) {
		if (std::find(known.begin(), known.end(), state) == known.end()) {
			std::fprintf(stderr, "no state %s\n", state.c_str());
			return 2;
		}
		auto const help = std::find(helps.begin(), helps.end(), state);
		page::cases::Case c = page::cases::throughModel(state == kHaze ? "normal" : help != helps.end() ? "tracks-32" : state);
		if (help != helps.end()) {
			c.view.help = surface::hdmi::help::View(help - helps.begin() + 1);
		}
		c.view.frozen = state == kHaze;
		std::vector<uint32_t> picture(size_t(page::kWidth) * page::kHeight);
		page::Painter painter;
		painter.draw(c.view, c.push, picture);
		if (!writePng(std::string(argv[1]) + "/" + state + ".png", picture, page::kWidth, page::kHeight)) {
			return 1;
		}
	}
	return 0;
}
