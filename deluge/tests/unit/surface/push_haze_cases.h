// The Push's HAZE cases (docs/ux/push_haze.py draws the same, docs/ux/push-haze.md): what the engine would say in each, in
// numbers of its own, and what the hands are on. For the pixel test and HazePageShot.
#pragma once
#include "haze/haze_values.h"
#include "page_shot.h"
#include "push_device_page_cases.h"
#include "push_haze_page.h"
#include "push_mix_page_cases.h"
#include "push_oled_view.h"
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace surface::haze_page::cases {

struct Reference {
	std::string_view name;
	std::vector<uint32_t> bands; ///< The CRC-32 of every 8 rows of the picture, as RGB bytes
};
inline std::vector<Reference> const& references() {
	static std::vector<Reference> const all = {
#include "push_haze_reference.inc"
	};
	return all;
}

using Its = hosted::haze::Control;

/// The design's song with HAZE on its page, a new song's values, something sent; RHODES selected.
struct Case {
	mix::Input engine = device::cases::song();
	device::Hand hand{};
	bool alarm = false; ///< The load past its limit, put in as the Mix page's model would have it

	Case() {
		engine.status.currentTrack = 3;
		engine_status::Haze& haze = told();
		haze.sends = true;
		for (int mode = 0; mode < 2; mode++) {
			for (int i = 0; i < 8; i++) {
				haze.values[mode][i] = haze.loaded[mode][i] = hosted::haze::kNewSong[size_t(mode)][size_t(i)];
			}
		}
		haze.positionMs = 102;
		haze.sizeMs = 171;
		haze.toneHz = 16000;
		haze.timeMost = haze.loopMost = 11; // 126 BPM
		haze.timePlays = 7;
		haze.loopPlays = 8;
		haze.mostStepsBack = 4;
		hand.haze = true;
	}
	engine_status::Haze& told() { return engine.status.haze; }
	Case& set(std::initializer_list<std::pair<Its, int>> values) {
		for (auto const& [control, value] : values) {
			told().values[told().mode][size_t(control)] = int8_t(value);
		}
		return *this;
	}
	Case& delay() {
		told().mode = 1;
		return *this;
	}
	Case& frozen() {
		told().frozen = hand.frozen = true;
		return *this;
	}
	/// The kit selected, its sixteen drums with these shares, sending so much.
	Case& kit(int send, std::array<int, 8> const& shares = {100, 100, 100, 100, 100, 100, 100, 100}) {
		engine.status.currentTrack = 0;
		engine_status::KitDrums& drums = engine.status.drums;
		drums.count = drums.listed = 16;
		for (int i = 0; i < 16; i++) {
			device::cases::put(drums.names[i], device::cases::kKit[i]);
			told().shares[i] = uint8_t(i < 8 ? shares[size_t(i)] : 100);
			told().loadedShares[i] = 100;
			told().drums[i] = uint8_t(i);
		}
		told().trackSends[0] = uint8_t(send);
		return *this;
	}
	Case& shares() {
		hand.hazeDrums = hand.drums = true;
		return *this;
	}

	[[nodiscard]] Page page() const {
		mix::Model model;
		model.update(engine, 0);
		mix::Page strip = model.update(engine, 1);
		if (alarm) {
			strip.load = {"93%", push_page::Alert::alarm};
		}
		return pageOf(strip, model.status(), hand);
	}
};

/// HAZE's own page in the case of that name, or none.
inline std::optional<Case> caseOf(std::string_view name) {
	Case c;
	int const number = std::atoi(std::string(name.substr(0, 2)).c_str());
	switch (number) {
	case 1: break;
	case 2:
		c.set({{Its::position, 42}, {Its::pitch, 12}, {Its::density, 78}, {Its::smooth, 85}, {Its::reverb, 50}});
		c.told().positionMs = 268;
		c.told().sizeMs = 128;
		c.hand.touched = 0;
		break;
	case 3: c.delay(); break;
	case 4:
		c.delay().set({{Its::position, 8}, {Its::smooth, 36}, {Its::density, 40}, {Its::feedback, 60}, {Its::level, 45}});
		c.told().timePlays = 8;
		c.told().toneHz = 2789;
		break;
	case 5:
		c.frozen().set({{Its::position, 62}});
		c.told().positionMs = 422;
		c.hand.touched = 0;
		break;
	case 6:
		c.delay().frozen().set({{Its::size, 5}});
		c.told().loopPlays = 5;
		c.told().stepsBack = 2;
		c.told().mostStepsBack = 6;
		break;
	case 7:
		c.frozen();
		c.engine.status.playing = false;
		break;
	case 8: c.told().sends = false; break;
	case 9: c.set({{Its::level, 0}}); break;
	case 10:
		c.set({{Its::density, 90}});
		c.told().limited = c.alarm = true;
		break;
	case 11: // 100 BPM
		c.delay().set({{Its::position, 11}});
		c.told().timeMost = c.told().loopMost = 10;
		c.told().timePlays = 8;
		break;
	case 12: c.engine.status.recording = c.engine.status.device.recordOn = true; break;
	case 13:
	case 39:
		c.set({{Its::position, 42}});
		if (number == 13) {
			c.set({{Its::density, 78}});
		}
		else {
			c.frozen();
		}
		c.told().positionMs = 286;
		c.hand.remove = true;
		break;
	case 14: c.told().stepHeld = true; break;
	case 15:
		c.frozen();
		c.told().limited = c.alarm = true;
		break;
	case 16: c.kit(31); break;
	case 17: c.kit(31, {0, 60, 100, 100, 100, 40, 100, 100}).shares(); break;
	case 18: c.kit(0).shares(); break;
	case 31: c.delay().told().sends = false; break;
	case 32:
		c.told().sends = false;
		c.alarm = true;
		break;
	case 33:
		c.frozen().hand.freezeEnds = true;
		break;
	case 36: c.frozen().hand.back = true; break;
	case 37: // 58 BPM
		c.delay().told().timeMost = c.told().loopMost = 7;
		c.told().loopPlays = 5;
		break;
	case 38: c.delay().frozen().set({{Its::level, 0}}); break;
	case 41:
		c.delay().frozen().set({{Its::size, 11}});
		c.told().loopPlays = 11;
		c.told().mostStepsBack = 0;
		break;
	case 45: // 08 and 38 under a menu
		c.told().sends = false;
		c.engine.status.menu = true;
		break;
	case 46:
		c.delay().frozen().set({{Its::level, 0}});
		c.engine.status.menu = true;
		break;
	case 47:
		c.kit(31).shares();
		device::cases::put(c.engine.status.tracks[0].name, "THE LONGEST KIT NAME 24");
		c.alarm = true;
		break;
	case 48: // The third drum is a MIDI one
		c.kit(31, {0, 60, 255, 100, 100, 40, 100, 100}).shares();
		c.told().loadedShares[2] = 255;
		device::cases::put(c.engine.status.drums.names[2], "MIDI 3");
		break;
	default: return std::nullopt;
	}
	return c;
}

/// Draws the case of that name; false if there is none.
inline bool draw(std::string_view name, push_page::Pixels pixels) {
	if (auto const c = caseOf(name)) {
		render(c->page(), page_shot::swing(), pixels);
		return true;
	}
	push_page::Canvas const s{pixels};
	std::array<uint8_t, 768> const none{};
	auto const onMix = [&](std::function<void(mix::Page&)> const& change) {
		mix::render(mix::cases::withTracks(8, 2, change), none, pixels);
	};
	auto const nothing = [](mix::Page&) {};
	if (name == "19-mix-sends") {
		onMix([](mix::Page& p) { mix::cases::putSends(p, mix::cases::kSends); });
	}
	else if (name == "42-mix-sends-record-on" || name == "43-mix-sends-record-on-frozen") {
		onMix([](mix::Page& p) {
			mix::cases::putSends(p, mix::cases::kSends);
			p.sends = mix::Page::Sends::notRecorded;
		});
		if (name.starts_with("43")) {
			drawFrozenKey(s, false);
		}
	}
	else if (name == "44-mix-sends-step-held") {
		onMix([](mix::Page& p) {
			mix::cases::putSends(p, mix::cases::kSends);
			p.sends = mix::Page::Sends::notPerStep;
		});
		mix::drawNotPerStep(s);
	}
	else if (name == "20-mix-without-it") {
		onMix(nothing);
	}
	else if (name == "21-mix-frozen" || name == "34-mix-let-go-ends") {
		onMix(nothing);
		drawFrozenKey(s, name.starts_with("34"));
	}
	else if (name == "40-mix-nothing-to-freeze") {
		onMix([](mix::Page& p) {
			popup_text::State popup{};
			popup.kind = popup_text::Kind::popup;
			std::strcpy(popup.text.data(), "Nothing to freeze:\nNo track sends"); // The engine's own words
			p.popup = mix::popupText(popup, 52);
		});
	}
	else if (name == "22-synth-frozen") {
		device::render(device::cases::caseOf(device::cases::references().front()).page(), none, pixels);
		drawFrozenKey(s, false);
	}
	else if (name == "23-m24-frozen") {
		device::render(device::cases::mapCaseOf(device::cases::mapReferences().front()).page(), none, pixels);
		drawFrozenKey(s, false);
	}
	else if (name == "27-song-page") {
		for (device::cases::SongReference const& song : device::cases::songReferences()) {
			if (std::string_view(song.name) == "comp") {
				device::render(device::cases::songPageOf(song), none, pixels);
			}
		}
	}
	else {
		return false;
	}
	return true;
}

/// Round the OLED's picture: the design's song with its third track selected.
inline bool drawOled(std::string_view name, OledImage oled, push_page::Pixels pixels) {
	if (!name.starts_with("24") && !name.starts_with("25") && !name.starts_with("26") && !name.starts_with("35")) {
		return false;
	}
	mix::Input input = device::cases::song();
	input.status.currentTrack = 2;
	oled_view::View view = oled_view::viewOf(input.status);
	view.master.under = "SHIFT: NEXT SECTION";
	view.master.volume = 64;
	if (name.starts_with("25")) {
		mix::Model model;
		view.held = oled_view::Held{.solo = false, .letGo = oled_view::letGoLine(input.status, false, true)};
		std::ranges::copy(model.update(input, 0).columns, view.held->tracks.begin());
	}
	view.frozen = name.starts_with("26") ? "" : name.starts_with("35") ? "HAZE LET GO: ENDS" : "HAZE FROZEN";
	oled_view::render(view, oled, pixels);
	return true;
}

} // namespace surface::haze_page::cases
