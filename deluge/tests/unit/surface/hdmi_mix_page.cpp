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

std::string format(char const* pattern, auto... values) {
	char text[48];
	std::snprintf(text, sizeof text, pattern, values...);
	return text;
}

/// A whole dB as shown: "+3" above 0, "-12"; empty for none or under -48 dB.
std::string decibelText(std::optional<int> db) {
	if (!db || *db < -48) {
		return {};
	}
	return *db > 0 ? format("+%d", *db) : format("%d", *db);
}

bool hasMeter(engine_status::Kind kind) {
	return kind == engine_status::Kind::synth || kind == engine_status::Kind::kit || kind == engine_status::Kind::audio;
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

void Model::LevelNumber::update(double db, double now) {
	std::optional<int> const number = db <= readout::kSilent ? std::nullopt : std::optional<int>(int(std::nearbyint(db)));
	if (number != shown && (!at || now - *at >= kLevelSeconds - 1e-6)) { // read ticks drift a hair
		shown = number;
		at = now;
	}
}

Strip Model::strip(int g, bool covered) const {
	engine_status::Status const& status = shown_;
	Strip s;
	if (g >= std::min(status.gridCount, engine_status::kMaxTracks) || status.grid[g] == engine_status::kNotListed) {
		return s;
	}
	int const t = status.grid[g];
	engine_status::Track const& track = status.tracks[t];
	s.shown = true;
	s.number = g + 1;
	s.kind = track.kind;
	s.name = upper(std::string_view(track.name, strnlen(track.name, sizeof track.name)));
	s.color = mix::trackColor(track.hue);
	s.selected = status.currentTrack == t;
	s.muted = track.muted;
	s.soloed = track.soloed;
	s.off = track.off;
	s.dimmed = !track.soloed && (track.muted || track.off || status.anySolo);
	s.metered = hasMeter(track.kind);
	if (s.metered) {
		readout::Ballistics::Shown const& m = meters_[size_t(t)].shown();
		s.level = m.level;
		s.peak = m.peak;
		s.over = m.over && !covered;
		s.peakText = s.over ? format("+%d", *m.over) : decibelText(m.number);
		s.levelText = decibelText(levels_[size_t(t)].shown);
	}
	return s;
}

View const& Model::update(MirrorSnapshot const& snapshot, bool running, double boardCpu, double now) {
	View& v = view_;
	v = View{};
	v.cpu = {format("%d%%", int(std::lround(std::clamp(boardCpu, 0.0, 999.0)))), Alert::quiet};
	Tile const none{"--", Alert::quiet};
	v.load = v.underruns = v.output = none;
	if (!running) {
		if (!goneSince_) {
			goneSince_ = now;
		}
		v.message = now - *goneSince_ < kStartingSeconds ? Message::starting : Message::notRunning;
		clip_.reset();
		heartbeat_.reset();
		dashboards_.reset();
		return v;
	}
	goneSince_.reset();

	// The health, from each publish of the levels (every 0.25 s); the holds run on the kiosk's clock.
	bool const newLevels = heartbeat_ != snapshot.heartbeat;
	heartbeat_ = snapshot.heartbeat;
	if (newLevels) {
		int const percent = int(std::min<long>(999, std::lround(snapshot.audioLoad)));
		load_ = {format("%d%%", percent), loadAlert_.update(percent)};
		output_.update(readout::decibels(snapshot.outputPeak, readout::kOutputFullScale), now);
	}
	bool const clipping = clip_.update(newLevels ? snapshot.outputPeak : 0, now);
	Alert const underrunAlert = underruns_.update(snapshot.underruns, now);
	engine_status::Status const& in = snapshot.dashboard.status;
	if (snapshot.dashboards == 0 || !snapshot.dashboard.statusRead) {
		return v; // starting: the engine's state isn't read yet
	}
	double const out = output_.shown().peak;
	v.load = load_;
	v.output = clipping ? Tile{"CLIP", Alert::alarm}
	                    : Tile{out < -60 ? std::string("-INF") : format("%d", int(std::lround(out))), Alert::quiet};
	v.underruns = {snapshot.underruns >= 1000 ? std::string("1K+")
	                                          : format("%llu", (unsigned long long)snapshot.underruns),
	               underrunAlert};

	// The overlays: the engine's state now, not the song shown.
	v.panel = panelFor(snapshot.dashboard.popup, in.menu);
	v.banner = v.panel ? std::nullopt : bannerFor(snapshot.dashboard.popup);
	v.frames = snapshot.frames;
	bool const covered = v.panel || v.banner;

	// The meters, from each publish of the dashboard (ten times a second).
	if (dashboards_ != snapshot.dashboards) {
		dashboards_ = snapshot.dashboards;
		for (size_t t = 0; t < meters_.size(); t++) {
			meters_[t].update(readout::decibels(snapshot.dashboard.peaks[t], readout::kMixFullScale), now, covered);
			levels_[t].update(meters_[t].shown().level, now);
		}
	}

	// A song gone for less than kNoSongSeconds is still shown: a song loading doesn't flash NO SONG. Before the first
	// song, that time is starting.
	bool noSong = false;
	if (in.song) {
		shown_ = in;
		songGone_.reset();
	}
	else {
		if (!songGone_) {
			songGone_ = now;
		}
		bool const waited = now - *songGone_ >= kNoSongSeconds;
		if (!shown_.song && !waited) {
			v.message = Message::starting;
			v.load = v.underruns = v.output = none;
			v.panel = false;
			v.banner.reset();
			return v;
		}
		if (!shown_.song || waited) {
			noSong = true;
			shown_ = in;
		}
	}
	engine_status::Status const& status = shown_;
	if (noSong) {
		v.message = Message::noSong;
		v.song = "NO SONG";
		v.songDim = true;
		return v;
	}
	v.message = Message::none;
	v.song = status.songName[0] ? readout::fitName(upper(std::string_view(status.songName,
	                                                                      strnlen(status.songName, sizeof status.songName))),
	                                               16)
	                            : "UNSAVED SONG";
	v.places = std::min(status.gridCount, engine_status::kMaxTracks);
	std::string const count = v.places == status.trackCount
	                              ? format("%d TRACK%s", v.places, v.places == 1 ? "" : "S")
	                              : format("%d/%d TRACKS", v.places, (int)status.trackCount);
	v.mode = std::string(status.arranger ? "ARRANGER - " : "SESSION - ") + count;
	if (status.current.kind != engine_status::Kind::none) {
		v.selected = readout::fitName(
		    upper(std::string_view(status.current.name, strnlen(status.current.name, sizeof status.current.name))), 10);
	}
	v.play = !status.playing ? mix::Play::stopped : status.recording ? mix::Play::recording : mix::Play::playing;
	v.position = status.countIn  ? std::string("COUNT")
	             : status.playing ? format("%d.%d", (int)status.bar, (int)status.beat)
	                              : std::string("STOP");
	v.bpm = status.bpm >= 999.95f ? format("%.0f", status.bpm) : format("%.1f", status.bpm);
	v.external = status.externalClock;
	for (int g = 0; g < v.places; g++) {
		v.strips[size_t(g)] = strip(g, covered);
	}
	return v;
}

} // namespace surface::hdmi::mixpage
