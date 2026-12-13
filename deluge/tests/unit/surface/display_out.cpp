#include "display_out.h"

namespace surface {

void DisplayFanOut::add(DisplayOut& display) {
	displays_.push_back(&display);
}

void DisplayFanOut::show(std::span<uint8_t const> frame, double now) {
	for (auto* display : displays_) {
		display->show(frame, now);
	}
}

void DisplayFanOut::tick(double now) {
	for (auto* display : displays_) {
		display->tick(now);
	}
}

} // namespace surface
