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
	if (input.engine) {
		engine_ = true;
		seen_ = oled_view::viewOf(model_.status()); // the last with a song while one is loaded, as the pages
	}
	read_ = true;
}

std::optional<Picture> PushPictures::step(In const& in, OledImage oled, double now) {
	std::string overlay = overlayOf(in.take, now);
	bool const oledSeen = !in.mix || model_.page().dock;
	oled_view::View view;
	bool viewDue = false;
	if (!in.mix && engine_) {
		view = seen_;
		view.keys = in.keys;
		view.master = in.master;
		view.master.shown = seen_.master.shown;
		viewDue = view != view_ && (viewAt_ == 0 || now - viewAt_ >= kViewSeconds);
	}
	bool const due = in.mix != mix_ || viewDue || overlay != overlay_ || (in.newOled && oledSeen) || (read_ && in.mix);
	read_ = false;
	mix_ = in.mix;
	overlay_ = std::move(overlay);
	bool changed = false;
	if (due) {
		std::span<uint16_t, kPicturePixels> const pixels(drawing_.data(), kPicturePixels);
		if (in.mix) {
			mix::render(model_.page(), oled, pixels);
		}
		else if (engine_) {
			if (view != view_) {
				view_ = std::move(view);
				viewAt_ = now;
			}
			oled_view::render(view_, oled, pixels);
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
