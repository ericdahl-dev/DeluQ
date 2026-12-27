// The Push 2 Device page's design cases (docs/ux/push-device-page.md, section 8), drawn by the page's own render() into
// image files (PPM), one per case, to set beside the design's renders (docs/ux/push-device-page/*.png) with no board:
//
//     DevicePageShot <folder>
//
// The same cases as the pixel test's (push_device_page_tests.cpp), those of a synth with settings among them
// (docs/ux/push-device-page-2.md), and HAZE's, on every page it shows on (docs/ux/push-haze.md): named haze-*.
#include "page_shot.h"
#include "push_device_page_cases.h"
#include "push_haze_cases.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace device = surface::device;
namespace page_shot = surface::page_shot;

namespace {
struct Frame {
	std::string_view name;
	std::array<uint8_t, 768> oled;
};
Frame const kFrames[] = {
#include "push_oled_view_frames.inc"
};
} // namespace

int main(int argc, char** argv) {
	if (argc != 2) {
		std::fprintf(stderr, "usage: %s <folder>\n", argv[0]);
		return 2;
	}
	auto const oled = page_shot::swing();
	std::vector<uint16_t> pixels(surface::push_page::kPixels);
	for (device::cases::Reference const& reference : device::cases::references()) {
		device::render(device::cases::caseOf(reference).page(), oled,
		               device::Pixels(pixels.data(), surface::push_page::kPixels));
		if (!page_shot::writePpm(std::string(argv[1]) + "/" + reference.name + ".ppm", pixels)) {
			return 1;
		}
	}
	// and a synth with settings (docs/ux/push-device-page-2/*.png)
	for (device::cases::PagedReference const& reference : device::cases::pagedReferences()) {
		device::render(device::cases::pagedPageOf(reference), oled,
		               device::Pixels(pixels.data(), surface::push_page::kPixels));
		if (!page_shot::writePpm(std::string(argv[1]) + "/settings-" + reference.name + ".ppm", pixels)) {
			return 1;
		}
	}
	// and the song (docs/ux/push-song-compressor/*.png)
	for (device::cases::SongReference const& reference : device::cases::songReferences()) {
		device::render(device::cases::songPageOf(reference), oled,
		               device::Pixels(pixels.data(), surface::push_page::kPixels));
		if (!page_shot::writePpm(std::string(argv[1]) + "/song-" + reference.name + ".ppm", pixels)) {
			return 1;
		}
	}
	// and M24 (docs/ux/push-device-page-m24/*.png)
	for (device::cases::MapReference const& reference : device::cases::mapReferences()) {
		device::render(device::cases::mapCaseOf(reference).page(), oled,
		               device::Pixels(pixels.data(), surface::push_page::kPixels));
		if (!page_shot::writePpm(std::string(argv[1]) + "/m24-" + reference.name + ".ppm", pixels)) {
			return 1;
		}
	}
	// and HAZE (docs/ux/push-haze/*.png)
	namespace haze = surface::haze_page::cases;
	for (haze::Reference const& reference : haze::references()) {
		device::Pixels const all(pixels.data(), surface::push_page::kPixels);
		// Round the OLED, the firmware's own frames
		std::string_view const frame = reference.name.starts_with("26") ? "freeze-of-nothing" : "horizontal-menu";
		auto const its = std::ranges::find(kFrames, frame, &Frame::name);
		if ((!haze::draw(reference.name, all) && !haze::drawOled(reference.name, its->oled, all))
		    || !page_shot::writePpm(std::string(argv[1]) + "/haze-" + std::string(reference.name) + ".ppm", pixels)) {
			return 1;
		}
	}
	return 0;
}
