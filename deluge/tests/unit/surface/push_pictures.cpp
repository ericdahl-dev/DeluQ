#include "push_pictures.h"
#include "push_device_from_status.h"
#include "start_screen.h"
#include <algorithm>
#include <utility>

namespace surface {
namespace {
std::string overlayOf(take::Take const* take, bool setupHeld, double now) {
	if (take == nullptr) {
		return {};
	}
	take::View const& view = take->view();
	std::string const banner = take->banner(now);
	if (!take::tagShown(view, setupHeld) && banner.empty()) {
		return {};
	}
	return std::to_string(int(view.state)) + "/" + std::to_string(view.gap) + "/" + std::to_string(int(view.error)) + "/"
	       + take::elapsed(view.frames) + "/" + std::to_string(int(view.disk)) + "/" + std::to_string(view.left) + "/"
	       + std::to_string(view.word) + std::to_string(view.saved) + std::to_string(setupHeld) + "/" + banner;
}
/// The page with the key of the track a tap would switch marked.
mix::Page tapped(mix::Page page, engine_status::Status const& status, SwitchHold const& hold) {
	for (mix::Column& column : page.columns) {
		if (column.shown && column.selected) {
			column.tapped = true;
			if (hold.what == command_path::SwitchTrack::What::mute && oled_view::startsNow(status)) {
				column.name = push_page::kStartNow;
			}
		}
	}
	return page;
}
} // namespace

void PushPictures::read(hdmi::EngineReadings const& readings, popup_text::State const& popup, int window,
                        command_path::Param turns, double now) {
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
	input.turns = turns;
	model_.update(input, now);
	if (input.engine) {
		deviceInput_ = device::inputOf(readings.dashboard.status);
		deviceInput_.song.held = int16_t(reduction_.update(deviceInput_.song.reduction, now));
		engine_ = true;
		seen_ = oled_view::viewOf(model_.status()); // the last with a song while one is loaded, as the pages
	}
	read_ = true;
}

std::optional<Picture> PushPictures::step(In const& in, OledImage oled, double now) {
	std::string const takes = overlayOf(in.take, in.setupHeld, now);
	std::string overlay = takes + (in.banner.empty() ? "" : "|" + in.banner);
	bool const page = in.mix || in.device;
	bool const oledSeen = !page || model_.page().dock;
	auto const sameHand = [](device::Hand const& a, device::Hand const& b) { return a == b; };
	MasterBox const box = page ? masterBox(in.master) : MasterBox{};
	oled_view::View view;
	bool viewDue = false;
	if (!page && engine_) {
		view = seen_;
		view.keys = in.keys;
		view.master = in.master;
		view.master.shown = seen_.master.shown;
		view.unsaved = in.unsaved;
		view.frozen = !in.hand.frozen ? "" : std::string("HAZE ") + (in.hand.freezeEnds ? haze_page::kEnds : "FROZEN");
		if (in.hold.what) {
			bool const solo = in.hold.what == command_path::SwitchTrack::What::solo;
			view.held.emplace();
			view.held->solo = solo;
			view.held->letGo = in.hold.latched ? "" : oled_view::letGoLine(model_.status(), solo, in.hold.tap);
			std::ranges::copy(model_.page().columns, view.held->tracks.begin());
		}
		viewDue = view != view_ && (viewAt_ == 0 || now - viewAt_ >= kViewSeconds);
	}
	bool const due = in.start != start_ || in.load != load_ || in.exporting != exporting_ || in.mix != mix_ || in.hold != hold_ || in.device != device_ || viewDue || overlay != overlay_
	                 || (in.newOled && oledSeen) || (read_ && page) || (in.device && !sameHand(in.hand, hand_))
	                 || in.hand.frozen != hand_.frozen || in.hand.freezeEnds != hand_.freezeEnds
	                 || box != box_;
	read_ = false;
	mix_ = in.mix;
	hold_ = in.hold;
	load_ = in.load;
	exporting_ = in.exporting;
	start_ = in.start;
	device_ = in.device;
	hand_ = in.hand;
	box_ = box;
	overlay_ = std::move(overlay);
	bool changed = false;
	if (due) {
		std::span<uint16_t, kPicturePixels> const pixels(drawing_.data(), kPicturePixels);
		if (in.start) {
			start_screen::render(*in.start, pixels);
		}
		else if (in.load) {
			load_view::render(*in.load, pixels);
		}
		else if (in.exporting) {
			export_page::render(*in.exporting, push_page::Pixels(pixels));
		}
		else if (in.mix) {
			mix::render(in.hold.tap ? tapped(model_.page(), model_.status(), in.hold) : model_.page(), oled, pixels);
		}
		else if (in.device && in.hand.haze && model_.page().message.empty()) {
			haze_page::render(haze_page::pageOf(in.hold.tap ? tapped(model_.page(), model_.status(), in.hold) : model_.page(),
			                                    model_.status(), in.hand),
			                  oled, pixels);
		}
		else if (in.device) {
			device::render(device::pageOf(in.hold.tap ? tapped(model_.page(), model_.status(), in.hold) : model_.page(),
			                              model_.status(), deviceInput_, in.hand),
			               oled, pixels);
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
		if (page && !in.exporting) {
			bool const plain = !in.start && !in.load && !in.exporting && !in.hand.haze;
			bool const ends = in.hand.frozen && in.hand.freezeEnds && box.text.empty();
			if (plain && in.mix && !ends && box.text.empty() && model_.page().sends == mix::Page::Sends::notPerStep) {
				mix::drawNotPerStep({pixels}); // Over FROZEN too, for as long as the step is held
			}
			else if (plain && in.hand.frozen) {
				haze_page::drawFrozenKey({pixels}, ends);
			}
			drawMasterBox({pixels}, box);
		}
		if (!overlay_.empty()) {
			if (!takes.empty()) {
				take::drawTag(pixels, in.take->view(), in.setupHeld);
			}
			std::string const own = in.take != nullptr ? in.take->banner(now) : "";
			if (std::string const& banner = own.empty() ? in.banner : own; !banner.empty()) {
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
