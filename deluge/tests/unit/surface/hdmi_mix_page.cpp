#include "hdmi_mix_page.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace surface::hdmi::mixpage {
namespace {
constexpr int kMixX = 104; ///< The first strip's left edge: strips fill x 104-1895
constexpr int kMixY = 176; ///< y 176-1071
constexpr int kMixWidth = 1792;
constexpr int kMixHeight = 896;
constexpr int kGap = 8; ///< Between rows, and between strips (4 px inside each edge)
constexpr size_t kBannerCharacters = 38;
constexpr size_t kBannerLargeCharacters = 30; ///< At scale 10; longer is scale 8

std::string upper(std::string_view text) {
	std::string out(text);
	for (char& c : out) {
		c = char(std::toupper(static_cast<unsigned char>(c)));
	}
	return out;
}

void trimEnd(std::string& text) {
	while (!text.empty() && text.back() == ' ') {
		text.pop_back();
	}
}

std::string trimmed(std::string_view text) {
	size_t const first = text.find_first_not_of(' ');
	if (first == std::string_view::npos) {
		return {};
	}
	return std::string(text.substr(first, text.find_last_not_of(' ') - first + 1));
}
} // namespace

Plan planFor(int places) {
	places = std::min(places, int(engine_status::kMaxTracks));
	if (places <= 8) {
		return {8, 1, Template::full};
	}
	if (places <= 16) {
		return {8, 2, Template::half};
	}
	if (places <= 32) {
		return {8, 4, Template::quarter};
	}
	return {16, 4, Template::mini};
}

Rect stripRect(int i, Plan const& plan) {
	int const w = kMixWidth / plan.columns;
	int const h = (kMixHeight - (plan.rows - 1) * kGap) / plan.rows;
	return {kMixX + (i % plan.columns) * w, kMixY + (i / plan.columns) * (h + kGap), w, h};
}

int meterHeight(double db, int pixels) {
	double const clamped = std::clamp(db, -48.0, 6.0);
	return int(std::floor((clamped + 48) * pixels / 54 + 0.5));
}

std::vector<std::string> nameLines(std::string_view name, int lines, size_t characters) {
	std::string const all = upper(name);
	if (lines == 1 || all.size() <= characters) {
		return {readout::fitName(all, characters)};
	}
	// Words split at each space, as Python's split(" "): two spaces make an empty word.
	std::vector<std::string> words;
	for (size_t at = 0;;) {
		size_t const space = all.find(' ', at);
		words.push_back(all.substr(at, space == std::string::npos ? std::string::npos : space - at));
		if (space == std::string::npos) {
			break;
		}
		at = space + 1;
	}
	std::string first;
	size_t used = 0;
	while (used < words.size() && trimmed(first + " " + words[used]).size() <= characters) {
		first = trimmed(first + " " + words[used]);
		used++;
	}
	std::string rest;
	if (first.empty()) { // one long word: cut, and the rest is the second line
		first = all.substr(0, characters);
		rest = all.substr(characters);
	}
	else {
		for (size_t i = used; i < words.size(); i++) {
			rest += (i > used ? " " : "") + words[i];
		}
	}
	rest = trimmed(rest);
	if (rest.size() > characters && !std::isdigit(static_cast<unsigned char>(rest.back()))) {
		std::string const head = rest.substr(0, characters + 1);
		if (size_t const space = head.rfind(' '); space != std::string::npos) {
			rest = head.substr(0, space); // whole words only, when there's no number to keep
		}
	}
	return {first, readout::fitName(rest, characters)};
}

std::optional<Banner> bannerFor(popup_text::State const& popup) {
	std::string text = mix::popupText(popup, popup_text::kTextBytes);
	trimEnd(text);
	if (text.empty()) {
		return std::nullopt;
	}
	Banner banner{.text = text, .scale = text.size() <= kBannerLargeCharacters ? 10 : 8};
	if (banner.scale == 8) {
		banner.text = banner.text.substr(0, kBannerCharacters);
		trimEnd(banner.text);
	}
	return banner;
}

bool panelFor(popup_text::State const& popup, bool menu) {
	return menu || (popup.kind != popup_text::Kind::none && popup.text[0] == '\0');
}

} // namespace surface::hdmi::mixpage
