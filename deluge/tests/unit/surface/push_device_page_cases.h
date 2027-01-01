// The Push Device page's design cases (docs/ux/push-device-page.md, section 8), for its pixel test and DevicePageShot:
// each made the way the device makes it, the Mix page's model fed what the engine says, and the engine's controls put
// on what it shows (pageOf()). The controls are the reference renderer's (push_device_page_reference.inc).
#pragma once
#include "hosted_maps.h"
#include "push_device_page.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace surface::device::cases {

struct ReferenceControl {
	char const* name;
	char const* text;
	int32_t position, preset; ///< Deluge param values
	int choices;
	bool bipolar, idle;
	State state;
};
struct Reference {
	char const* name;
	std::vector<ReferenceControl> controls;
	std::vector<uint32_t> bands; ///< The CRC-32 of every 8 rows of the picture, as RGB bytes
};
inline std::vector<Reference> const& references() {
	static std::vector<Reference> const all = {
#include "push_device_page_reference.inc"
	};
	return all;
}

template <size_t kBytes>
void put(char (&out)[kBytes], std::string_view text) {
	size_t const n = std::min(text.size(), kBytes - 1);
	std::memset(out, 0, kBytes);
	std::memcpy(out, text.data(), n);
}

inline Control controlOf(ReferenceControl const& r) {
	Control c{};
	put(c.name, r.name);
	put(c.text, r.text);
	c.position = positionOf(r.position, r.bipolar);
	c.preset = positionOf(r.preset, r.bipolar);
	c.choices = uint8_t(r.choices);
	c.bipolar = r.bipolar;
	c.idle = r.idle;
	c.state = r.state;
	return c;
}

/// The design's song: 8 tracks, playing at 12.3, 100 BPM.
inline mix::Input song() {
	struct Row {
		char const* name;
		engine_status::Kind kind;
		int16_t hue;
	};
	using enum engine_status::Kind;
	constexpr Row kTracks[] = {{"TR-808", kit, 0},   {"A02 ACID", synth, 14},    {"T17 SOUNDTRACK", synth, 128},
	                           {"RHODES", synth, 64}, {"T10 ORGAN 2", synth, 92}, {"MIDI 3", midi, 110},
	                           {"VOX", audio, 150},   {"CV 1", cv, 172}};
	mix::Input in;
	in.engine = true;
	in.audioSeconds = 0.05;
	in.seconds = 1;
	in.outputPeak = int32_t(readout::kOutputFullScale * std::pow(10, -12 / 20.0));
	engine_status::Status& s = in.status;
	s.song = s.playing = true;
	put(s.songName, "Night bus");
	s.bpm = 100;
	s.bar = 12;
	s.beat = 3;
	s.trackCount = s.gridCount = 8;
	for (int i = 0; i < 8; i++) {
		put(s.tracks[i].name, kTracks[i].name);
		s.tracks[i].kind = kTracks[i].kind;
		s.tracks[i].hue = kTracks[i].hue;
		s.grid[i] = uint8_t(i);
	}
	return in;
}

/// What the engine says, and what the hands are on.
struct Case {
	mix::Input engine;
	Input device{};
	Hand hand{};

	Page page() const {
		mix::Model model;
		model.update(engine, 0);
		model.update(engine, 1); // past the half second NO SONG waits
		return pageOf(model.page(), model.status(), device, hand);
	}
};

inline GoldKnob goldKnob(char const* name, int position, int number, bool pan = false) {
	GoldKnob k{};
	put(k.name, name);
	k.position = uint8_t(position);
	k.number = int16_t(number);
	k.bipolar = k.pan = pan;
	return k;
}

inline Case caseOf(Reference const& reference) {
	std::string_view const name = reference.name;
	Case c{song()};
	auto select = [&](int track) { c.engine.status.currentTrack = c.device.track = track; };
	auto hosted = [&](int track, char const* engine) {
		select(track);
		put(c.device.engine, engine);
		c.device.shows = Shows::controls;
		for (size_t i = 0; i < reference.controls.size() && i < 8; i++) {
			c.device.controls[i] = controlOf(reference.controls[i]);
		}
	};
	auto gold = [&](int track, Whose whose) {
		select(track);
		c.device.shows = Shows::goldKnobs;
		c.device.whose = whose;
	};
	if (name == "303") {
		hosted(1, "303");
	}
	else if (name == "gate-tone") {
		hosted(4, "FM1-8P");
	}
	else if (name == "no-hosted-engine") {
		gold(3, Whose::track);
		c.device.gold[0] = goldKnob("LPF frequency", 80, 31);
		c.device.gold[1] = goldKnob("LPF resonance", 32, 13);
	}
	else if (name == "kit") {
		gold(0, Whose::drum);
		c.device.gold[0] = goldKnob("LPF frequency", 90, 35);
		c.device.gold[1] = goldKnob("LPF resonance", 20, 8);
	}
	else if (name == "hosted-drum") {
		hosted(0, "FM1-8P");
		put(c.device.preset, "T21 T O M S");
		c.device.drum = true;
	}
	else if (name == "cv-track") {
		gold(7, Whose::none);
	}
	else if (name == "nothing-to-turn") {
		gold(6, Whose::none);
	}
	else if (name == "midi-cc") {
		gold(5, Whose::midi);
		c.device.gold[0] = goldKnob("CC 74", 80, 31);
		c.device.gold[1] = goldKnob("CC 71", 32, 13);
	}
	else if (name == "no-track") {
		select(-1);
	}
	else if (name == "no-song") {
		c.engine.status = {};
		c.engine.outputPeak = 0;
	}
	else {
		hosted(2, "FM1-8P");
		if (name == "touched") {
			c.hand.touched = 0;
		}
		else if (name == "held-step") {
			c.device.step = true;
		}
		else if (name == "delete-held") {
			c.hand.remove = true;
		}
		else if (name == "mute-held") {
			c.hand.mute = true;
		}
		else if (name == "other-solo") {
			c.engine.status.tracks[3].soloed = c.engine.status.anySolo = true;
		}
		else if (name == "yellow-track") {
			c.engine.status.tracks[2].hue = 32;
		}
		else if (name == "muted-track") {
			c.engine.status.tracks[2].off = true;
		}
		else if (name == "popup") {
			c.engine.popup.kind = popup_text::Kind::popup;
			std::strcpy(c.engine.popup.text.data(), "Song saved");
		}
		else if (name == "menu-dock") {
			c.engine.status.menu = true;
			c.hand.touched = 3;
		}
	}
	return c;
}

// --- A synth with settings, and a kit's drums on the lower keys: the first two builds' cases of
// docs/ux/push-device-page-2.md (section 9) ---

struct PagedColumn {
	char const* name;
	char const* text;
	int32_t position, preset; ///< Deluge param values
	int choices;
	bool bipolar, idle;
	State state;
	char const* why;
};
struct PagedReference {
	char const* name;
	int build; ///< 1: the lower keys are the tracks. 2: they are the kit's drums
	int page; ///< The one shown: 0 MAIN, 1 SHAPE, 2 TRIM
	char const* drum;
	std::vector<PagedColumn> columns; ///< The shown page's eight; no name: an empty place
	std::vector<char const*> changed; ///< The pages whose keys have the square
	std::vector<uint32_t> bands;
};
inline std::vector<PagedReference> const& pagedReferences() {
	static std::vector<PagedReference> const all = {
#include "push_device_page_2_reference.inc"
	};
	return all;
}

inline constexpr char const* kKit[16] = {"KICK",      "SNARE",     "CLOSED HAT",  "OPEN HAT", "CLAP",    "TOM",    "ZAP",     "METAL",
                                         "DEEP KICK", "HARD KICK", "TIGHT SNARE", "RIM",      "LOW TOM", "SHAKER", "COWBELL", "BLIP"};
/// The design's kit under the page's keys: its first drums, one of them selected.
inline void putKit(Case& c, int count, std::string_view selected) {
	c.hand.drums = true;
	c.device.drums.count = uint8_t(count);
	c.device.drums.selected = -1;
	for (int i = 0; i < count; i++) {
		put(c.device.drums.names[i], kKit[i]);
		if (selected == kKit[i]) {
			c.device.drums.selected = int8_t(i);
			c.hand.firstDrum = i / 8 * 8;
		}
	}
}

/// DRUM on the kit's selected drum (the design's first track), the page of the reference shown. The other pages are
/// as the sound was loaded, with nothing on them: the pictures have no marks there.
inline Case pagedCaseOf(PagedReference const& reference) {
	std::string_view const name = reference.name;
	if (name == "sample-drum") { // no hosted synth: the Deluge's gold knobs on that drum
		Case c = caseOf(Reference{"kit", {}, {}});
		putKit(c, 16, reference.drum);
		return c;
	}
	Case c{song()};
	c.engine.status.currentTrack = c.device.track = 0;
	c.device.shows = Shows::controls;
	c.device.drum = true;
	put(c.device.engine, "DRUM");
	put(c.device.preset, reference.drum);
	c.device.pages = 2;
	c.device.clips = 1;
	put(c.device.pageNames[0], "SHAPE");
	put(c.device.pageNames[1], "TRIM");
	c.hand.page = reference.page;
	for (size_t i = 0; i < reference.columns.size() && i < 8; i++) {
		PagedColumn const& from = reference.columns[i];
		Control& to = reference.page == 0 ? c.device.controls[i] : c.device.settings[reference.page - 1][i];
		to = controlOf({from.name, from.text, from.position, from.preset, from.choices, from.bipolar, from.idle,
		                from.state});
		put(to.why, from.why);
	}
	// a page not shown whose key has the square: something on it is set
	char const* const pages[3] = {"MAIN", "SHAPE", "TRIM"};
	for (char const* changed : reference.changed) {
		for (int page = 0; page < 3; page++) {
			if (std::string_view(changed) == pages[page] && page != reference.page) {
				Control& set = page == 0 ? c.device.controls[0] : c.device.settings[page - 1][0];
				put(set.name, "CHANGED");
				set.state = State::set;
			}
		}
	}
	if (reference.build == 2) {
		putKit(c, name == "small-kit" ? 8 : 16, reference.drum);
	}
	if (name == "other-eight") {
		c.hand.firstDrum = 8;
	}
	else if (name == "step-held") {
		c.device.step = true;
	}
	else if (name == "mute-held" || name == "shift-held-tracks") {
		(name == "mute-held" ? c.hand.mute : c.hand.shift) = true;
		c.hand.drums = false; // the keys are the tracks
	}
	if (name == "first-build") {
		c.hand.touched = 4;
	}
	else if (name == "trim-click") {
		c.hand.touched = 1;
	}
	else if (name == "trim-peak") {
		c.hand.touched = 3;
	}
	else if (name == "this-clip" || name == "all-clips") {
		c.device.clips = 2;
		c.hand.whose = true;
	}
	else if (name == "delete-held" || name == "alarm-delete-held" || name == "delete-key") {
		c.hand.remove = true;
	}
	else if (name == "record-on") {
		c.engine.status.recording = true;
		c.device.recordOn = true;
	}
	return c;
}
/// The page of a case. The alarm's case has the load past its limit, which the Mix page's model would take some
/// seconds of readings to say: put in as the model would have it.
inline Page pagedPageOf(PagedReference const& reference) {
	Page page = pagedCaseOf(reference).page();
	if (std::string_view(reference.name).starts_with("alarm")) {
		page.load = {"93%", push_page::Alert::alarm};
	}
	return page;
}

// --- The song (docs/ux/push-song-compressor.md section 10); the two cases that show a sound are the sister pages' ---

struct SongReference {
	char const* name;
	int reduction, held; ///< Tenths of a dB: now, and the most lately
	char const* off;
	std::vector<PagedColumn> controls; ///< The compressor's six; none for KNOBS
	std::vector<uint32_t> bands;
};
inline std::vector<SongReference> const& songReferences() {
	static std::vector<SongReference> const all = {
#include "push_song_compressor_reference.inc"
	};
	return all;
}

inline Case songCaseOf(SongReference const& reference) {
	std::string_view const name = reference.name;
	Case c{song()};
	c.engine.status.currentTrack = c.device.track = 3;
	c.hand.song = true;
	Song& its = c.device.song;
	its.whose = Whose::song;
	its.gold[0] = goldKnob("Master level", 64, 25);
	its.gold[1] = goldKnob("Pan", 64, 0, true);
	its.reduction = int16_t(reference.reduction);
	its.held = int16_t(reference.held);
	put(its.off, reference.off);
	for (size_t i = 0; i < reference.controls.size() && i < size_t(Song::kControls); i++) {
		PagedColumn const& from = reference.controls[i];
		its.controls[i] = controlOf({from.name, from.text, from.position, from.preset, from.choices, from.bipolar, from.idle,
		                             from.state});
		put(its.controls[i].why, from.why);
	}
	if (name == "turned") {
		c.hand.touched = 0;
	}
	else if (name == "glue-on") {
		its.masterGlue = true;
	}
	else if (name == "record-on") {
		c.engine.status.recording = c.device.recordOn = true;
	}
	else if (name == "step-held") {
		its.step = its.clipView = true;
	}
	else if (name == "delete-held") {
		c.hand.remove = true;
	}
	else if (name == "mute-held") {
		c.hand.mute = true;
	}
	else if (name == "clip-view") {
		its.clipView = true;
		c.engine.status.currentTrack = c.device.track = 2;
	}
	else if (name == "popup") {
		c.engine.popup.kind = popup_text::Kind::popup;
		std::strcpy(c.engine.popup.text.data(), "Song saved");
	}
	else if (name == "knobs") {
		c.hand.songPage = 1;
	}
	return c;
}
/// The page of a case, the alarm's as pagedPageOf() has it.
inline Page songPageOf(SongReference const& reference) {
	Page page = songCaseOf(reference).page();
	if (std::string_view(reference.name) == "alarm") {
		page.load = {"93%", push_page::Alert::alarm};
	}
	return page;
}

// --- A synth with a map of models, M24 (docs/ux/push-device-page-m24.md) ---

struct MapReference {
	char const* name;
	int page;
	char const* sound;
	int place, before;
	bool letGo;
	std::vector<PagedColumn> columns;
	std::vector<uint32_t> bands;
};
inline std::vector<MapReference> const& mapReferences() {
	static std::vector<MapReference> const all = {
#include "push_device_page_m24_reference.inc"
	};
	return all;
}

inline Case mapCaseOf(MapReference const& reference) {
	std::string_view const name = reference.name;
	bool const drum = name.starts_with("1-drum");
	Case c{song()};
	c.engine.status.currentTrack = c.device.track = drum ? 0 : 2;
	if (!drum) {
		put(c.engine.status.tracks[2].name, reference.sound);
		c.engine.status.tracks[2].hue = 45;
	}
	c.device.shows = Shows::controls;
	c.device.drum = drum;
	put(c.device.engine, "M24");
	put(c.device.preset, reference.sound);
	c.device.pages = 1;
	c.device.clips = 1;
	put(c.device.pageNames[0], "SHAPE");
	c.device.map = {.engine = uint8_t(hosted::Kind::M24),
	                .places = uint8_t(hosted::m24::places()),
	                .place = uint8_t(reference.place),
	                .before = uint8_t(reference.before),
	                .letGo = reference.letGo,
	                .spare = {}};
	c.hand.page = reference.page;
	for (size_t i = 0; i < reference.columns.size() && i < 8; i++) {
		PagedColumn const& from = reference.columns[i];
		Control& to = reference.page == 0 ? c.device.controls[i] : c.device.settings[0][i];
		to = controlOf({from.name, from.text, from.position, from.preset, from.choices, from.bipolar, from.idle, from.state});
		put(to.why, from.why);
	}
	if (drum) {
		putKit(c, 16, reference.sound);
	}
	if (name == "model-touched" || name == "model-turned") {
		c.hand.touched = 0;
	}
	c.hand.map = name == "model-turned";
	c.hand.autoStays = name == "auto-stays";
	if (name == "model-automated") { // the engine says the model's own names: the page has to put the numbers there
		char const* const names[8] = {nullptr, "RES", "CUTOFF", "WAVE", nullptr, nullptr, nullptr, "HIGHS"};
		for (int i = 0; i < 8; i++) {
			if (names[i] != nullptr) {
				put(c.device.controls[i].name, names[i]);
				put(c.device.controls[i].text, "SAW");
			}
		}
	}
	return c;
}

} // namespace surface::device::cases
