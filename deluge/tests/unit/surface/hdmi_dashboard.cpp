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

std::array<Tile, kTiles> tilesFor(DashboardReadings const& readings) {
	Readings const& engine = readings.engine;
	engine_status::Status const& status = readings.data.status;
	std::array<Tile, kTiles> tiles{Tile{"BPM", "--", ""},
	                               Tile{"BAR.BEAT", "--", ""},
	                               Tile{"AUDIO LOAD", "--", "OF REAL TIME"},
	                               Tile{"BOARD CPU", format("%.0f%%", engine.boardCpu), "ALL CORES"},
	                               Tile{"UNDERRUNS", "--", "SINCE START"},
	                               Tile{"OUTPUT", "--", "DBFS PEAK"}};
	if (!engine.engineRunning) {
		return tiles;
	}
	if (readings.published > 0 && status.song) {
		tiles[0].value = format(status.bpm < 999.95F ? "%.1f" : "%.0f", double(status.bpm));
		tiles[0].note = status.externalClock ? "EXT CLOCK" : "INT CLOCK";
		if (status.playing && !status.countIn) {
			tiles[1].value = format("%d.%d", int(status.bar), int(status.beat));
		}
		tiles[1].note = !status.playing    ? "STOPPED"
		                : status.countIn   ? "COUNT IN"
		                : status.recording ? "RECORDING"
		                                   : "PLAYING";
	}
	tiles[2].value = format("%.0f%%", engine.audioLoad);
	tiles[4].value = format("%llu", (unsigned long long)engine.underruns);
	tiles[4].alert = engine.underruns > 0;
	if (engine.outputPeak <= 0) {
		tiles[5].value = "-INF";
	}
	else {
		int const db = int(std::lround(20 * std::log10(engine.outputPeak / 2147483647.0)));
		tiles[5].value = format("%d", db);
		tiles[5].alert = engine.outputPeak >= kClippedPeak;
	}
	return tiles;
}

Heading headingFor(DashboardReadings const& readings) {
	if (!readings.engine.engineRunning) {
		return {"ENGINE NOT RUNNING", ""};
	}
	engine_status::Status const& status = readings.data.status;
	if (readings.published == 0) {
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
	int y = area.y + 3 * u;
	// The song's name at most three fifths of the width, the track's the rest.
	int const inner = area.width - 2 * margin;
	int const songWidth = inner * 3 / 5;
	song_ = {.rect = {area.x + margin, y, songWidth, 21 * u}, .scale = 3 * u};
	track_ = {.rect = {area.x + margin + songWidth + margin, y, inner - songWidth - margin, 21 * u},
	          .scale = 2 * u,
	          .right = true};
	y += 24 * u;
	int const tileWidth = area.width / kTiles;
	int const valueScale = std::max(1, (tileWidth - 8 * u) / (5 * kCellWidth)); // "120.0" nearly fills a tile
	for (int i = 0; i < kTiles; i++) {
		int const x = area.x + i * tileWidth + margin;
		int const width = tileWidth - margin;
		int line = y + 4 * u;
		tiles_[i][0] = {.rect = {x, line, width, 7 * u}, .scale = u};
		line += 10 * u;
		tiles_[i][1] = {.rect = {x, line, width, 7 * valueScale}, .scale = valueScale};
		line += 7 * valueScale + 3 * u;
		tiles_[i][2] = {.rect = {x, line, width, 7 * u}, .scale = u};
	}
	y = tiles_[0][2].rect.y + 7 * u + 4 * u;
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
	canvas.fill(line.rect, 0);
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
		for (int row = 0; row < barHeight_; row++) {
			canvas.fill({x, barTop_ + barHeight_ - 1 - row, column - gap, 1}, meterPixel(row, meter.height));
		}
	}
}

// The color of a meter's row this far up, when it stands this high: lit, over full scale, or empty, with the scale's
// lines cut through it.
uint32_t Dashboard::meterPixel(int y, int height) const {
	for (int const db : kGridDb) {
		int const line = dbHeight(db, barHeight_);
		if (y >= line && y < line + std::max(1, unit_ / 2)) {
			return 0;
		}
	}
	if (y >= height) {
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

std::vector<Rect> Dashboard::draw(DashboardReadings const& readings, std::span<uint32_t> pixels, int stride) {
	std::vector<Rect> changed;
	Canvas const canvas{pixels, stride};
	if (area_.height <= 0 || pixels.size() < size_t(area_.y + area_.height) * stride) {
		return changed;
	}
	if (!drawn_) {
		drawn_ = true;
		Rect const line{area_.x, tiles_[0][0].rect.y - 4 * unit_, area_.width, std::max(1, unit_ / 2)};
		canvas.fill(line, kLineColor);
		changed.push_back(line);
	}
	Heading const heading = headingFor(readings);
	drawLine(song_, heading.song, kTextColor, canvas, changed);
	drawLine(track_, heading.track, kTextColor, canvas, changed);
	auto const tiles = tilesFor(readings);
	for (int i = 0; i < kTiles; i++) {
		drawLine(tiles_[i][0], tiles[i].label, kTextColor, canvas, changed);
		drawLine(tiles_[i][1], tiles[i].value, tiles[i].alert ? kAlertColor : kTextColor, canvas, changed);
		drawLine(tiles_[i][2], tiles[i].note, kTextColor, canvas, changed);
	}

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
	if (names != names_) {
		Plan const plan = planFor(names);
		if (plan != plan_) {
			layOutMeters(plan, names, canvas);
			plan_ = plan;
			changed.push_back(meterArea_);
			changes = &covered;
		}
		for (size_t i = 0; i < names.size(); i++) {
			std::string text = plan.numbers ? std::to_string(i + 1) : shortened(names[i], plan.letters);
			drawLine(meters_[i].name, std::move(text), kTextColor, canvas, *changes);
		}
		names_ = std::move(names);
	}
	if (readings.published != published_) {
		published_ = readings.published;
		double const fall = kFallDbPerPublish / kMeterDbs * barHeight_;
		for (int i = 0; i < tracks; i++) {
			Meter& meter = meters_[size_t(i)];
			meter.level = std::max({double(meterHeight(readings.data.peaks[i], barHeight_)), meter.level - fall, 0.0});
			drawMeter(meter, int(std::lround(meter.level)), canvas, *changes);
		}
	}
	return changed;
}

} // namespace surface::hdmi
