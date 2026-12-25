#include "push_mix_page.h"
#include "font5x7.h"
#include <algorithm>
#include <cstring>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>

namespace surface::mix {
namespace {
constexpr int W = kDisplayWidth;
constexpr int H = kDisplayHeight;
constexpr int kMeterTop = 54;
constexpr int kMeterBottom = kMeterTop + kMeterPixels; ///< One past the meter's lowest row
constexpr size_t kSongCharacters = 28;
constexpr size_t kSongShown = 8; ///< Between the keys and the audio load: x 244 to 337
constexpr size_t kNameCharacters = 9;
constexpr size_t kPopupCharacters = 52;

// --- Colors, as the design's renderer computes them (docs/ux/push_mix_page.py) ---
struct Rgb {
	int r, g, b;
};
Rgb rgbOf(uint16_t c) {
	int const r = c >> 11, g = c >> 5 & 63, b = c & 31;
	return {r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2};
}
uint16_t to565(int r, int g, int b) {
	return uint16_t(r >> 3 << 11 | g >> 2 << 5 | b >> 3);
}
/// Python's round(): halves to even, as nearbyint() in the default rounding mode.
int roundEven(double v) {
	return int(std::nearbyint(v));
}
double luminance(uint16_t c) {
	Rgb const rgb = rgbOf(c);
	auto linear = [](int v) {
		double const s = v / 255.0;
		return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
	};
	return 0.2126 * linear(rgb.r) + 0.7152 * linear(rgb.g) + 0.0722 * linear(rgb.b);
}
double contrastOnBlack(uint16_t c) {
	return (luminance(c) + 0.05) / 0.05;
}

std::string upper(std::string_view text) {
	std::string out(text);
	for (char& c : out) {
		c = char(std::toupper(static_cast<unsigned char>(c)));
	}
	return out;
}

std::string format(char const* pattern, auto... values) {
	char text[48];
	std::snprintf(text, sizeof text, pattern, values...);
	return text;
}

// --- Drawing ---
struct Canvas {
	Pixels pixels;
	void fill(int x, int y, int w, int h, uint16_t c) const {
		int const x0 = std::max(x, 0), x1 = std::min(x + w, W);
		for (int row = std::max(y, 0); row < std::min(y + h, H); row++) {
			std::fill(&pixels[size_t(row) * W + x0], &pixels[size_t(row) * W + std::max(x0, x1)], c);
		}
	}
	void frame(int x, int y, int w, int h, uint16_t c) const {
		fill(x, y, w, 1, c);
		fill(x, y + h - 1, w, 1, c);
		fill(x, y, 1, h, c);
		fill(x + w - 1, y, 1, h, c);
	}
	void text(int x, int y, std::string_view text, int scale, uint16_t c) const {
		font::draw(text, scale, x, y, [&](int px, int py) {
			if (px >= 0 && px < W && py >= 0 && py < H) {
				pixels[size_t(py) * W + px] = c;
			}
		});
	}
	void right(int x, int y, std::string_view t, int scale, uint16_t c) const {
		text(x - font::width(t.size(), scale), y, t, scale, c);
	}
	void center(int x, int y, int w, std::string_view t, int scale, uint16_t c) const {
		text(x + (w - font::width(t.size(), scale)) / 2, y, t, scale, c);
	}
};

void drawReadout(Canvas const& s, int x, int w, std::string_view top, std::string_view bottom, Readout const& r) {
	uint16_t color = color::dim;
	switch (r.alert) {
	case Alert::quiet: break;
	case Alert::past: color = color::amber; break;
	case Alert::warning:
		s.fill(x, 0, w, 20, color::amber);
		color = color::black;
		break;
	case Alert::alarm:
		s.fill(x, 0, w, 20, color::red);
		color = color::black;
		break;
	}
	s.text(x + 3, 2, top, 1, color);
	s.text(x + 3, 11, bottom, 1, color);
	s.text(x + 7 + font::width(std::max(top.size(), bottom.size()), 1), 3, r.value, 2, color);
}

/// What the encoders turn, over the first two encoders, as the buttons above them choose it: the one chosen filled.
void drawKey(Canvas const& s, int i, std::string_view name, bool chosen) {
	int const x = i * kColumnWidth + 2;
	if (chosen) {
		s.fill(x, 0, kColumnWidth - 4, 20, color::white);
	}
	else {
		s.frame(x, 0, kColumnWidth - 4, 20, color::dim);
	}
	s.center(x, 3, kColumnWidth - 4, name, 2, chosen ? color::black : color::white);
}

/// What there is room for of a song's name, cut after a whole word if one ends in it: half a word beside the filled key
/// reads as a third key's label.
std::string_view songShown(std::string_view song) {
	if (song.size() <= kSongShown) {
		return song;
	}
	size_t const wordEnds = song.rfind(' ', kSongShown);
	return song.substr(0, wordEnds != std::string_view::npos && wordEnds > 0 ? wordEnds : kSongShown);
}

void drawStatusLine(Canvas const& s, Page const& p) {
	drawKey(s, 0, "VOLUME", !p.pans);
	drawKey(s, 1, "PAN", p.pans);
	s.text(244, 3, songShown(p.song), 2, color::dim);
	drawReadout(s, 346, 85, "AUDIO", "LOAD", p.load);
	drawReadout(s, 434, 75, "UNDER", "RUNS", p.underruns);
	drawReadout(s, 512, 81, "OUT", "DBFS", p.output);
	switch (p.play) {
	case Play::none: break;
	case Play::playing:
		for (int i = 0; i < 12; i++) {
			s.fill(606, 4 + i, 12 - std::abs(i * 2 - 11) / 2 * 2, 1, color::green);
		}
		break;
	case Play::recording: {
		constexpr int widths[12] = {4, 8, 10, 12, 12, 12, 12, 12, 12, 10, 8, 4};
		for (int i = 0; i < 12; i++) {
			s.fill(606 + (12 - widths[i]) / 2, 4 + i, widths[i], 1, color::red);
		}
		break;
	}
	case Play::stopped: s.fill(606, 4, 12, 12, color::dim); break;
	}
	if (p.play != Play::none) {
		s.text(626, 3, p.position, 2, p.play == Play::stopped ? color::dim : color::white);
		s.right(814, 3, p.bpm, 2, color::white);
		s.text(818, 10, p.external ? "EXT" : "BPM", 1, color::dim);
	}
	s.right(956, 3, p.bank, 2, color::text);
}

/// The fader mark (design, section 13): a left-pointing triangle, 9 rows by 5 px, its tip at X+109 on the row of the
/// volume's place on the meter's scale; row middle + d spans X+109+|d| to X+113. Height 0 (under -48 dB) sits beside
/// the meter's bottom row, one higher than the scale gives, so a black row stays between it and the name key.
void drawFaderMark(Canvas const& s, int x, int volume, uint16_t ink) {
	int const middle = std::min(kMeterBottom - faderMarkHeight(volume), kMeterBottom - 1);
	for (int d = -4; d <= 4; d++) {
		s.fill(x + 109 + std::abs(d), middle + d, 5 - std::abs(d), 1, ink);
	}
}

/// A pan's place: a bar from the center, half of it 16 px, over a line that shows its ends (design, section 14).
void drawPanBar(Canvas const& s, int x, int pan, uint16_t ink) {
	constexpr int kHalf = 16;
	int from = std::clamp(int(std::lround((pan - 64) * kHalf / 64.0)), -kHalf, kHalf);
	if (pan != 64 && std::abs(from) < 2) { // One pixel beside the center line doesn't show
		from = pan < 64 ? -2 : 2;
	}
	s.fill(x, 31, 2 * kHalf + 1, 1, color::dim);
	s.fill(x + kHalf + std::min(from, 0), 29, std::abs(from) + 1, 5, ink);
	s.fill(x + kHalf, 26, 1, 11, ink);
}

void drawColumn(Canvas const& s, int i, Column const& c) {
	int const x = i * kColumnWidth;
	uint16_t const shown = c.dimmed ? dimmed(c.color) : c.color;
	// The name key shows the selection. From track 100 on the number is small beside a pan, whose letter would touch it
	bool const small = c.pan && c.heading.size() > 2;
	s.text(x + 10, small ? 32 : 25, c.heading, small ? 1 : 2, color::dim);
	uint16_t const ink = c.dimmed ? color::dim : color::white;
	if (c.pan) {
		int const shownPan = engine_status::panForDisplay(*c.pan);
		s.right(x + 75, 25, shownPan == 0 ? "C" : format("%c%d", shownPan < 0 ? 'L' : 'R', std::abs(shownPan)), 2, ink);
		drawPanBar(s, x + 80, *c.pan, ink);
	}
	else if (c.volume) {
		s.right(x + 75, 25, std::to_string(engine_status::volumeForDisplay(*c.volume)), 2, ink);
	}
	s.fill(x + 4, 44, 112, 4, shown);
	if (!c.metered) {
		s.center(x + 76, 86, 32, "NO", 1, color::dim);
		s.center(x + 76, 95, 32, "METER", 1, color::dim);
	}
	else {
		s.fill(x + 76, kMeterTop, 32, kMeterPixels, color::trough);
		struct Band {
			int low, high;
			uint16_t color;
		};
		for (Band const band : {Band{0, 63, color::green}, Band{63, 72, color::amber}, Band{72, 81, color::red}}) {
			if (c.level > band.low) {
				int const top = std::min(c.level, band.high);
				s.fill(x + 76, kMeterBottom - top, 32, top - band.low, band.color);
			}
		}
		for (int const tick : {0, -12, -24, -36}) {
			int const y = kMeterBottom - meterHeight(tick);
			s.fill(x + 70, y, 4, 1, color::dim);
			s.fill(x + 76, y, 32, 1, color::black);
		}
		s.text(x + 63, kMeterBottom - meterHeight(0) - 3, "0", 1, color::dim);
		if (c.volume) {
			drawFaderMark(s, x, *c.volume, c.dimmed ? color::dim : color::white);
		}
		if (c.hold >= 2) {
			s.fill(x + 76, kMeterBottom - c.hold, 32, 2, color::white);
		}
		if (c.over) {
			s.fill(x + 6, 51, 52, 20, color::red);
			s.text(x + 10, 54, c.peak, 2, color::black);
		}
		else {
			s.text(x + 10, 54, c.peak, 2, color::text);
		}
	}
	if (c.soloed) {
		s.fill(x + 6, 94, 54, 20, color::blue);
		s.text(x + 10, 97, "SOLO", 2, color::black);
	}
	if (c.muted) {
		s.fill(x + 6, 117, 54, 20, color::amber);
		s.text(x + 10, 120, "MUTE", 2, color::black);
	}
	if (c.selected) {
		s.fill(x + 2, 140, 116, 20, c.color);
		if (c.dimmed) {
			s.fill(x + 4, 142, 112, 16, color::black);
		}
		s.center(x + 2, 143, 116, c.name, 2, c.dimmed ? color::dim : color::black);
	}
	else {
		s.frame(x + 2, 140, 116, 20, shown);
		s.center(x + 2, 143, 116, c.name, 2, c.dimmed ? color::dim : color::white);
	}
}

void drawDock(Canvas const& s, OledImage oled) {
	constexpr int kLeft = 352, kTop = 44;
	s.fill(351, kTop, 258, 96, color::black);
	for (int y = 0; y < 48; y++) {
		for (int x = 0; x < 128; x++) {
			if (oled[(y / 8) * 128 + x] & (1 << (y % 8))) {
				s.fill(kLeft + 2 * x, kTop + 2 * y, 2, 2, color::white);
			}
		}
	}
	s.frame(351, kTop, 258, 96, color::white);
}

/// The table of track colors, made once.
std::array<uint16_t, 192> const& trackColors() {
	static std::array<uint16_t, 192> const colors = [] {
		std::array<uint16_t, 192> table{};
		for (int hue = 0; hue < 192; hue++) {
			// RGB::fromHue(): a raised cosine for each channel, red at 0, green 64, blue 128; scaled so the largest is 255.
			double parts[3];
			for (int channel = 0; channel < 3; channel++) {
				int const d = std::abs(hue - channel * 64);
				int const away = std::min(d, 192 - d);
				parts[channel] = away < 64 ? (1 + std::cos(std::numbers::pi * away / 64)) / 2 : 0;
			}
			double const top = std::max({parts[0], parts[1], parts[2]});
			int rgb[3];
			for (int channel = 0; channel < 3; channel++) {
				rgb[channel] = roundEven(255 * parts[channel] / top);
			}
			table[hue] = color::white;
			for (int step = 0; step <= 8; step++) {
				auto toward = [&](int v) { return roundEven(v + (255 - v) * step / 8.0); };
				uint16_t const c = to565(toward(rgb[0]), toward(rgb[1]), toward(rgb[2]));
				if (contrastOnBlack(c) >= 7) {
					table[hue] = c;
					break;
				}
			}
		}
		return table;
	}();
	return colors;
}

bool hasMeter(engine_status::Kind kind) {
	return kind == engine_status::Kind::synth || kind == engine_status::Kind::kit || kind == engine_status::Kind::audio;
}

/// The window's first grid column.
int firstColumn(Input const& input, engine_status::Status const& status) {
	return std::max(0, status.gridScroll + input.window);
}

} // namespace

uint16_t trackColor(int hue) {
	return trackColors()[size_t(((hue % 192) + 192) % 192)];
}

uint16_t dimmed(uint16_t rgb565) {
	Rgb const c = rgbOf(rgb565);
	return to565(c.r * 3 / 5, c.g * 3 / 5, c.b * 3 / 5);
}

TrackKeys trackKeys(engine_status::Status const& status) {
	TrackKeys keys{};
	for (size_t i = 0; status.song && i < keys.size(); i++) {
		int const g = std::max(0, status.gridScroll) + int(i);
		if (g >= std::min(status.gridCount, engine_status::kMaxTracks) || status.grid[g] == engine_status::kNotListed) {
			continue;
		}
		engine_status::Track const& track = status.tracks[status.grid[g]];
		Rgb const c = rgbOf(trackColor(track.hue));
		keys[i] = {.there = true,
		           .selected = status.currentTrack == status.grid[g],
		           .muted = track.muted || track.off,
		           .soloed = track.soloed,
		           .color = {uint8_t(c.r), uint8_t(c.g), uint8_t(c.b)}};
	}
	return keys;
}

std::string popupText(popup_text::State const& popup, size_t characters) {
	if (popup.kind == popup_text::Kind::none) {
		return {};
	}
	std::string text = upper(std::string_view(popup.text.data(), strnlen(popup.text.data(), popup.text.size())));
	std::replace(text.begin(), text.end(), '\n', ' ');
	return text.substr(0, characters);
}

int meterHeight(double db) {
	double const clamped = std::clamp(db, kMeterBottomDb, kMeterTopDb);
	return std::clamp(int(std::floor((clamped - kMeterBottomDb) * 1.5 + 0.5)), 0, kMeterPixels);
}

int faderMarkHeight(int position) {
	constexpr int kKnobTop = 128, kKnobDefault = 102; // the Deluge's 50 and 40
	static std::array<uint8_t, kKnobTop + 1> const heights = [] {
		std::array<uint8_t, kKnobTop + 1> table{}; // position 0: silence, the bottom
		for (int n = 1; n <= kKnobTop; n++) {
			table[size_t(n)] = uint8_t(meterHeight(40 * std::log10(double(n) / kKnobDefault)));
		}
		return table;
	}();
	return heights[size_t(std::clamp(position, 0, kKnobTop))];
}

void render(Page const& page, OledImage oled, Pixels pixels) {
	std::fill(pixels.begin(), pixels.end(), color::black);
	Canvas const s{pixels};
	drawStatusLine(s, page);
	if (!page.message.empty()) {
		s.center(0, 81, W, page.message, 3, color::text);
	}
	for (int i = 0; i < kColumns; i++) {
		if (page.columns[i].shown) {
			drawColumn(s, i, page.columns[i]);
		}
	}
	if (page.dock) {
		drawDock(s, oled);
	}
	else if (!page.popup.empty()) {
		s.fill(0, 44, W, 28, color::white);
		s.fill(2, 46, W - 4, 24, color::black);
		s.center(0, 48, W, page.popup, 3, color::white);
	}
}

void Model::readouts(Input const& input, double now) {
	// The audio load and the output's level, from all the time since they last changed, at most every
	// kReadoutSeconds; CLIP at once.
	busy_ += input.audioSeconds;
	span_ += input.seconds;
	outputWindow_ = std::max(outputWindow_, input.outputPeak);
	bool const clipping = clip_.update(input.outputPeak, now);
	if (!readoutsStarted_ || now - readoutAt_ >= kReadoutSeconds - 1e-6) { // read ticks drift a hair
		if (span_ > 0) {
			int const percent = std::min(999, int(std::lround(100 * busy_ / span_)));
			page_.load = {format("%d%%", percent), load_.update(percent)};
		}
		else if (!readoutsStarted_) {
			page_.load = {"0%", Alert::quiet};
		}
		output_.update(readout::decibels(outputWindow_, readout::kOutputFullScale), now);
		readoutsStarted_ = true;
		readoutAt_ = now;
		busy_ = span_ = 0;
		outputWindow_ = 0;
	}
	double const out = output_.shown().peak;
	page_.output = clipping ? Readout{"CLIP", Alert::alarm}
	                        : Readout{out < -60 ? std::string("-INF") : format("%d", int(std::lround(out))), Alert::quiet};
	page_.underruns = {input.underruns >= 1000 ? std::string("1K+") : format("%llu", (unsigned long long)input.underruns),
	                   underruns_.update(input.underruns, now)};
}

Column Model::column(Input const& input, int i) const {
	engine_status::Status const& status = shown_;
	Column c;
	int const g = firstColumn(input, status) + i;
	if (g >= std::min(status.gridCount, engine_status::kMaxTracks) || status.grid[g] == engine_status::kNotListed) {
		return c;
	}
	int const t = status.grid[g];
	engine_status::Track const& track = status.tracks[t];
	c.shown = true;
	if (track.hasVolume) {
		c.volume = track.volume;
		if (input.pans) {
			c.pan = track.pan;
		}
		c.heading = format("%d", g + 1);
	}
	else {
		c.heading = format("%d %s", g + 1, engine_status::kindName(track.kind));
	}
	c.name = readout::fitName(upper(track.name), kNameCharacters);
	c.color = trackColor(track.hue);
	c.selected = status.currentTrack == t;
	c.muted = track.muted;
	c.soloed = track.soloed;
	c.dimmed = !track.soloed && (track.muted || track.off || status.anySolo);
	c.metered = hasMeter(track.kind);
	if (c.metered) {
		readout::Ballistics::Shown const& m = meters_[size_t(t)].shown();
		c.level = meterHeight(m.level);
		c.hold = meterHeight(m.peak);
		if (m.over) {
			c.over = true;
			c.peak = format("+%d", *m.over);
		}
		else if (m.number && *m.number >= kMeterBottomDb) {
			c.peak = *m.number > 0 ? format("+%d", *m.number) : format("%d", *m.number);
		}
	}
	return c;
}

Page const& Model::update(Input const& input, double now) {
	// Before the engine's first song, STARTING for kNoSongSeconds (the start-up song may still be loading), then NO SONG.
	if (input.engine && !input.status.song && !shown_.song && !songGone_) {
		songGone_ = now;
	}
	bool const loading = input.engine && !input.status.song && !shown_.song && now - *songGone_ < kNoSongSeconds;
	if (!input.engine || loading) {
		Page starting;
		starting.pans = input.pans;
		starting.message = "STARTING";
		starting.load = starting.underruns = starting.output = {"--", Alert::quiet};
		page_ = starting;
		return page_;
	}
	// A song gone for less than kNoSongSeconds is still shown: a song loading doesn't flash NO SONG.
	bool noSong = false;
	if (input.status.song) {
		shown_ = input.status;
		songGone_.reset();
	}
	else {
		if (!songGone_) {
			songGone_ = now;
		}
		if (!shown_.song || now - *songGone_ >= kNoSongSeconds) {
			noSong = true;
			shown_ = input.status;
		}
	}
	page_.pans = input.pans;
	engine_status::Status const& status = shown_;
	// What covers the columns: the dock (tracks 4 and 5), or a banner (every track's peak).
	popup_text::State const& popup = input.popup;
	bool const textless = popup.kind != popup_text::Kind::none && popup.text[0] == '\0';
	page_.dock = textless || input.status.menu;
	page_.popup = page_.dock ? std::string() : popupText(popup, kPopupCharacters);
	std::array<bool, engine_status::kMaxTracks> covered{};
	int const first = firstColumn(input, status);
	for (int i = 0; i < kColumns; i++) {
		int const g = first + i;
		bool const hidden = !page_.popup.empty() || (page_.dock && (i == 3 || i == 4));
		if (hidden && g < std::min(status.gridCount, engine_status::kMaxTracks)
		    && status.grid[g] != engine_status::kNotListed) {
			covered[status.grid[g]] = true;
		}
	}
	for (size_t t = 0; t < meters_.size(); t++) {
		meters_[t].update(readout::decibels(input.peaks[t], readout::kMixFullScale), now, covered[t]);
	}
	readouts(input, now);

	page_.message = noSong ? "NO SONG" : "";
	page_.song.clear();
	page_.play = Play::none;
	page_.bank.clear();
	for (int i = 0; i < kColumns; i++) {
		page_.columns[i] = noSong ? Column{} : column(input, i);
	}
	if (noSong) {
		return page_;
	}
	page_.song = status.songName[0] ? upper(status.songName).substr(0, kSongCharacters) : "UNSAVED SONG";
	page_.play = !status.playing ? Play::stopped : status.recording ? Play::recording : Play::playing;
	page_.position = status.countIn  ? std::string("COUNT")
	                 : status.playing ? format("%d.%d", (int)status.bar, (int)status.beat)
	                                  : std::string("STOP");
	page_.bpm = status.bpm >= 999.95f ? format("%.0f", status.bpm) : format("%.1f", status.bpm);
	page_.external = status.externalClock;
	int const firstNumber = first + 1;
	if (firstNumber > 1 || status.gridCount > kColumns) {
		int const last = std::min(firstNumber + kColumns - 1, status.gridCount);
		page_.bank = firstNumber >= 100 || last <= firstNumber
		                 ? format("%d/%d", firstNumber, (int)status.gridCount)
		                 : format("%d-%d/%d", firstNumber, last, (int)status.gridCount);
	}
	return page_;
}

} // namespace surface::mix
