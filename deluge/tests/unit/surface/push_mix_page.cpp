#include "push_mix_page.h"
#include "font5x7.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace surface::mix {
namespace {
using push_page::Canvas;
using push_page::upper;
constexpr int W = kDisplayWidth;
constexpr int kMeterTop = 54;
constexpr int kMeterBottom = kMeterTop + kMeterPixels; ///< One past the meter's lowest row
constexpr size_t kNameCharacters = 9;
constexpr size_t kPopupCharacters = 52;

std::string format(char const* pattern, auto... values) {
	char text[48];
	std::snprintf(text, sizeof text, pattern, values...);
	return text;
}

using push_page::drawKey;

void drawStatusLine(Canvas const& s, Page const& p) {
	using command_path::Param;
	drawKey(s, 0, "VOLUME", p.turns == Param::volume);
	drawKey(s, 1, "PAN", p.turns == Param::pan);
	// The sends to HAZE (docs/ux/push-haze.md section 4): 16 px narrower, clear of the audio load's box
	bool const sends = p.turns == Param::haze;
	sends ? s.fill(242, 0, 100, 20, color::white) : s.frame(242, 0, 100, 20, color::dim);
	s.center(242, 3, 100, "HAZE", 2, sends ? color::black : color::white);
	if (p.sends != Page::Sends::notRecorded) {
		push_page::drawStrip(s, p);
		return;
	}
	push_page::Strip strip = p;
	strip.bank.clear();
	push_page::drawStrip(s, strip);
	s.right(956, 3, "NO AUTO", 2, color::amber);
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

/// dimSend: no send turns now.
void drawColumn(Canvas const& s, int i, Column const& c, bool dimSend) {
	int const x = i * kColumnWidth;
	uint16_t const shown = c.dimmed ? dimmed(c.color) : c.color;
	// The name key shows the selection. From track 100 on the number is small beside a pan, whose letter would touch it, and
	// beside a send's OFF
	bool const small = (c.pan || c.send) && c.heading.size() > 2;
	s.text(x + 10, small ? 32 : 25, c.heading, small ? 1 : 2, color::dim);
	uint16_t const ink = c.dimmed ? color::dim : color::white;
	if (c.pan) {
		int const shownPan = engine_status::panForDisplay(*c.pan);
		s.right(x + 75, 25, shownPan == 0 ? "C" : format("%c%d", shownPan < 0 ? 'L' : 'R', std::abs(shownPan)), 2, ink);
		drawPanBar(s, x + 80, *c.pan, ink);
	}
	else if (c.send) {
		s.right(x + 75, 25, sendText(*c.send), 2, *c.send == 0 || dimSend ? color::dim : ink);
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
	push_page::drawNameKey(s, i, c);
}

bool hasMeter(engine_status::Kind kind) {
	return kind == engine_status::Kind::synth || kind == engine_status::Kind::kit || kind == engine_status::Kind::audio;
}

/// The window's first grid column.
int firstColumn(Input const& input, engine_status::Status const& status) {
	return std::max(0, status.gridScroll + input.window);
}

} // namespace

void drawNotPerStep(Canvas const& s) {
	s.fill(6 * kColumnWidth, 0, 2 * kColumnWidth, 20, color::black);
	s.fill(722, 0, 236, 20, color::white);
	s.center(722, 3, 236, "NOT PER STEP", 2, color::black);
}

std::string sendText(int send) {
	return send == 0 ? "OFF" : std::to_string(std::max(1, int(engine_status::volumeForDisplay(send))));
}

bool silenced(engine_status::Track const& track, engine_status::Status const& status) {
	return !track.soloed && (track.muted || track.off || status.anySolo);
}

namespace {
TrackKey keyOf(engine_status::Status const& status, int index) {
	engine_status::Track const& track = status.tracks[index];
	push_page::Rgb const c = push_page::rgbOf(trackColor(track.hue));
	return {.there = true,
	        .selected = status.currentTrack == index,
	        .muted = track.muted || track.off,
	        .soloed = track.soloed,
	        .color = {uint8_t(c.r), uint8_t(c.g), uint8_t(c.b)}};
}
} // namespace

TrackKeys trackKeys(engine_status::Status const& status) {
	TrackKeys keys{};
	for (size_t i = 0; status.song && i < keys.size(); i++) {
		int const g = std::max(0, status.gridScroll) + int(i);
		if (g >= std::min(status.gridCount, engine_status::kMaxTracks) || status.grid[g] == engine_status::kNotListed) {
			continue;
		}
		keys[i] = keyOf(status, status.grid[g]);
	}
	return keys;
}

TrackKey selectedKey(engine_status::Status const& status) {
	if (!status.song || status.currentTrack < 0
	    || status.currentTrack >= std::min(status.trackCount, engine_status::kMaxTracks)) {
		return {};
	}
	return keyOf(status, status.currentTrack);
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
		push_page::drawMessage(s, page.message);
	}
	for (int i = 0; i < kColumns; i++) {
		if (page.columns[i].shown) {
			drawColumn(s, i, page.columns[i], page.sends == Page::Sends::notPerStep);
		}
	}
	push_page::drawOver(s, page.dock, page.popup, oled);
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
		if (input.turns == command_path::Param::pan) {
			c.pan = track.pan;
		}
		else if (input.turns == command_path::Param::haze) {
			c.send = status.haze.trackSends[t];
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
	c.dimmed = silenced(track, status);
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
		starting.turns = input.turns;
		starting.message = kStarting;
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
	page_.turns = input.turns;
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
	bool const sends = !noSong && input.turns == command_path::Param::haze;
	page_.sends = sends && status.haze.stepHeld     ? Page::Sends::notPerStep
	              : sends && status.device.recordOn ? Page::Sends::notRecorded
	                                                : Page::Sends::plain;
	page_.play = Play::none;
	page_.bank.clear();
	for (int i = 0; i < kColumns; i++) {
		page_.columns[i] = noSong ? Column{} : column(input, i);
	}
	if (noSong) {
		return page_;
	}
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
