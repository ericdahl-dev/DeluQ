// The Push Device page's design cases (docs/ux/push-device-page.md, section 8), for its pixel test and DevicePageShot:
// each made the way the device makes it, the Mix page's model fed what the engine says, and the engine's controls put
// on what it shows (pageOf()). The controls are the reference renderer's (push_device_page_reference.inc).
#pragma once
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
	else if (name == "song-view") {
		gold(3, Whose::song);
		c.device.gold[0] = goldKnob("Master level", 102, 40);
		c.device.gold[1] = goldKnob("Pan", 64, 0, true);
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
	else if (name == "song-view-off") {
		gold(3, Whose::songOff);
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

} // namespace surface::device::cases
