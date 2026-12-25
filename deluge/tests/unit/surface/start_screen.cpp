#include "start_screen.h"
#include <algorithm>

namespace surface::start_screen {
namespace color = push_page::color;

std::string buildLine(std::string_view build) {
	return build.empty() ? std::string() : "BUILD " + push_page::upper(build);
}

void render(std::string_view build, push_page::Pixels pixels) {
	std::ranges::fill(pixels, color::black);
	push_page::Canvas const s{pixels};
	s.center(0, 10, kDisplayWidth, kName, 6, color::white);
	s.center(0, 62, kDisplayWidth, buildLine(build), 2, color::dim);
	s.center(0, 88, kDisplayWidth, kModified, 3, color::white);
	s.center(0, 126, kDisplayWidth, kVoices, 2, color::text);
}

} // namespace surface::start_screen
