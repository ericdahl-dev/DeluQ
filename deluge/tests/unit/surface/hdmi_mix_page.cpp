#include "hdmi_mix_page.h"
#include "font5x7.h"
#include "wav_take.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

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
	char text[160];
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
	if (places <= 4) { // 5 x 448 px would pass the 1792 px mix area
		return {4, 1, Template::wide, places};
	}
	if (places <= 8) {
		return {8, 1, Template::full, places};
	}
	if (places <= 16) {
		return {8, 2, Template::half, places};
	}
	if (places <= 32) {
		return {8, 4, Template::quarter, places};
	}
	return {16, 4, Template::mini, places};
}

Rect stripRect(int i, Plan const& plan) {
	int const w = kMixWidth / plan.columns;
	int const h = (kMixHeight - (plan.rows - 1) * kGap) / plan.rows;
	int const shift = plan.rows == 1 && plan.places < plan.columns ? (plan.columns - plan.places) * w / 2 : 0;
	return {kMixX + shift + (i % plan.columns) * w, kMixY + (i / plan.columns) * (h + kGap), w, h};
}

int meterHeight(double db, int pixels) {
	double const clamped = std::clamp(db, -48.0, 6.0);
	return int(std::floor((clamped + 48) * pixels / 54 + 0.5));
}

int faderHeight(int position, int pixels) {
	constexpr int kKnobTop = 128, kKnobDefault = 102; // the Deluge's 50 and 40
	return position <= 0 ? 0 : meterHeight(40 * std::log10(double(std::min(position, kKnobTop)) / kKnobDefault), pixels);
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

std::string heading(int number, engine_status::Kind kind, std::string_view name) {
	std::string const all = upper(name);
	if (all.substr(0, all.find(' ')) == engine_status::kindName(kind)) {
		return format("TRACK %d", number);
	}
	return format("%d %s", number, engine_status::kindName(kind));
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
		if (track.hasVolume) {
			s.volume = track.volume;
		}
	}
	return s;
}

void Model::look(MirrorSnapshot const& snapshot, bool running, double boardCpu, double now) {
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
		shown_ = {}; // an engine that comes back starts with no song shown
		songGone_.reset();
		return;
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
		return; // starting: the engine's state isn't read yet
	}
	double const out = output_.shown().peak;
	v.load = load_;
	v.output = clipping ? Tile{"CLIP", Alert::alarm}
	                    : Tile{out < -60 ? std::string("-INF") : format("%d", int(std::lround(out))), Alert::quiet};
	v.underruns = {snapshot.underruns >= 1000 ? std::string("1K+")
	                                          : format("%llu", (unsigned long long)snapshot.underruns),
	               underrunAlert};

	// The WAV take: the surface's state, shown whatever the song (docs/ux/master-record.md section 5).
	if (WavTake const& wav = snapshot.dashboard.wav; wav.state != 0 || wav.low != 0) {
		v.wav = {.state = wav.state,
		         .gap = wav.gap != 0,
		         .error = wav.error,
		         .time = take::elapsed(wav.frames),
		         .name = std::string(wav.name, strnlen(wav.name, sizeof wav.name)).substr(0, 23),
		         .detail = std::string(wav.detail, strnlen(wav.detail, sizeof wav.detail)),
		         .low = wav.low,
		         .left = wav.left};
	}

	// An export from the Push, in the same place, ahead of the take (docs/ux/push-export-page.md section 5)
	if (ExportLine const& line = snapshot.dashboard.exporting; line.kind >= 1 && line.kind <= 3) {
		v.exporting = {.kind = ExportBlock::Kind(line.kind), .percent = std::min<int>(line.percent, 99), .things = line.things};
	}

	// The overlays: the engine's state now, not the song shown.
	v.help = help::pageOf(snapshot.dashboard.help) != nullptr ? snapshot.dashboard.help : help::View::none;
	bool const helping = v.help != help::View::none;
	v.panel = !helping && panelFor(snapshot.dashboard.popup, in.menu);
	v.banner = v.panel ? std::nullopt : bannerFor(snapshot.dashboard.popup);
	v.frames = snapshot.frames;
	bool const covered = v.panel || v.banner || helping;

	// The meters, from each publish of the dashboard (ten times a second).
	if (dashboards_ != snapshot.dashboards) {
		dashboards_ = snapshot.dashboards;
		for (size_t t = 0; t < meters_.size(); t++) {
			meters_[t].update(readout::decibels(snapshot.dashboard.peaks[t], readout::kMixFullScale), now, covered);
			levels_[t].update(meters_[t].shown().level, now);
		}
		reductionHeld_ = reduction_.update(in.songPage.reduction, now);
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
			v.help = help::View::none;
			v.banner.reset();
			return;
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
		return;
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
	v.frozen = status.haze.frozen;
	if (status.current.kind != engine_status::Kind::none) {
		v.selected = readout::fitName(
		    upper(std::string_view(status.current.name, strnlen(status.current.name, sizeof status.current.name))), 10);
	}
	v.play = !status.playing ? mix::Play::stopped : status.recording ? mix::Play::recording : mix::Play::playing;
	v.position = status.countIn  ? std::string("COUNT")
	             : status.playing ? format("%d.%d", (int)status.bar, (int)status.beat)
	                              : std::string("STOP");
	float const bpm = status.bpm >= 0 ? std::min(status.bpm, 99999.f) : 0.f; // NaN too: five digits at most
	v.bpm = bpm >= 999.95f ? format("%.0f", bpm) : format("%.1f", bpm);
	v.external = status.externalClock;
	for (int g = 0; g < v.places; g++) {
		v.strips[size_t(g)] = strip(g, covered);
	}
	if (status.songPage.controls[0].name[0] != 0 && status.songPage.off[0] == 0) {
		int const decibels = ReductionHold::decibels(reductionHeld_);
		v.reduction = decibels != 0 ? format("-%d", decibels) : "0";
	}
	return;
}

View const& Model::update(MirrorSnapshot const& snapshot, bool running, double boardCpu, double now) {
	look(snapshot, running, boardCpu, now);
	if (startBuild_) {
		// As the kiosk starts, whether the engine is up by then or not, and each time the engine does
		bool const starting = view_.message == Message::starting;
		if (!std::exchange(updated_, true) || (starting && !starting_)) {
			start_.begin(now);
		}
		starting_ = starting;
		bool const needed = view_.message == Message::notRunning || view_.help != help::View::none || view_.banner || view_.panel || view_.wav.state != 0;
		if (start_.step(now, starting, needed)) {
			view_.start = startBuild_;
		}
	}
	return view_;
}

} // namespace surface::hdmi::mixpage

// ---------------------------------------------------------------------------------------------------------------------
// The Painter: the reference renderer's drawing (docs/ux/hdmi_mix_page.py), unit by unit (section 12).
namespace surface::hdmi::mixpage {
namespace {
namespace color = mix::color;
constexpr Rect kMixRegion{0, 162, kWidth, kHeight - 162}; ///< Under the header's rule: all of it drawn again at once
constexpr Rect kBannerRect{24, 176, 1872, 92};
constexpr Rect kPanelRect{0, 180, kWidth, 328};
constexpr int kBannerBottom = 268;
constexpr int kPanelBottom = 508;
constexpr int kScaleRight = 92; ///< The dB labels' right edge when the row is full: 12 px left of the first strip
constexpr int kTileWidth = 268, kTileHeight = 72;

/// The largest scale, at most base, at which text is no wider than room (at least least): the position and the tempo.
int fitScale(std::string_view text, int base, int room, int least = 1) {
	int scale = base;
	while (scale > least && font::width(text.size(), scale) > room) {
		scale--;
	}
	return scale;
}

int floorDiv(int a, int b) {
	return a / b - ((a % b != 0) && ((a < 0) != (b < 0)));
}

int textWidth(std::string_view text, int scale) {
	return font::width(text.size(), scale);
}

// The template's parts, relative to the strip's top left after its 4 px inset (the reference's TEMPLATES: the meter's
// x is before the inset, so it is drawn at mx - 4). -1: none.
struct Parts {
	int head, bar, peakLabel, peakY, peakScale, levelLabel, levelY, levelScale;
	int soloY, soloH, soloScale, lowerY, lowerH, lowerScale;
	int mx, my, mw, mh;
	int keyY, keyH, nameLines;
	int ticks[4];
	int tickCount;
	int cut;  ///< Tick cuts' rows
	int line; ///< The peak line's rows
	int headScale = 4;
	int nameScale = 4; ///< The key's lines, 7 x scale + 8 apart
	std::array<int, 3> labels{-12, -24, -36}; ///< The dB scale labels beside full and wide rows: not 0 (the peak's row)
	int labelCount = 3;
	int faderWidth = 10; ///< The fader mark, and its rows above and below the middle one
	int faderHalf = 9;
};
constexpr Parts kParts[5] = {
    {4, 40, 60, 96, 10, 200, 236, 9, 330, 60, 6, 402, 60, 6, 212, 60, 200, 702, 800, 92, 2, {0, -12, -24, -36}, 4, 2, 3, 5, 5,
     {-24, -36}, 2, 18, 17}, // wide: not -12, in the level number's row
    {4, 40, 60, 96, 7, 160, 196, 6, 260, 50, 5, 320, 50, 5, 144, 60, 68, 702, 800, 92, 2, {0, -12, -24, -36}, 4, 2, 3},
    {4, 40, 56, 88, 6, 140, 172, 5, 222, 44, 4, 272, 44, 4, 144, 56, 68, 324, 392, 48, 1, {0, -12, -24, -36}, 4, 2, 3},
    {-1, -1, -1, 48, 6, -1, 100, 4, 134, 36, 4, 176, 36, 4, 144, 48, 68, 162, 0, 40, 1, {0, -12, -24, -36}, 4, 1, 2, 4, 4, {}, 0, 8, 7},
    {-1, -1, -1, 84, 4, -1, -1, 4, 128, 36, 4, 170, 36, 4, 82, 84, 22, 126, 0, 40, 1, {0, -24}, 2, 1, 2, 4, 4, {}, 0, 6, 5},
};

struct Canvas {
	std::span<uint32_t> px;
	std::optional<Rect> hole;   ///< Nothing is drawn in it: the banner or panel over the strips
	int cover = -1;             ///< The banner's or panel's bottom edge: a string or box it would cut isn't drawn
	std::vector<Drawn>* log = nullptr;
	bool inStrip = false;

	void span(int row, int x0, int x1, uint32_t c) const {
		x0 = std::max(x0, 0);
		x1 = std::min(x1, kWidth);
		if (hole && row >= hole->y && row < hole->y + hole->height) {
			span1(row, x0, std::min(x1, hole->x), c);
			span1(row, std::max(x0, hole->x + hole->width), x1, c);
			return;
		}
		span1(row, x0, x1, c);
	}
	void span1(int row, int x0, int x1, uint32_t c) const {
		if (x1 > x0) {
			std::fill(&px[size_t(row) * kWidth + x0], &px[size_t(row) * kWidth + x1], c);
		}
	}
	void fill(int x, int y, int w, int h, uint16_t c) const {
		uint32_t const v = xrgb(c);
		for (int row = std::max(y, 0); row < std::min(y + h, kHeight); row++) {
			span(row, x, x + w, v);
		}
	}
	void fill(Rect r, uint16_t c) const { fill(r.x, r.y, r.width, r.height, c); }
	void frame(int x, int y, int w, int h, uint16_t c, int t) const {
		fill(x, y, w, t, c);
		fill(x, y + h - t, w, t, c);
		fill(x, y, t, h, c);
		fill(x + w - t, y, t, h, c);
	}
	bool cuts(int top, int height) const { return cover >= 0 && top < cover && cover < top + height; }
	void text(int x, int y, std::string_view t, int scale, uint16_t c, uint16_t on = color::black) const {
		if (t.empty() || cuts(y, font::kGlyphHeight * scale)) {
			return;
		}
		if (log) {
			log->push_back({x, y, std::string(t), scale, c, on, inStrip});
		}
		uint32_t const v = xrgb(c);
		for (size_t i = 0; i < t.size(); i++) {
			uint8_t const* const rows = font::glyph(t[i]);
			if (rows == nullptr) {
				continue;
			}
			int const left = x + int(i) * font::kCellWidth * scale;
			for (int row = 0; row < font::kGlyphHeight; row++) {
				for (int column = 0; column < font::kGlyphWidth; column++) {
					if (rows[row] & (0x10 >> column)) {
						for (int dy = 0; dy < scale; dy++) {
							span(y + row * scale + dy, left + column * scale, left + (column + 1) * scale, v);
						}
					}
				}
			}
		}
	}
	void right(int x, int y, std::string_view t, int scale, uint16_t c, uint16_t on = color::black) const {
		text(x - textWidth(t, scale), y, t, scale, c, on);
	}
	void center(int x, int y, int w, std::string_view t, int scale, uint16_t c, uint16_t on = color::black) const {
		text(x + floorDiv(w - textWidth(t, scale), 2), y, t, scale, c, on);
	}
};

// --- The header ---
constexpr Rect kSongRect{24, 16, 580, 42};
constexpr Rect kWavRect{16, 62, 596, 97}; ///< The mode and SELECTED lines' place, which the WAV block takes
constexpr Rect kFrozenRect{16, 110, 341, 45}; ///< In that place's second line, in SELECTED's or the file's name's
constexpr Rect kBarBeatRect{628, 12, 476, 28};
constexpr Rect kPlayRect{628, 58, 56, 56};
constexpr int kBpmX = 1104;
constexpr int kPositionGap = 48; ///< At least this between the position and the BPM: more than any gap inside a position
/// The position's place, x 700-1055: 356 px, ending kPositionGap short of the BPM (section 5)
constexpr Rect kPositionRect{700, 50, kBpmX - kPositionGap - 700, 77};
constexpr Rect kBpmRect{1104, 12, 240, 134};
constexpr Rect kRuleRect{0, 160, kWidth, 2};
constexpr Rect kTileRects[4] = {{1352, 6, kTileWidth, kTileHeight},  // LOAD
                                {1628, 6, kTileWidth, kTileHeight},  // CPU
                                {1352, 82, kTileWidth, kTileHeight}, // UNDERRUNS
                                {1628, 82, kTileWidth, kTileHeight}}; // OUTPUT

void drawTile(Canvas const& s, Rect r, int which, Tile const& t) {
	uint16_t fill = color::black, value = color::text, label = color::dim;
	bool filled = false;
	switch (t.alert) {
	case Alert::quiet: break;
	case Alert::past: value = label = color::amber; break;
	case Alert::warning:
		fill = color::amber;
		filled = true;
		value = label = color::black;
		break;
	case Alert::alarm:
		fill = color::red;
		filled = true;
		value = label = color::black;
		break;
	}
	if (filled) {
		s.fill(r, fill);
	}
	else {
		s.frame(r.x, r.y, r.width, r.height, color::line, 2);
	}
	static constexpr char const* kLabels[4] = {"LOAD", "CPU", nullptr, "OUT"};
	if (which == 2) {
		s.text(r.x + 10, r.y + 6, "UNDER", 4, label, fill);
		s.text(r.x + 10, r.y + 38, "RUNS", 4, label, fill);
	}
	else {
		s.text(r.x + 10, r.y + 22, kLabels[which], 4, label, fill);
	}
	s.right(r.x + kTileWidth - 12, r.y + 15, t.value, 6, value, fill);
}

std::string clock(uint32_t seconds) {
	return take::elapsed(uint64_t(seconds) * 44100);
}

// The WAV take's block (docs/ux/master-record.md section 5): line 1 at scale 6, the file's name or the error's detail
// at scale 4 under it.
void drawWav(Canvas const& s, WavBlock const& wav, bool frozen) {
	int const filled = frozen ? kFrozenRect.y - 64 : 50; // A filled first line ends where HAZE's box begins
	constexpr std::array kErrorLine{"WAV FAILED", "WAV FAILED", "WAV DISK FULL", "WAV 4 GB LIMIT", "WAV PART", "WAV DISK FULL"};
	if (wav.state == 4) {
		s.fill(16, 64, 588, filled, color::red);
		s.text(24, 67, kErrorLine[wav.error < kErrorLine.size() ? wav.error : 0], 6, color::black, color::red);
		if (!frozen) {
			s.text(24, 122, wav.detail, 4, color::text);
		}
		return;
	}
	if (wav.state == 3) {
		s.text(24, 67, "WAV SAVING", 6, color::dim);
	}
	else if (wav.state == 2 && wav.low != 0) {
		// The time left in the take's place, which goes under it (docs/ux/disk-low.md section 5)
		bool const word = wav.low == 2;
		bool const warn = word || wav.gap || wav.left < free_room::kLastMinuteSeconds;
		uint16_t const ground = warn ? color::amber : color::black;
		s.fill(16, 64, 588, filled, ground);
		s.text(24, 67, word ? "DISK LOW" : "LEFT", 6, warn ? color::black : color::amber, ground);
		if (!word) {
			s.text(198, 67, clock(wav.left), 6, warn ? color::black : color::white, ground);
			if (wav.gap) {
				s.text(468, 67, "GAP", 6, color::black, ground);
			}
		}
		if (!frozen) {
			s.text(24, 122, "WAV " + wav.time, 4, color::text);
		}
		return;
	}
	else if (wav.gap) {
		s.fill(16, 64, 588, filled, color::amber);
		s.text(24, 67, "WAV", 6, color::black, color::amber);
		s.text(162, 67, wav.time, 6, color::black, color::amber);
		s.text(468, 67, "GAP", 6, color::black, color::amber);
	}
	else {
		bool const live = wav.state == 2;
		s.text(24, 67, "WAV", 6, live ? color::red : color::dim);
		s.text(162, 67, live ? wav.time : "0:00", 6, live ? color::white : color::dim);
	}
	if (!frozen) {
		s.text(24, 122, wav.name, 4, color::text);
	}
}

/// A low disk with no take (docs/ux/disk-low.md section 5), in the mode line's place.
void drawDiskLow(Canvas const& s, WavBlock const& wav) {
	std::string const line = wav.left < free_room::kFullSeconds ? "DISK FULL: NO WAV"
	                         : wav.left >= 60                   ? format("DISK LOW: %u MIN OF WAV", unsigned(wav.left / 60))
	                                                            : format("DISK LOW: %u S OF WAV", unsigned(wav.left));
	if (wav.low == 2) {
		s.fill(16, 70, 588, 40, color::amber);
		s.text(24, 76, line, 4, color::black, color::amber);
	}
	else {
		s.text(24, 76, line, 4, color::amber);
	}
}

void drawExport(Canvas const& s, ExportBlock const& its) {
	if (its.kind == ExportBlock::Kind::working) {
		int const percent = std::clamp(its.percent, 0, 99);
		s.text(24, 67, "EXPORT", 6, color::white);
		s.right(604, 67, format("%d %%", percent), 6, color::white);
		s.fill(24, 122, 580, 28, color::trough);
		s.frame(24, 122, 580, 28, color::dim, 1);
		s.fill(28, 126, std::max(1, 572 * percent / 100), 20, color::white);
		return;
	}
	bool const failed = its.kind == ExportBlock::Kind::failed;
	if (!failed && its.things == 0) {
		s.text(24, 67, "EXPORT DONE", 6, color::white);
		return;
	}
	uint16_t const box = failed ? color::red : color::amber;
	s.fill(16, 64, 588, 50, box);
	s.text(24, 67, failed ? "EXPORT FAILED" : format("EXPORT: CHECK %d", std::min(its.things, 99)), 6, color::black, box);
}

/// HAZE is frozen (docs/ux/push-haze.md section 6): across a room the one thing of it nobody must miss.
void drawFrozen(Canvas const& s) {
	s.fill(kFrozenRect, color::white);
	s.text(24, 115, "HAZE FROZEN", 5, color::black, color::white);
}

/// The popup's banner, over the strips' tops or in the help page's title's place.
void drawBanner(Canvas const& s, Banner const& b) {
	s.fill(kBannerRect, color::white);
	s.fill(28, 180, kWidth - 56, 92 - 8, color::black);
	s.center(0, 176 + (92 - 7 * b.scale) / 2, kWidth, b.text, b.scale, color::white);
}

/// The help page's rows (docs/ux/hdmi-help-page.md): a control, and what it does.
void drawHelp(Canvas const& s, help::Page const& page) {
	int y = 290;
	for (help::Row const& row : page.shown()) {
		s.text(24, y, row.control, 5, color::white);
		s.text(714, y, row.does, 5, color::text);
		y += 56;
	}
	s.text(24, 1034, "SHIFT + SETUP: BACK TO THE TRACKS", 4, color::dim);
}

void drawPlay(Canvas const& s, mix::Play play) {
	switch (play) {
	case mix::Play::none: break;
	case mix::Play::playing:
		for (int i = 0; i < 56; i++) {
			s.fill(628, 58 + i, std::max(56 - std::abs(i * 2 - 55), 1), 1, color::green);
		}
		break;
	case mix::Play::recording:
		for (int i = 0; i < 56; i++) {
			double const d = i - 27.5;
			int const half = int(std::nearbyint(std::sqrt(std::max(0.0, 28.0 * 28 - d * d))));
			s.fill(628 + 28 - half, 58 + i, 2 * half, 1, color::red);
		}
		break;
	case mix::Play::stopped: s.fill(632, 62, 48, 48, color::dim); break;
	}
}

// --- The strips ---
struct Geometry {
	int x, y, w, h; ///< After the inset
	Template kind;
	Parts const& p;
	Rect box() const { return {x - 4, y, w + 8, h}; }
	Rect meter() const { return {x + p.mx - 4, y + p.my, p.mw, p.mh}; }
	/// The fader mark's place at this volume: 2 px right of the meter, its middle row on the volume's, never under the
	/// meter's bottom row, so that its lowest rows stay clear of the name key.
	Rect fader(int volume) const {
		Rect const m = meter();
		int const middle = m.y + m.height - std::max(faderHeight(volume, m.height), 1);
		return {m.x + m.width + 2, middle - p.faderHalf, p.faderWidth, 2 * p.faderHalf + 1};
	}
	Rect peak() const { return {x, y + p.peakY - 4, p.mx - 12, 7 * p.peakScale + 8}; }
	Rect level() const { return {x, y + p.levelY, p.mx - 12, 7 * p.levelScale}; }
};

Geometry geometryOf(int i, Plan const& plan) {
	Rect const r = stripRect(i, plan);
	return {r.x + 4, r.y, r.width - 8, r.height, plan.kind, kParts[int(plan.kind)]};
}

uint16_t shownColor(Strip const& t) {
	return t.dimmed ? mix::dimmed(t.color) : t.color;
}

void drawMeter(Canvas const& s, Geometry const& g, Strip const& t, std::vector<Rect>* meters) {
	Rect const m = g.meter();
	int const bottom = m.y + m.height;
	if (meters) {
		meters->push_back(m);
	}
	s.fill(m, color::trough);
	int const lit = meterHeight(t.level, m.height);
	struct Zone {
		double low, high;
		uint16_t c;
	};
	for (Zone const z : {Zone{-48, -6, color::green}, Zone{-6, 0, color::amber}, Zone{0, 6, color::red}}) {
		int const low = meterHeight(z.low, m.height), high = meterHeight(z.high, m.height);
		if (lit > low) {
			int const top = std::min(lit, high);
			s.fill(m.x, bottom - top, m.width, top - low, z.c);
		}
	}
	for (int k = 0; k < g.p.tickCount; k++) {
		s.fill(m.x, bottom - meterHeight(g.p.ticks[k], m.height), m.width, g.p.cut, color::black);
	}
	int const up = meterHeight(t.peak, m.height);
	if (up >= g.p.line) {
		s.fill(m.x, bottom - up, m.width, g.p.line, color::white);
	}
}

/// The fader mark (section 5): a left-pointing triangle beside the meter, its tip on the volume's row.
void drawFader(Canvas const& s, Geometry const& g, Strip const& t) {
	if (!t.volume) {
		return;
	}
	Rect const r = g.fader(*t.volume);
	for (int row = 0; row < r.height; row++) {
		int const in = std::abs(row - g.p.faderHalf);
		s.fill(r.x + in, r.y + row, r.width - in, 1, t.dimmed ? color::dim : color::white);
	}
}

void drawPeak(Canvas const& s, Geometry const& g, Strip const& t) {
	int const x = g.x, y = g.y;
	if (t.over) {
		s.fill(g.peak(), color::red);
		s.text(x + 6, y + g.p.peakY, t.peakText, g.p.peakScale, color::black, color::red);
	}
	else {
		s.text(x + 6, y + g.p.peakY, t.peakText.empty() ? "--" : t.peakText, g.p.peakScale,
		       t.peakText.empty() ? color::dim : color::text);
	}
}

void drawLevel(Canvas const& s, Geometry const& g, Strip const& t) {
	if (g.p.levelY < 0) {
		return;
	}
	bool const quiet = t.levelText.empty() || g.kind == Template::quarter;
	s.text(g.x + 6, g.y + g.p.levelY, t.levelText.empty() ? "--" : t.levelText, g.p.levelScale,
	       quiet ? color::dim : color::text);
}

/// Everything in the strip but its meter, its fader mark and its numbers.
void drawStripRest(Canvas const& s, Geometry const& g, Strip const& t) {
	int const x = g.x, y = g.y, w = g.w;
	Parts const& p = g.p;
	uint16_t const shown = shownColor(t);
	if (p.head >= 0) {
		s.text(x + 6, y + p.head, heading(t.number, t.kind, t.name), p.headScale, t.selected ? color::white : color::dim);
		s.fill(x, y + p.bar, w, 8, shown);
	}
	// The name key
	std::vector<std::string> lines;
	std::string const number = format("%d", t.number);
	if (g.kind == Template::mini) {
		lines = {number};
	}
	else if (g.kind == Template::quarter) {
		size_t const room = size_t(std::max(0, (w - 16 - textWidth(number + " ", 4) + 4) / 24));
		lines = {number + " " + readout::fitName(t.name, room)};
	}
	else {
		lines = nameLines(t.name, p.nameLines, size_t((w - 8 + p.nameScale) / (6 * p.nameScale)));
	}
	uint16_t ink, on;
	if (t.selected) {
		s.frame(x, y + p.keyY, w, p.keyH, color::white, 2);
		s.fill(x + 4, y + p.keyY + 4, w - 8, p.keyH - 8, t.color);
		if (t.dimmed) {
			s.fill(x + 7, y + p.keyY + 7, w - 14, p.keyH - 14, color::black);
		}
		ink = t.dimmed ? color::dim : color::black;
		on = t.dimmed ? color::black : t.color;
	}
	else {
		s.frame(x, y + p.keyY, w, p.keyH, shown, 2);
		ink = t.dimmed ? color::dim : color::white;
		on = color::black;
	}
	int const pitch = 7 * p.nameScale + 8; // 36 at scale 4
	int const first = y + p.keyY + floorDiv(p.keyH - (int(lines.size()) * pitch - 8), 2);
	for (size_t n = 0; n < lines.size(); n++) {
		s.center(x, first + int(n) * pitch, w, lines[n], p.nameScale, ink, on);
	}
	if (g.kind == Template::mini) {
		s.center(x, y + 46, w, readout::fitName(t.name, 4), 4, t.dimmed ? color::dim : color::text);
	}
	// No meter: why; with one, its labels
	if (!t.metered) {
		int const mid = y + p.my + p.mh / 2;
		if (g.kind == Template::mini) {
			s.center(x, mid - 14, w, engine_status::kindName(t.kind), 4, color::dim);
		}
		else {
			s.center(x, mid - 32, w, "NO", 4, color::dim);
			s.center(x, mid + 4, w, "METER", 4, color::dim);
		}
	}
	else {
		if (p.peakLabel >= 0) {
			s.text(x + 6, y + p.peakLabel, "PEAK", 4, color::dim);
		}
		if (p.levelLabel >= 0) {
			s.text(x + 6, y + p.levelLabel, "LEVEL", 4, color::dim);
		}
	}
	// SOLO, then MUTE (Arranger) or CLIP OFF (Session) in the same place: the two never both apply
	bool const mini = g.kind == Template::mini;
	int const left = t.metered ? p.mx - 12 : w;
	int const boxW = mini ? 7 * p.soloScale + 8 : std::min(left, textWidth("SOLO", p.soloScale) + 16);
	if (t.soloed && !s.cuts(y + p.soloY, p.soloH)) {
		s.fill(x, y + p.soloY, boxW, p.soloH, color::blue);
		s.center(x, y + p.soloY + (p.soloH - 7 * p.soloScale) / 2, boxW, mini ? "S" : "SOLO", p.soloScale, color::black,
		         color::blue);
	}
	if (t.muted) {
		if (!s.cuts(y + p.lowerY, p.lowerH)) {
			s.fill(x, y + p.lowerY, boxW, p.lowerH, color::amber);
			s.center(x, y + p.lowerY + (p.lowerH - 7 * p.lowerScale) / 2, boxW, mini ? "M" : "MUTE", p.lowerScale,
			         color::black, color::amber);
		}
	}
	else if (t.off && !mini) {
		// CLIP OFF is 188 px at scale 4: beside a full or half strip's meter it takes two lines; quarter strips say OFF;
		// a wide strip's 200 px beside its meter takes it on one line
		std::vector<char const*> words = g.kind == Template::quarter                ? std::vector<char const*>{"OFF"}
		                                 : t.metered && g.kind != Template::wide ? std::vector<char const*>{"CLIP", "OFF"}
		                                                                         : std::vector<char const*>{"CLIP OFF"};
		int const top = words.size() == 2 ? y + p.lowerY : y + p.lowerY + (p.lowerH - 28) / 2;
		for (size_t n = 0; n < words.size(); n++) {
			if (t.metered) {
				s.text(x + 6, top + 36 * int(n), words[n], 4, color::dim);
			}
			else {
				s.center(x, top + 36 * int(n), w, words[n], 4, color::dim);
			}
		}
	}
}
} // namespace

std::vector<Rect> Painter::draw(View const& view, std::span<uint16_t const> push, std::span<uint32_t> canvas) {
	std::vector<Rect> changed;
	meters_.clear();
	if (canvas.size() < size_t(kWidth) * kHeight) {
		return changed;
	}
	Canvas s{.px = canvas, .log = log_};
	// Each unit's key, by its place in keys_: what it shows as last drawn.
	size_t unit = 0;
	auto due = [&](std::string const& key) {
		if (keys_.size() <= unit) {
			keys_.resize(unit + 1);
		}
		bool const differs = keys_[unit] != key;
		keys_[unit++] = key;
		return differs;
	};
	auto clear = [&](Rect r) { s.fill(r, color::black); };

	// The header (section 5): fixed places, each drawn again when what it shows changes.
	// The rule under the header: red while a WAV take records, amber with a gap (docs/ux/master-record.md section 5).
	WavBlock const& wav = view.wav;
	uint16_t const rule = wav.state == 2 ? (wav.gap ? color::amber : color::red) : color::line;
	if (due(format("rule/%d", rule))) {
		s.fill(kRuleRect, rule);
		changed.push_back(kRuleRect);
	}
	auto header = [&](Rect r, std::string const& key, auto&& draw) {
		if (due(key)) {
			clear(r);
			draw();
			changed.push_back(r);
		}
	};
	header(kSongRect, view.song + (view.songDim ? "/dim" : ""),
	       [&] { s.text(24, 16, view.song, 6, view.songDim ? color::dim : color::white); });
	// The mode and SELECTED lines, or the WAV take's block in their place: one unit, x 16-611, y 62-158.
	std::string const leftKey = wav.state == 0 ? "mode/" + view.mode + "/" + view.selected
	                                            : format("wav/%d/%d/%d/", wav.state, wav.gap, wav.error) + wav.time + "/"
	                                                  + wav.name + "/" + wav.detail;
	std::string const lowKey = wav.low == 0 ? "" : format("/low%d/%u", wav.low, unsigned(wav.left));
	ExportBlock const& exporting = view.exporting;
	std::string const exportKey = exporting.kind == ExportBlock::Kind::none ? "" : format("export/%d/%d/%d/", int(exporting.kind), exporting.percent, exporting.things);
	header(kWavRect, exportKey + leftKey + lowKey + (view.frozen ? "/frozen" : ""), [&] {
		if (exporting.kind != ExportBlock::Kind::none) {
			drawExport(s, exporting);
			return;
		}
		if (view.frozen) {
			drawFrozen(s);
		}
		if (wav.state == 0) {
			if (wav.low != 0) {
				drawDiskLow(s, wav);
			}
			else {
				s.text(24, 76, view.mode, 4, color::dim);
			}
			if (!view.selected.empty() && !view.frozen) {
				s.text(24, 116, "SELECTED", 4, color::dim);
				s.text(24 + textWidth("SELECTED ", 4) + 4, 116, view.selected, 4, color::text);
			}
			return;
		}
		drawWav(s, wav, view.frozen);
	});
	bool const transport = view.play != mix::Play::none;
	header(kBarBeatRect, format("%d", int(view.play)), [&] {
		if (transport) {
			s.text(628, 12, "BAR.BEAT", 4, color::dim);
		}
		if (view.play == mix::Play::recording) {
			s.text(628 + textWidth("BAR.BEAT ", 4) + 20, 12, "RECORDING", 4, color::red);
		}
	});
	header(kPlayRect, format("%d", int(view.play)), [&] { drawPlay(s, view.play); });
	header(kPositionRect, transport ? view.position + format("/%d", int(view.play)) : "", [&] {
		if (transport) {
			// Bar 1000 on shrinks to keep its gap to the BPM, on the same bottom line, y 127 (section 5)
			int const scale = fitScale(view.position, 11, kPositionRect.width, kMinScale);
			s.text(700, 50 + 7 * (11 - scale), view.position, scale,
			       view.play == mix::Play::stopped ? color::dim : color::white);
		}
	});
	header(kBpmRect, transport ? view.bpm + (view.external ? "/ext" : "/int") : "", [&] {
		if (transport) {
			s.text(1104, 12, "BPM", 4, color::dim);
			int const scale = fitScale(view.bpm, 8, kBpmRect.width);
			s.text(1104, 50 + 7 * (8 - scale), view.bpm, scale, color::white);
			s.text(1104, 118, view.external ? "EXT CLOCK" : "INT CLOCK", 4, color::dim);
		}
	});
	Tile const* const tiles[4] = {&view.load, &view.cpu, &view.underruns, &view.output};
	for (int k = 0; k < 4; k++) {
		header(kTileRects[k], tiles[k]->value + format("/%d", int(tiles[k]->alert)),
		       [&] { drawTile(s, kTileRects[k], k, *tiles[k]); });
	}

	// The mix area: a message, or the strips; another layout, and all of it is drawn again (section 12).
	Plan const plan = planFor(view.places);
	bool const playable = view.message == Message::none || view.message == Message::noSong;
	help::Page const* const helpPage = playable && !view.start ? help::pageOf(view.help) : nullptr;
	std::string const mixKey = helpPage ? format("help/%d", int(view.help)) // Whatever the tracks do under it
	                                    : format("%d/%d/%d", int(view.message),
	                                             view.message == Message::none ? view.places : 0, int(plan.kind))
	                                          + (view.start ? "/start/" + *view.start : "");
	size_t const headerRects = changed.size();
	bool const whole = mixKey_ != mixKey;
	if (whole) {
		mixKey_ = mixKey;
		clear(kMixRegion);
		overlay_.reset();
		keys_.resize(unit); // every unit after the header's is drawn again
	}
	if (view.start) {
		if (whole) {
			s.center(0, 260, kWidth, start_screen::kName, 24, color::white);
			s.center(0, 460, kWidth, start_screen::buildLine(*view.start), 6, color::dim);
			s.center(0, 580, kWidth, start_screen::kModified, 10, color::white);
			s.center(0, 710, kWidth, start_screen::kVoices, 6, color::text);
			if (view.message == Message::starting) {
				s.center(0, 900, kWidth, "ENGINE STARTING", 6, color::dim);
			}
			changed.push_back(kMixRegion);
		}
		return changed;
	}
	if (helpPage) {
		if (whole) {
			drawHelp(s, *helpPage);
			changed.push_back(kMixRegion);
		}
		// The title, or the banner while there is one
		if (due(view.banner ? format("banner %d ", view.banner->scale) + view.banner->text : "title")) {
			clear(kBannerRect);
			if (view.banner) {
				drawBanner(s, *view.banner);
			}
			else {
				s.text(24, 194, helpPage->title, 8, color::white);
			}
			if (!whole) {
				changed.push_back(kBannerRect);
			}
		}
		return changed;
	}
	if (view.message != Message::none) {
		if (whole) {
			int const y = 176 + 896 / 2 - 42;
			switch (view.message) {
			case Message::none: break;
			case Message::starting: s.center(0, y, kWidth, "ENGINE STARTING", 12, color::dim); break;
			case Message::notRunning:
				s.fill(0, y - 36, kWidth, 156, color::red);
				s.center(0, y, kWidth, "ENGINE NOT RUNNING", 12, color::black, color::red);
				break;
			case Message::noSong: s.center(0, y, kWidth, "NO SONG", 12, color::text); break;
			}
			changed.push_back(kMixRegion);
		}
		if (view.message != Message::noSong) {
			return changed;
		}
	}
	bool const strips = view.message == Message::none; // NO SONG has the overlays alone over it (section 8)

	// The overlay's place: nothing under it is drawn while it shows, and what it would cut isn't drawn at all.
	std::optional<Rect> const overlay = view.panel ? std::optional<Rect>(kPanelRect)
	                                    : view.banner ? std::optional<Rect>(kBannerRect)
	                                                  : std::nullopt;
	if (overlay_ && overlay_ != overlay) {
		clear(*overlay_); // what was under it is drawn again below: its units' keys say how it was covered
		changed.push_back(*overlay_);
	}
	int const cover = view.panel ? kPanelBottom : view.banner ? kBannerBottom : -1;
	s.hole = overlay;
	std::string const covering = overlay ? format("/cover %d", cover) : std::string();

	// The dB scale labels: beside full and wide strips only, without 0 (nor -12 beside wide strips: their level's row),
	// right-aligned 12 px left of the first strip's box
	int const firstX = stripRect(0, plan).x;
	Rect const labelsRect{0, kMixY, firstX, kMixHeight};
	bool const labels = strips && due(format("labels %d %d %d", int(plan.kind), view.places > 0, firstX) + covering);
	if (labels) {
		clear(labelsRect);
		Parts const& p = kParts[int(plan.kind)];
		if ((plan.kind == Template::wide || plan.kind == Template::full) && view.places > 0) {
			int const bottom = kMixY + p.my + p.mh;
			for (int k = 0; k < p.labelCount; k++) {
				s.right(firstX - (kMixX - kScaleRight), bottom - meterHeight(p.labels[k], p.mh) - 14,
				        format("%d", p.labels[k]), 4, color::dim);
			}
		}
		changed.push_back(labelsRect);
	}
	// The song's compressor, in the same margin under the labels, whatever the strips' layout (docs/ux/push-song-compressor.md
	// section 5): the labels' clearing took it too
	if (strips && (due("comp " + view.reduction) || labels)) {
		constexpr Rect kReductionRect{8, 996, 92, 64};
		clear(kReductionRect);
		if (!view.reduction.empty()) {
			s.text(kReductionRect.x, kReductionRect.y, "COMP", 4, color::dim);
			s.right(kReductionRect.x + kReductionRect.width, kReductionRect.y + 36, view.reduction, 4, color::text);
		}
		changed.push_back(kReductionRect);
	}

	// The strips: each its rest, its meter, its peak, its level number and its fader mark
	s.inStrip = true;
	for (int i = 0; strips && i < view.places; i++) {
		Strip const& t = view.strips[size_t(i)];
		Geometry const g = geometryOf(i, plan);
		bool const under = overlay && g.y < cover;
		s.cover = under ? cover : -1;
		std::string const cut = under ? covering : std::string();
		std::string const rest = t.shown ? format("%d %d %s %04x %d%d%d%d%d%d", t.number, int(t.kind), t.name.c_str(),
		                                          t.color, t.selected, t.dimmed, t.metered, t.muted, t.soloed, t.off)
		                                       + cut
		                                 : "none";
		Rect const meter = g.meter();
		int const lit = meterHeight(t.level, meter.height), up = meterHeight(t.peak, meter.height);
		std::string const meterKey = format("%d %d", lit, up);
		std::string const peakKey = t.peakText + (t.over ? "/over" : "") + cut;
		std::string const levelKey = t.levelText + cut;
		// Its row, not its position: a turn too small to move it draws nothing
		std::string const faderKey = t.volume ? format("%d", g.fader(*t.volume).y) : "";
		bool const restDue = due(rest);
		size_t const meterUnit = unit;
		std::string const oldMeter = keys_.size() > meterUnit ? keys_[meterUnit] : std::string();
		bool const meterDue = due(meterKey), peakDue = due(peakKey), levelDue = due(levelKey);
		std::string const oldFader = keys_.size() > unit ? keys_[unit] : std::string();
		bool const faderDue = due(faderKey);
		if (restDue) {
			clear(g.box());
			if (t.shown) {
				drawStripRest(s, g, t);
				if (t.metered) {
					drawMeter(s, g, t, &meters_);
					drawPeak(s, g, t);
					drawLevel(s, g, t);
					drawFader(s, g, t);
				}
			}
			changed.push_back(g.box());
			continue;
		}
		if (!t.shown || !t.metered) {
			continue;
		}
		if (meterDue) {
			drawMeter(s, g, t, nullptr);
			// Only the rows between the old and new heights, and the peak line's old and new rows, changed.
			int oldLit = 0, oldUp = 0;
			std::sscanf(oldMeter.c_str(), "%d %d", &oldLit, &oldUp);
			int const bottom = meter.y + meter.height;
			auto band = [&](int top, int rows) {
				if (rows > 0) {
					changed.push_back({meter.x, top, meter.width, rows});
				}
			};
			band(bottom - std::max(lit, oldLit), std::abs(lit - oldLit));
			if (up != oldUp) {
				band(bottom - oldUp, oldUp >= g.p.line ? g.p.line : 0);
				band(bottom - up, up >= g.p.line ? g.p.line : 0);
			}
		}
		if (peakDue) {
			clear(g.peak());
			drawPeak(s, g, t);
			changed.push_back(g.peak());
		}
		if (levelDue && g.p.levelY >= 0) {
			clear(g.level());
			drawLevel(s, g, t);
			changed.push_back(g.level());
		}
		if (faderDue) { // From where it was to where it is, and nothing between
			Rect place = g.fader(0);
			int oldY = 0;
			bool const was = std::sscanf(oldFader.c_str(), "%d", &oldY) == 1;
			if (was) {
				place.y = oldY;
				clear(place);
				changed.push_back(place);
			}
			drawFader(s, g, t);
			if (t.volume) {
				changed.push_back(g.fader(*t.volume));
			}
		}
	}
	s.inStrip = false;
	s.cover = -1;
	s.hole.reset();

	// The banner or the panel, over the strips
	std::string const overlayKey = view.panel    ? format("panel %llu %d", (unsigned long long)view.frames,
	                                                      int(push.size() == size_t(kFrameWidth) * kFrameHeight))
	                               : view.banner ? format("banner %d ", view.banner->scale) + view.banner->text
	                                             : std::string("none");
	if (due(overlayKey) && overlay) {
		if (view.panel) {
			s.fill(0, 180, kWidth, 4, color::white);
			s.fill(0, 504, kWidth, 4, color::white);
			if (push.size() == size_t(kFrameWidth) * kFrameHeight) {
				scaleFrame(push, 2, canvas.subspan(size_t(184) * kWidth), kWidth);
			}
			else {
				s.fill(0, 184, kWidth, 320, color::black);
			}
		}
		else {
			drawBanner(s, *view.banner);
		}
		changed.push_back(*overlay);
	}
	overlay_ = overlay;
	if (whole) { // one rectangle for the whole mix area
		changed.resize(headerRects);
		changed.push_back(kMixRegion);
	}
	return changed;
}

} // namespace surface::hdmi::mixpage
