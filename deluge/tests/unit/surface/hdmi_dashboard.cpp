#include "hdmi_dashboard.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace surface::hdmi {
namespace {
constexpr int kMirrorBorder = 2;         ///< The kiosk draws it just outside the mirror
constexpr int kUnitsWide = 480;          ///< The dashboard is laid out in units of a 480th of the screen's width
constexpr int kLeastUnitsHigh = 120;     ///< Less height than this and there is no dashboard
constexpr double kFallDbPerPublish = 2;  ///< Ten publishes a second: 20 dB a second
constexpr int kGridDb[] = {0, -12, -24, -36};
constexpr int32_t kClippedPeak = 2145336164; ///< 0.999 of full scale
constexpr double kMeterDbs = kMeterTopDb - kMeterBottomDb;

std::string upper(std::string_view text) {
	std::string out(text);
	std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::toupper(c)); });
	return out;
}

template <typename... Args>
std::string format(char const* text, Args... args) {
	char out[48];
	std::snprintf(out, sizeof out, text, args...);
	return out;
}

int textWidth(size_t characters, int scale) {
	return characters == 0 ? 0 : (int(characters) * kCellWidth - 1) * scale; // the last cell's gap isn't text
}

int dbHeight(double db, int pixels) {
	return int(std::lround(std::clamp((db - kMeterBottomDb) / kMeterDbs, 0.0, 1.0) * pixels));
}

/// A track's name in this many characters: cut, but keeping a number at its end, which is often all that tells two
/// tracks apart ("SYNTH 12" in 6 is "SYNT12").
std::string shortened(std::string const& name, size_t characters) {
	if (name.size() <= characters) {
		return name;
	}
	size_t digits = 0;
	while (digits < name.size() && std::isdigit(static_cast<unsigned char>(name[name.size() - 1 - digits]))) {
		digits++;
	}
	if (digits >= characters) {
		digits = 0;
	}
	return name.substr(0, characters - digits) + name.substr(name.size() - digits);
}

/// Whether any of a name shows in the kiosk's font.
bool drawable(std::string const& name) {
	return std::any_of(name.begin(), name.end(), hasGlyph);
}
} // namespace

Faults FaultWatch::update(Readings const& engine, double now) {
	if (!engine.engineRunning) {
		over_.reset(); // no output; the underruns' count shows whether the next engine is another run
		return {};
	}
	if (underruns_ && engine.underruns > *underruns_) {
		rose_ = now;
	}
	else if (underruns_ && engine.underruns < *underruns_) {
		rose_.reset();
	}
	underruns_ = engine.underruns;
	if (engine.outputPeak >= kClippedPeak) {
		over_ = now;
	}
	return {.underrun = rose_ && now - *rose_ < kUnderrunHoldSeconds, .clip = over_ && now - *over_ < kClipHoldSeconds};
}

bool MirrorWatch::wants(bool engineRunning, uint64_t frames) const {
	return engineRunning && frames > 0 && shown_ != frames;
}

void MirrorWatch::shown(uint64_t frames) {
	shown_ = frames;
}

bool MirrorWatch::clears(bool engineRunning) {
	if (engineRunning || !shown_) {
		return false;
	}
	shown_.reset();
	return true;
}

Page pageFor(int screenWidth, int screenHeight) {
	Page page{.mirror = layoutFor(screenWidth, screenHeight), .dashboard = {}};
	int const unit = std::max(1, screenWidth / kUnitsWide);
	int const mirrorTop = kMirrorBorder;
	int const top = mirrorTop + kFrameHeight * page.mirror.scale + kMirrorBorder;
	if (screenWidth < kFrameWidth || screenHeight - top < kLeastUnitsHigh * unit) {
		return page;
	}
	page.mirror.frame.y = mirrorTop;
	page.mirror.frame.height = kFrameHeight * page.mirror.scale;
	page.mirror.frameTop = 0;
	page.mirror.status = {0, top, screenWidth, 0};
	page.dashboard = {0, top, screenWidth, screenHeight - top};
	return page;
}

std::array<Tile, kTiles> tilesFor(DashboardReadings const& readings, Faults faults) {
	Readings const& engine = readings.engine;
	engine_status::Status const& status = readings.data.status;
	std::string const cpu = format("CPU %.0f%%", engine.boardCpu);
	if (!engine.engineRunning) {
		return {Tile{}, Tile{}, Tile{"", "", cpu}, Tile{}, Tile{}};
	}
	std::array<Tile, kTiles> tiles{Tile{"BAR.BEAT", "--", ""},
	                               Tile{"BPM", "--", ""},
	                               Tile{"", format("LOAD %.0f%%", engine.audioLoad), cpu},
	                               Tile{"UNDERRUNS", std::to_string(engine.underruns), "SINCE START"},
	                               Tile{"OUTPUT", "-INF", "DBFS PEAK"}};
	if (readings.published > 0 && status.song) {
		if (status.playing && status.recording) {
			tiles[0].label += " - RECORDING";
		}
		tiles[0].value = !status.playing  ? "STOPPED"
		                 : status.countIn ? "COUNT"
		                                  : format("%d.%d", int(status.bar), int(status.beat));
		tiles[1].value = format(status.bpm < 999.95F ? "%.1f" : "%.0f", double(status.bpm));
		tiles[1].note = status.externalClock ? "EXT CLOCK" : "INT CLOCK";
	}
	if (faults.underrun) {
		tiles[3].look = Look::fault;
	}
	else if (engine.underruns > 0) {
		tiles[3].look = Look::alert;
	}
	if (faults.clip) {
		tiles[4].value = "CLIP";
		tiles[4].look = Look::fault;
	}
	else if (engine.outputPeak > 0) {
		tiles[4].value = format("%d", int(std::lround(20 * std::log10(engine.outputPeak / 2147483647.0))));
	}
	return tiles;
}

Heading headingFor(DashboardReadings const& readings) {
	engine_status::Status const& status = readings.data.status;
	if (!readings.engine.engineRunning || readings.published == 0) {
		return {};
	}
	if (!status.song) {
		return {"NO SONG", ""};
	}
	std::string song = status.songName[0] ? upper(status.songName) : "UNSAVED SONG";
	if (!drawable(song)) {
		song = "SONG";
	}
	std::string const kind = engine_status::kindName(status.current.kind);
	std::string const name = upper(status.current.name);
	if (!drawable(name)) {
		return {song, kind};
	}
	return {song, name.starts_with(kind) ? name : kind + " " + name};
}

int meterHeight(int32_t peak, int pixels) {
	return peak <= 0 ? 0 : dbHeight(20 * std::log10(double(peak) / kMixFullScale), pixels);
}

Dashboard::Dashboard(Rect area) : area_(area), unit_(std::max(1, area.width / kUnitsWide)) {
	int const u = unit_;
	int const margin = 4 * u;
	heading_ = {area.x, area.y, area.width, 27 * u};
	// The song's name at most three fifths of the width, the track's the rest.
	int const inner = area.width - 2 * margin;
	int const songWidth = inner * 3 / 5;
	int y = area.y + 3 * u;
	song_ = {.rect = {area.x + margin, y, songWidth, 21 * u}, .scale = 3 * u};
	track_ = {.rect = {area.x + margin + songWidth + margin, y, inner - songWidth - margin, 21 * u},
	          .scale = 2 * u,
	          .right = true};
	message_ = {.rect = {area.x + margin, area.y + u, inner, 25 * u}, .scale = u * 13 / 4};
	y += 24 * u; // a line across, then the tiles: a label, a value and a note each
	int const column = area.width / (kTiles + 1);
	int const value = u * 9 / 4;
	int const label = y + 4 * u;
	int const middle = label + 10 * u;
	int const note = middle + 7 * value + 3 * u;
	int const bottom = note + 7 * u;
	for (int i = 0; i < kTiles; i++) {
		int const left = area.x + (i == 0 ? 0 : i + 1) * column; // the first takes two columns
		int const tile = i == 0 ? 2 * column : column;
		int const x = left + margin;
		int const width = tile - 2 * margin;
		tiles_[i].box = {left + u, y + 2 * u, tile - 2 * u, bottom + 2 * u - (y + 2 * u)};
		tiles_[i].lines = {Line{.rect = {x, label, width, 7 * u}, .scale = u},
		                   Line{.rect = {x, middle, width, 7 * value}, .scale = i == 1 ? u * 7 / 4 : value},
		                   Line{.rect = {x, note, width, 7 * u}, .scale = u}};
	}
	// The play position fills its tile under the label, and the two loads share theirs.
	tiles_[0].lines[1].rect.height = bottom - middle;
	tiles_[0].lines[1].scale = u * 7 / 2;
	tiles_[0].lines[2].rect.height = 0;
	int const half = (bottom - label) / 2;
	tiles_[2].lines[0].rect.height = 0;
	for (int i : {1, 2}) {
		Rect& rect = tiles_[2].lines[size_t(i)].rect;
		rect = {rect.x, label + (i - 1) * half, rect.width, half};
		tiles_[2].lines[size_t(i)].scale = u * 5 / 4;
	}
	y = bottom + 4 * u;
	meterArea_ = {area.x, y, area.width, area.y + area.height - y};
	barTop_ = y + 4 * u;
	barHeight_ = std::max(0, area.y + area.height - 13 * u - barTop_);
}

void Dashboard::Canvas::fill(Rect r, uint32_t color) const {
	for (int y = r.y; y < r.y + r.height; y++) {
		std::fill_n(&pixels[size_t(y) * stride + r.x], r.width, color);
	}
}

void Dashboard::drawLine(Line& line, std::string text, uint32_t color, Canvas const& canvas,
                         std::vector<Rect>& changed) {
	if (text == line.shown && (color == line.color || text.empty())) {
		return;
	}
	canvas.fill(line.rect, line.background);
	// Shrunk to fit, at the same middle; cut if it doesn't fit even at the dashboard's smallest size.
	int scale = line.scale;
	int const least = std::min(line.scale, unit_);
	while (scale > least && textWidth(text.size(), scale) > line.rect.width) {
		scale--;
	}
	size_t const room = size_t(line.rect.width / scale + 1) / kCellWidth;
	std::string const fits = shortened(text, room);
	int const spare = line.rect.width - textWidth(fits.size(), scale);
	int const x = line.rect.x + (line.right ? spare : line.center ? spare / 2 : 0);
	drawText(fits, scale, color, canvas.pixels, canvas.stride, x, line.rect.y + (line.rect.height - 7 * scale) / 2);
	line.shown = std::move(text);
	line.color = color;
	changed.push_back(line.rect);
}

int Dashboard::columnWidth(int tracks) const {
	return std::min((area_.width - 24 * unit_) / tracks, 72 * unit_);
}

Dashboard::Plan Dashboard::planFor(std::vector<std::string> const& names) const {
	int const u = unit_;
	Plan plan{.tracks = int(names.size()), .scale = u, .letters = 0, .numbers = false};
	if (names.empty()) {
		return plan;
	}
	int const column = columnWidth(plan.tracks);
	int const room = column - std::min(column / 8, 3 * u); // a gap between names that fill theirs
	// Names at the largest size that fits them all, or cut at the smallest; numbers if even 4 letters don't fit.
	size_t longest = 1;
	for (auto const& name : names) {
		longest = std::max(longest, name.size());
	}
	int const least = std::max(1, u * 3 / 4);
	while (plan.scale > least && textWidth(longest, plan.scale) > room) {
		plan.scale--;
	}
	plan.letters = size_t(room / plan.scale + 1) / kCellWidth;
	plan.numbers = plan.letters < 4;
	if (plan.numbers) {
		plan.letters = plan.tracks > 9 ? 2 : 1;
		for (plan.scale = u; plan.scale > 1 && textWidth(plan.letters, plan.scale) > room;) {
			plan.scale--;
		}
	}
	return plan;
}

void Dashboard::layOutMeters(Plan const& plan, std::vector<std::string> const& names, Canvas const& canvas) {
	int const u = unit_;
	std::vector<Meter> before = std::move(meters_);
	meters_.assign(size_t(plan.tracks), {});
	canvas.fill(meterArea_, 0);
	if (plan.tracks == 0) {
		return;
	}
	int const thin = std::max(1, u / 2);
	canvas.fill({area_.x, meterArea_.y, area_.width, thin}, kLineColor);
	// The scale: dB labels at the left, lines through every meter (meterPixel()).
	int const left = 20 * u;
	int const labelScale = std::max(1, u * 3 / 4);
	for (int const db : kGridDb) {
		std::string const label = std::to_string(db);
		int const y = barTop_ + barHeight_ - dbHeight(db, barHeight_);
		drawText(label, labelScale, kTextColor, canvas.pixels, canvas.stride,
		         area_.x + left - 3 * u - textWidth(label.size(), labelScale), y - 7 * labelScale / 2);
		canvas.fill({area_.x + left, y - thin, area_.width - left - 4 * u, thin}, kLineColor);
	}
	int const column = columnWidth(plan.tracks);
	int const gap = std::max(1, std::min(column / 4, 4 * u));
	std::vector<bool> taken(before.size());
	for (size_t i = 0; i < meters_.size(); i++) {
		Meter& meter = meters_[i];
		int const x = area_.x + left + int(i) * column;
		meter.bar = {x, barTop_, column - gap, barHeight_};
		meter.name = {.rect = {x, barTop_ + barHeight_ + 3 * u, column - 1, 7 * u}, .scale = plan.scale};
		for (size_t old = 0; old < before.size(); old++) {
			if (!taken[old] && names_[old] == names[i]) {
				taken[old] = true;
				meter.level = before[old].level;
				meter.height = before[old].height;
				break;
			}
		}
	}
}

void Dashboard::drawColumn(Meter const& meter, Canvas const& canvas) const {
	if (meter.label.empty()) {
		for (int row = 0; row < barHeight_; row++) {
			Rect const line{meter.bar.x, barTop_ + barHeight_ - 1 - row, meter.bar.width, 1};
			canvas.fill(line, meterPixel(row, meter.height));
		}
		return;
	}
	canvas.fill(meter.bar, 0);
	if (textWidth(meter.label.size(), plan_.scale) <= meter.bar.width) {
		drawText(meter.label, plan_.scale, kTextColor, canvas.pixels, canvas.stride, meter.bar.x,
		         barTop_ + barHeight_ - 2 * unit_ - 7 * plan_.scale);
	}
}

// The color of a meter's row this far up, when it stands this high: lit, over full scale, or empty, with the scale's
// lines cut through it. Its foot is always lit, so a silent track's shows.
uint32_t Dashboard::meterPixel(int y, int height) const {
	for (int const db : kGridDb) {
		int const line = dbHeight(db, barHeight_);
		if (y >= line && y < line + std::max(1, unit_ / 2)) {
			return 0;
		}
	}
	if (y >= std::max(height, unit_)) {
		return kLineColor;
	}
	return y >= dbHeight(0, barHeight_) ? kAlertColor : kTextColor;
}

void Dashboard::drawMeter(Meter& meter, int height, Canvas const& canvas, std::vector<Rect>& changed) {
	if (height == meter.height) {
		return;
	}
	auto const [low, high] = std::minmax(height, meter.height);
	for (int row = low; row < high; row++) {
		canvas.fill({meter.bar.x, barTop_ + barHeight_ - 1 - row, meter.bar.width, 1}, meterPixel(row, height));
	}
	changed.push_back({meter.bar.x, barTop_ + barHeight_ - high, meter.bar.width, high - low});
	meter.height = height;
}

void Dashboard::drawHeading(DashboardReadings const& readings, Engine engine, Canvas const& canvas,
                            std::vector<Rect>& changed) {
	std::vector<Rect> covered; // by the whole heading
	std::vector<Rect>* changes = &changed;
	if (engine != engine_) {
		engine_ = engine;
		uint32_t const background = engine == Engine::off ? kAlertColor : 0;
		canvas.fill(heading_, background);
		changed.push_back(heading_);
		changes = &covered;
		message_.background = background;
		for (Line* line : {&song_, &track_, &message_}) {
			line->shown.clear();
		}
	}
	if (engine == Engine::running) {
		Heading const heading = headingFor(readings);
		drawLine(song_, heading.song, kTextColor, canvas, *changes);
		drawLine(track_, heading.track, kTextColor, canvas, *changes);
	}
	else if (engine == Engine::starting) {
		drawLine(message_, "ENGINE STARTING", kTextColor, canvas, *changes);
	}
	else {
		drawLine(message_, "ENGINE NOT RUNNING", 0, canvas, *changes);
	}
}

void Dashboard::drawTile(TileBox& place, Tile const& tile, Canvas const& canvas, std::vector<Rect>& changed) {
	std::vector<Rect> covered; // by the whole tile
	std::vector<Rect>* changes = &changed;
	bool const filled = tile.look == Look::fault;
	if (filled != place.filled) {
		place.filled = filled;
		uint32_t const background = filled ? kAlertColor : 0;
		canvas.fill(place.box, background);
		changed.push_back(place.box);
		changes = &covered;
		for (Line& line : place.lines) {
			line.shown.clear();
			line.background = background;
		}
	}
	uint32_t const color = filled ? 0 : kTextColor;
	drawLine(place.lines[0], tile.label, color, canvas, *changes);
	drawLine(place.lines[1], tile.value, tile.look == Look::alert ? kAlertColor : color, canvas, *changes);
	drawLine(place.lines[2], tile.note, color, canvas, *changes);
}

void Dashboard::drawMeters(DashboardReadings const& readings, Canvas const& canvas, std::vector<Rect>& changed) {
	engine_status::Status const& status = readings.data.status;
	int const tracks = readings.engine.engineRunning && readings.published > 0
	                       ? std::clamp(int(status.trackCount), 0, int(engine_status::kMaxTracks))
	                       : 0;
	std::vector<std::string> names;
	for (int i = 0; i < tracks; i++) {
		std::string name = upper(status.tracks[i].name);
		names.push_back(drawable(name) ? std::move(name) : std::to_string(i + 1));
	}
	// Laid out again, the meters are one changed part; what is drawn in it below is covered by that.
	std::vector<Rect> covered;
	std::vector<Rect>* changes = &changed;
	bool laidOut = false;
	if (names != names_) {
		Plan const plan = planFor(names);
		if (plan != plan_) {
			layOutMeters(plan, names, canvas);
			plan_ = plan;
			laidOut = true;
			changed.push_back(meterArea_);
			changes = &covered;
		}
		for (size_t i = 0; i < names.size(); i++) {
			std::string text = plan.numbers ? std::to_string(i + 1) : shortened(names[i], plan.letters);
			drawLine(meters_[i].name, std::move(text), kTextColor, canvas, *changes);
		}
		names_ = std::move(names);
	}
	bool const moved = readings.published != published_;
	published_ = readings.published;
	double const fall = kFallDbPerPublish / kMeterDbs * barHeight_;
	for (int i = 0; i < tracks; i++) {
		Meter& meter = meters_[size_t(i)];
		engine_status::Kind const kind = status.tracks[i].kind;
		bool const silent = kind == engine_status::Kind::midi || kind == engine_status::Kind::cv;
		std::string label = silent ? engine_status::kindName(kind) : "";
		if (laidOut || label != meter.label) {
			if (silent) {
				meter.level = meter.height = 0;
			}
			meter.label = std::move(label);
			drawColumn(meter, canvas);
			changes->push_back(meter.bar);
		}
		if (moved && !silent) {
			meter.level = std::max({double(meterHeight(readings.data.peaks[i], barHeight_)), meter.level - fall, 0.0});
			drawMeter(meter, int(std::lround(meter.level)), canvas, *changes);
		}
	}
}

std::vector<Rect> Dashboard::draw(DashboardReadings const& readings, double now, std::span<uint32_t> pixels,
                                  int stride) {
	std::vector<Rect> changed;
	Canvas const canvas{pixels, stride};
	if (area_.height <= 0 || pixels.size() < size_t(area_.y + area_.height) * stride) {
		return changed;
	}
	if (!drawn_) {
		drawn_ = true;
		Rect const line{area_.x, heading_.y + heading_.height, area_.width, std::max(1, unit_ / 2)};
		canvas.fill(line, kLineColor);
		changed.push_back(line);
	}
	Engine engine = Engine::running;
	if (readings.engine.engineRunning) {
		goneSince_.reset();
	}
	else {
		goneSince_ = goneSince_.value_or(now);
		engine = now - *goneSince_ < kStartingSeconds ? Engine::starting : Engine::off;
	}
	drawHeading(readings, engine, canvas, changed);
	auto const tiles = tilesFor(readings, faults_.update(readings.engine, now));
	for (size_t i = 0; i < tiles.size(); i++) {
		drawTile(tiles_[i], tiles[i], canvas, changed);
	}
	drawMeters(readings, canvas, changed);
	return changed;
}

} // namespace surface::hdmi
