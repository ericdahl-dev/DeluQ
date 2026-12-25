#include "push_pictures.h"
#include <algorithm>
#include <utility>

namespace surface {
namespace {
std::string overlayOf(take::Take const* take, double now) {
	if (take == nullptr) {
		return {};
	}
	take::View const& view = take->view();
	std::string const banner = take->banner(now);
	if (view.state == take::State::idle && banner.empty()) {
		return {};
	}
	return std::to_string(int(view.state)) + "/" + std::to_string(view.gap) + "/" + std::to_string(int(view.error)) + "/"
	       + take::elapsed(view.frames) + "/" + banner;
}
} // namespace

void PushPictures::read(hdmi::EngineReadings const& readings, popup_text::State const& popup, int window, bool pans,
                        double now) {
	mix::Input input;
	input.engine = readings.hasDashboard && readings.dashboard.statusRead;
	input.status = readings.dashboard.status;
	std::copy(std::begin(readings.dashboard.peaks), std::end(readings.dashboard.peaks), input.peaks.begin());
	input.underruns = readings.underruns;
	input.outputPeak = readings.outputPeak;
	input.audioSeconds = readings.audioSeconds;
	input.seconds = readings.seconds;
	input.popup = popup;
	input.window = window;
	input.pans = pans;
	model_.update(input, now);
	read_ = true;
}

std::optional<Picture> PushPictures::step(In const& in, OledImage oled, double now) {
	std::string overlay = overlayOf(in.take, now);
	bool const oledSeen = !in.mix || model_.page().dock;
	bool const due = in.mix != mix_ || overlay != overlay_ || (in.newOled && oledSeen) || (read_ && in.mix)
	                 || (in.mix && in.master != master_);
	read_ = false;
	mix_ = in.mix;
	master_ = in.master;
	overlay_ = std::move(overlay);
	bool changed = false;
	if (due) {
		std::span<uint16_t, kPicturePixels> const pixels(drawing_.data(), kPicturePixels);
		if (in.mix) {
			mix::render(model_.page(), oled, pixels);
			drawMasterBox({pixels}, in.master);
		}
		else {
			drawOled(oled, pixels);
		}
		if (!overlay_.empty()) {
			take::drawTag(pixels, in.take->view());
			if (std::string const banner = in.take->banner(now); !banner.empty()) {
				take::drawBanner(pixels, banner);
			}
		}
		changed = !given_ || drawing_ != shown_;
		if (changed) {
			drawing_.swap(shown_);
			given_ = true;
		}
	}
	if (!changed && !(in.newDisplay && given_)) {
		return std::nullopt;
	}
	return Picture(shown_.data(), kPicturePixels);
}

} // namespace surface
