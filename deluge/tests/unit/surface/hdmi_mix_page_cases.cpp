#include "hdmi_mix_page_cases.h"
#include "font5x7.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <optional>

namespace surface::hdmi::mixpage::cases {
namespace {
namespace es = engine_status;

// --- The reference's tracks (hdmi_mix_page.py: ROWS, MORE, tracks()) ---
struct Track {
	int number = 0;
	std::string name;
	es::Kind kind = es::Kind::synth;
	int hue = 0;
	std::optional<double> db, hold;
	std::optional<int> volume; ///< The volume knob's position, 0 to 128
	bool selected = false, solo = false, mute = false, off = false, over = false;
};

struct Row {
	char const* name;
	es::Kind kind;
	int hue;
	std::optional<double> db, hold;
};
std::vector<Row> const kRows = {
    {"TR-808", es::Kind::kit, 0, -4.2, -3},          {"SUB BASS", es::Kind::synth, 14, -11, -9},
    {"SYNTH 12", es::Kind::synth, 32, -21, -18},     {"RHODES MK2 STAGE", es::Kind::synth, 64, -15, -15},
    {"WARM PAD", es::Kind::synth, 92, -24, -23},     {"MIDI 3", es::Kind::midi, 128, std::nullopt, std::nullopt},
    {"LEAD VOX", es::Kind::audio, 150, -14, -8},     {"CV 1", es::Kind::cv, 172, std::nullopt, std::nullopt},
};
char const* const kMore[] = {"HATS",  "CLAP",  "PERC LOOP", "ARP",    "STRINGS", "BRASS",   "FX RISER", "NOISE",
                             "BELL",  "PLUCK", "ORGAN",     "CHOIR",  "GTR DI",  "BASS DI", "ROOM MIC", "SUB 2"};

/// The volume of each of kRows (VOLUMES); -1: MIDI and CV have none
constexpr int kVolumes[] = {102, 96, 102, 87, 72, -1, 92, -1};

std::vector<Track> tracks(int n) {
	std::vector<Track> out;
	for (int i = 0; i < n; i++) {
		Track t;
		t.number = i + 1;
		if (i < int(kRows.size())) {
			Row const& r = kRows[size_t(i)];
			t.name = r.name;
			t.kind = r.kind;
			t.hue = r.hue;
			t.db = r.db;
			t.hold = r.hold;
			if (kVolumes[i] >= 0) {
				t.volume = kVolumes[i];
			}
		}
		else {
			t.name = kMore[(i - 8) % 16];
			if (i >= 24) {
				t.name += " " + std::to_string(i / 16);
			}
			es::Kind const kinds[5] = {es::Kind::synth, es::Kind::kit, es::Kind::audio, es::Kind::synth, es::Kind::midi};
			t.kind = kinds[i % 5];
			t.hue = (i * 37) % 192;
			if (t.kind != es::Kind::midi) {
				t.db = -6 - (i * 7) % 30;
				t.hold = *t.db + 2;
				t.volume = (i * 29) % 129;
			}
		}
		out.push_back(t);
	}
	return out;
}

constexpr char const* kBuild = "1a2b3c4d"; // hdmi_mix_page.py's BUILD

enum class State : uint8_t { playing, recording, stopped, noSong };
enum class Engine : uint8_t { running, starting, off };

// --- A case's numbers (the reference's BASE and case()) ---
struct Numbers {
	std::string song = "NIGHT BUS";
	std::string load = "5%";
	Alert loadAlert = Alert::quiet;
	std::string underruns = "0";
	Alert underrunAlert = Alert::quiet;
	std::string out = "-12";
	Alert outAlert = Alert::quiet;
	State state = State::playing;
	std::string position = "12.3";
	std::string bpm = "100.0";
	std::string cpu = "19%";
	bool external = false, arranger = false, menu = false;
	std::string popup;
	Engine engine = Engine::running;
	bool start = false; ///< The start screen, for the reference's build
	int trackCount = -1; ///< -1: as many as the tracks
	std::vector<Track> tracks;
};

Numbers numbersOf(std::string_view name, int n, int select, int trackCount) {
	Numbers c;
	auto make = [&](int count, int selected, std::function<void(std::vector<Track>&)> changes = {}) {
		c.tracks = tracks(n >= 0 ? n : count);
		int const s = select >= 0 ? select : selected;
		if (s >= 0 && s < int(c.tracks.size())) {
			c.tracks[size_t(s)].selected = true;
		}
		if (changes) {
			changes(c.tracks);
		}
	};
	auto silent = [](Track& t) { t.db = t.hold = std::nullopt; };
	if (name == "normal" || name == "needs-data") {
		make(8, 2);
	}
	else if (name == "few-tracks") {
		make(3, 2);
	}
	else if (name == "one-track") {
		make(1, 0);
	}
	else if (name == "four-tracks") {
		make(4, 1);
	}
	else if (name == "two-tracks") { // the first live grab (song HEADLESS): two synths with default names
		make(2, 1, [](auto& ts) {
			auto synth = [](Track& t, char const* name, double hold) {
				t.name = name;
				t.kind = es::Kind::synth;
				t.hue = 0;
				t.db = -16;
				t.hold = hold;
			};
			synth(ts[0], "SYNTH 1", -15);
			synth(ts[1], "SYNTH 0", -13);
		});
		c.song = "HEADLESS";
		c.position = "1070.1";
		c.bpm = "100.0";
		c.load = "8%";
		c.cpu = "43%";
		c.out = "-11";
	}
	else if (name == "tracks-16") {
		make(16, 10, [&](auto& ts) {
			ts[9].off = true;
			silent(ts[9]);
		});
		c.load = "74%";
		c.loadAlert = Alert::warning;
	}
	else if (name == "tracks-32") {
		make(32, 12, [](auto& ts) {
			ts[3].over = true;
			ts[3].db = 1.2;
			ts[3].hold = 2;
		});
	}
	else if (name == "tracks-48") {
		make(48, 30);
		c.trackCount = 50;
	}
	else if (name == "solo-mute-arranger") {
		make(8, 3, [&](auto& ts) {
			ts[1].solo = true;
			ts[3].mute = true;
			silent(ts[3]);
			silent(ts[0]);
			silent(ts[2]);
			silent(ts[4]);
			ts[6].mute = ts[6].solo = true;
		});
		c.arranger = true;
	}
	else if (name == "clips-off-session") {
		make(8, 2, [&](auto& ts) {
			ts[1].off = true;
			silent(ts[1]);
			ts[3].off = true;
			silent(ts[3]);
			ts[7].off = true;
		});
	}
	else if (name == "clipping") {
		make(8, 0, [](auto& ts) {
			ts[0].db = 2.4;
			ts[0].hold = 3;
			ts[0].over = true;
			ts[1].db = -4;
			ts[1].hold = -2;
		});
		c.out = "CLIP";
		c.outAlert = Alert::alarm;
	}
	else if (name == "overload") {
		make(8, 2);
		c.load = "93%";
		c.loadAlert = Alert::alarm;
		c.underruns = "3";
		c.underrunAlert = Alert::alarm;
	}
	else if (name == "underrun-past") {
		make(8, 2);
		c.underruns = "3";
		c.underrunAlert = Alert::past;
		c.load = "66%";
		c.loadAlert = Alert::warning;
	}
	else if (name == "recording-long-names") {
		make(8, 2);
		c.song = "THE VERY LONG NAME OF A SONG 1";
		c.position = "128.4";
		c.bpm = "174.5";
		c.external = true;
		c.state = State::recording;
	}
	else if (name == "stopped") {
		make(8, 2, [&](auto& ts) {
			for (auto& t : ts) {
				silent(t);
			}
			ts[0].db = -31;
			ts[0].hold = -19;
			ts[1].db = -38;
			ts[1].hold = -27;
			ts[6].db = -35;
			ts[6].hold = -22;
		});
		c.state = State::stopped;
		c.position = "STOP";
		c.out = "-INF";
	}
	else if (name == "no-song" || name == "no-song-menu") {
		c.song = "";
		c.state = State::noSong;
		c.out = "-INF";
		c.menu = name == "no-song-menu";
	}
	else if (name == "popup") {
		make(8, 0, [](auto& ts) {
			ts[0].db = 2.4;
			ts[0].hold = 3;
			ts[0].over = true;
		});
		c.popup = "FILTER FREQ: 32";
	}
	else if (name == "menu") {
		make(8, 2);
		c.menu = true;
	}
	else if (name == "engine-starting") {
		c.engine = Engine::starting;
		c.start = true;
	}
	else if (name == "engine-started") {
		make(8, 2);
		c.start = true;
	}
	else if (name == "engine-not-running") {
		c.engine = Engine::off;
		c.cpu = "4%";
	}
	if (trackCount >= 0) {
		c.trackCount = trackCount;
	}
	return c;
}

std::string upper(std::string text) {
	for (char& ch : text) {
		ch = char(std::toupper(static_cast<unsigned char>(ch)));
	}
	return text;
}

std::string decibels(std::optional<double> db) {
	if (!db || std::nearbyint(*db) < -48) {
		return "";
	}
	char text[16];
	std::snprintf(text, sizeof text, *db > 0 ? "+%d" : "%d", int(std::nearbyint(*db)));
	return text;
}

int selectedOf(std::vector<Track> const& ts) {
	for (size_t i = 0; i < ts.size(); i++) {
		if (ts[i].selected) {
			return int(i);
		}
	}
	return -1;
}

bool metered(es::Kind kind) {
	return kind != es::Kind::midi && kind != es::Kind::cv;
}

// --- The Push's picture for the panel: its Mix page with the OLED docked, as the reference's push.case(dock=True) ---
std::vector<uint16_t> pushPicture() {
	mix::Page p;
	p.load = {"5%", Alert::quiet};
	p.underruns = {"0", Alert::quiet};
	p.output = {"-12", Alert::quiet};
	p.play = mix::Play::playing;
	p.position = "12.3";
	p.bpm = "100.0";
	p.dock = true;
	std::vector<Track> ts = tracks(8);
	ts[3].name = "RHODES"; // the Push design's own names (push_mix_page.py's tracks())
	ts[4].name = "PAD";
	ts[6].name = "VOX";
	for (size_t i = 0; i < ts.size(); i++) {
		mix::Column& c = p.columns[i];
		c.shown = true;
		// The Push design's volumes (push_mix_page.py's tracks()): MIDI and CV have none
		constexpr std::array<int, 8> kVolumes{102, 96, 102, 87, 72, -1, 92, -1};
		if (metered(ts[i].kind)) {
			c.volume = kVolumes[i];
			c.heading = std::to_string(i + 1);
		}
		else {
			c.heading = std::to_string(i + 1) + " " + es::kindName(ts[i].kind);
		}
		c.name = readout::fitName(ts[i].name, 9);
		c.color = mix::trackColor(ts[i].hue);
		c.selected = i == 2;
		c.metered = metered(ts[i].kind);
		c.level = ts[i].db ? mix::meterHeight(*ts[i].db) : 0;
		c.hold = ts[i].hold ? mix::meterHeight(*ts[i].hold) : 0;
		c.peak = decibels(ts[i].hold);
	}
	// The OLED: SWING and 50, as the reference's stand-in (on the Push at 2x: here at half its size), in the host's font.
	std::array<uint8_t, 768> oled{};
	auto plot = [&](int x, int y) {
		if (x >= 0 && x < 128 && y >= 0 && y < 48) {
			oled[size_t(y / 8 * 128 + x)] |= uint8_t(1 << (y % 8));
		}
	};
	font::draw("SWING", 1, 64 - font::width(5, 1) / 2, 6, plot);
	font::draw("50", 2, 64 - font::width(2, 2) / 2, 20, plot);
	std::vector<uint16_t> picture(mix::kPixels);
	mix::render(p, OledImage(oled), mix::Pixels(picture.data(), mix::kPixels));
	for (uint16_t& px : picture) {
		px = fromPushOrder(px); // the same swap both ways: red to the bottom, as the shared memory holds it
	}
	return picture;
}
} // namespace

std::vector<std::string> names() {
	return {"normal",        "few-tracks",           "one-track", "four-tracks", "two-tracks", "tracks-16", "tracks-32", "tracks-48",       "solo-mute-arranger",
	        "clips-off-session", "clipping",         "overload",  "underrun-past", "recording-long-names", "stopped",
	        "no-song",       "popup",                "menu",      "no-song-menu", "engine-starting",
	        "engine-started", "engine-not-running"};
}

Case straight(std::string_view name, int n, int select, int trackCount) {
	Numbers const c = numbersOf(name, n, select, trackCount);
	Case out;
	View& v = out.view;
	v.cpu = {c.cpu, Alert::quiet};
	if (c.start) {
		v.start = kBuild;
	}
	if (c.engine != Engine::running) {
		v.message = c.engine == Engine::starting ? Message::starting : Message::notRunning;
		v.load = v.underruns = v.output = {"--", Alert::quiet};
		return out;
	}
	v.load = {c.load, c.loadAlert};
	v.underruns = {c.underruns, c.underrunAlert};
	v.output = {c.out, c.outAlert};
	if (c.state == State::noSong) {
		v.message = Message::noSong;
		v.song = "NO SONG";
		v.songDim = true;
		v.panel = c.menu;
		if (c.menu) {
			out.push = pushPicture();
		}
		return out;
	}
	v.message = Message::none;
	v.song = c.song.empty() ? "UNSAVED SONG" : readout::fitName(upper(c.song), 16);
	int const shown = std::min(int(c.tracks.size()), 64);
	int const count = c.trackCount >= 0 ? c.trackCount : int(c.tracks.size());
	char text[48];
	if (shown == count) {
		std::snprintf(text, sizeof text, "%d TRACK%s", shown, shown != 1 ? "S" : "");
	}
	else {
		std::snprintf(text, sizeof text, "%d/%d TRACKS", shown, count);
	}
	v.mode = std::string(c.arranger ? "ARRANGER - " : "SESSION - ") + text;
	if (int const s = selectedOf(c.tracks); s >= 0) {
		v.selected = readout::fitName(upper(c.tracks[size_t(s)].name), 10);
	}
	v.play = c.state == State::recording ? mix::Play::recording
	         : c.state == State::stopped ? mix::Play::stopped
	                                     : mix::Play::playing;
	v.position = c.position;
	v.bpm = c.bpm;
	v.external = c.external;
	v.panel = c.menu;
	if (!c.popup.empty()) {
		v.banner = Banner{c.popup, 10};
	}
	if (c.menu) {
		out.push = pushPicture();
	}
	bool const covered = c.menu || !c.popup.empty();
	bool const anySolo = std::any_of(c.tracks.begin(), c.tracks.end(), [](Track const& t) { return t.solo; });
	v.places = shown;
	for (int i = 0; i < shown; i++) {
		Track const& t = c.tracks[size_t(i)];
		Strip& s = v.strips[size_t(i)];
		s.shown = true;
		s.number = t.number;
		s.kind = t.kind;
		s.name = upper(t.name);
		s.color = mix::trackColor(t.hue);
		s.selected = t.selected;
		s.muted = t.mute;
		s.soloed = t.solo;
		s.off = t.off;
		s.dimmed = !t.solo && (t.mute || t.off || anySolo);
		s.metered = metered(t.kind);
		if (s.metered) {
			std::optional<double> const hold = t.hold ? t.hold : t.db;
			s.level = t.db.value_or(readout::kSilent);
			s.peak = t.hold.value_or(readout::kSilent);
			s.peakText = decibels(hold);
			s.levelText = decibels(t.db);
			s.volume = t.volume;
			s.over = t.over && !covered;
		}
	}
	return out;
}

Case throughModel(std::string_view name) {
	Numbers const c = numbersOf(name, -1, -1, -1);
	Case out;
	Model model(c.start ? std::optional<std::string>(kBuild) : std::nullopt);
	MirrorSnapshot snap;
	if (c.menu) {
		out.push = pushPicture();
		snap.frames = 1;
	}
	// The song as the engine's state says it.
	es::Status song{};
	song.song = true;
	std::snprintf(song.songName, sizeof song.songName, "%s", c.song.c_str());
	song.playing = c.state != State::stopped;
	song.recording = c.state == State::recording;
	song.externalClock = c.external;
	song.arranger = c.arranger;
	song.menu = c.menu;
	std::sscanf(c.position.c_str(), "%d.%d", &song.bar, &song.beat);
	song.bpm = std::strtof(c.bpm.c_str(), nullptr);
	int const n = int(c.tracks.size());
	song.trackCount = c.trackCount >= 0 ? c.trackCount : n;
	song.gridCount = n;
	song.currentTrack = -1;
	for (int i = 0; i < n && i < es::kMaxTracks; i++) {
		Track const& t = c.tracks[size_t(i)];
		es::Track& e = song.tracks[i];
		std::snprintf(e.name, sizeof e.name, "%s", t.name.c_str());
		e.kind = t.kind;
		e.hue = int16_t(t.hue);
		e.muted = t.mute;
		e.soloed = t.solo;
		e.off = t.off;
		e.hasVolume = t.volume.has_value();
		e.volume = uint8_t(t.volume.value_or(0));
		song.anySolo = song.anySolo || t.solo;
		song.grid[i] = uint8_t(i);
		if (t.selected) {
			song.currentTrack = i;
			song.current = e;
		}
	}
	if (!c.popup.empty()) {
		snap.dashboard.popup.kind = popup_text::Kind::notification;
		std::snprintf(snap.dashboard.popup.text.data(), snap.dashboard.popup.text.size(), "%s", c.popup.c_str());
	}
	auto magnitude = [](double db, double fullScale) { return int32_t(std::llround(fullScale * std::pow(10, db / 20))); };
	auto percent = [](std::string const& text) { return std::strtod(text.c_str(), nullptr); };

	// The timeline: the end is when the picture is taken; the tracks' last 1.2 s before it are a peak at the case's
	// hold, then the level at its dB (peaks held 1.5 s, the level number caught up).
	double end = 2;
	if (name == "underrun-past") {
		end = 41;
	}
	else if (name == "engine-not-running") {
		end = 25;
	}
	double const tracksFrom = end - 1.2;
	snap.dashboard.statusRead = true;
	for (double now = 0; now <= end + 1e-9; now += 0.05) {
		double const left = end - now;
		bool const running = c.engine == Engine::running || (c.engine == Engine::off && now < 4);
		bool const engineUp = c.engine != Engine::starting;
		if (int(std::lround(now * 20)) % 2 == 0) { // ten times a second: the dashboard
			snap.dashboards++;
			snap.dashboard.status = song;
			if (c.state == State::noSong && left < 1 - 1e-9) {
				snap.dashboard.status = {};
				snap.dashboard.status.menu = c.menu; // the browser, loading a song
			}
			if (c.state == State::stopped && left > 2 + 1e-9) {
				snap.dashboard.status.playing = true;
			}
			for (int i = 0; i < n && i < es::kMaxTracks; i++) {
				Track const& t = c.tracks[size_t(i)];
				std::optional<double> const db = now < tracksFrom - 1e-9 ? std::nullopt
				                                 : now < tracksFrom + 0.05 ? (t.hold ? t.hold : t.db)
				                                                           : t.db;
				snap.dashboard.peaks[i] = db && metered(t.kind) ? magnitude(*db, readout::kMixFullScale) : 0;
			}
		}
		if (int(std::lround(now * 20)) % 5 == 0) { // four times a second: the levels and a heartbeat
			snap.heartbeat = now + 1;
			double load = percent(c.load);
			if (name == "underrun-past" && left > 0.5) {
				load = 74; // a warning on its way down
			}
			snap.audioLoad = load;
			snap.underruns = (c.underrunAlert != Alert::quiet && now > 0.4) ? 3 : 0;
			bool const clipNow = c.outAlert == Alert::alarm && std::abs(left - 1) < 0.01;
			snap.outputPeak = clipNow                ? readout::kClippedPeak
			                  : c.out == "-INF"      ? 0
			                  : c.out == "CLIP"      ? magnitude(-12, readout::kOutputFullScale)
			                                         : magnitude(std::strtod(c.out.c_str(), nullptr),
			                                                     readout::kOutputFullScale);
		}
		(void)engineUp;
		model.update(snap, running && engineUp, percent(c.cpu), now);
	}
	out.view = model.view();
	return out;
}

} // namespace surface::hdmi::mixpage::cases
