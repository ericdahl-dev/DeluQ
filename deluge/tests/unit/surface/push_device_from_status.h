// The Device page's input (push_device_input.h) from what the engine publishes (../firmware/engine_status.h, Device), and
// its Hand from the surface core: the two ends the page is hooked up with. No firmware headers.
#pragma once
#include "engine_status.h"
#include "push_device_input.h"
#include "push_device_page.h"
#include "surface_core.h"
#include <algorithm>
#include <cstdio>

namespace surface::device {

/// One of the engine's controls, as the page has it.
inline Control controlOf(engine_status::DeviceControl const& from) {
	Control to{};
	snprintf(to.why, sizeof to.why, "%s", from.why);
	snprintf(to.name, sizeof to.name, "%s", from.name);
	snprintf(to.text, sizeof to.text, "%s", from.text);
	to.position = positionOf(from.value, from.bipolar);
	to.preset = positionOf(from.presetValue, from.bipolar);
	to.choices = from.choices;
	to.bipolar = from.bipolar;
	to.idle = from.idle;
	using From = engine_status::DeviceControl::State;
	to.state = from.state == From::unset ? State::unset
	           : from.state == From::set ? State::set
	           : from.overridden         ? State::overridden
	                                     : State::automated;
	return to;
}
inline GoldKnob knobOf(engine_status::GoldKnob const& from) {
	GoldKnob to{};
	snprintf(to.name, sizeof to.name, "%s", from.name);
	to.number = from.number;
	to.position = from.position;
	to.bipolar = from.bipolar;
	to.pan = from.pan;
	return to;
}
inline Whose whoseOf(engine_status::Device::Whose from) {
	using From = engine_status::Device::Whose;
	return from == From::track     ? Whose::track
	       : from == From::kit     ? Whose::kit
	       : from == From::drum    ? Whose::drum
	       : from == From::midi    ? Whose::midi
	       : from == From::song    ? Whose::song
	       : from == From::songOff ? Whose::songOff
	                               : Whose::none;
}
/// The song's part, but for Song::held, which is the display's.
inline Song songOf(engine_status::SongPage const& from) {
	Song to{};
	static_assert(Song::kControls == engine_status::SongPage::kControls);
	for (int i = 0; i < Song::kControls; i++) {
		to.controls[i] = controlOf(from.controls[i]);
	}
	for (int i = 0; i < 2; i++) {
		to.gold[i] = knobOf(from.gold[i]);
	}
	to.whose = whoseOf(from.whose);
	to.clipView = from.clipView;
	to.step = from.stepHeld;
	to.masterGlue = from.masterGlue;
	to.reduction = from.reduction;
	snprintf(to.off, sizeof to.off, "%s", from.off);
	return to;
}

/// What the page shows of the engine's state: a hosted synth's controls (the track's, or its kit's selected drum's), or
/// with none what the Deluge's two gold knobs turn.
inline Input inputOf(engine_status::Status const& status) {
	Input input{};
	input.track = status.song ? status.currentTrack : -1;
	engine_status::Device const& from = status.device;
	if (!status.song) {
		return input;
	}
	input.song = songOf(status.songPage);
	input.recordOn = from.recordOn;
	if (status.currentTrack < 0) {
		return input;
	}
	input.drums = status.drums;
	if (from.engine == 0) {
		input.shows = Shows::goldKnobs;
		input.whose = whoseOf(from.whose);
		for (int i = 0; i < 2; i++) {
			input.gold[i] = knobOf(from.gold[i]);
		}
		return input;
	}
	input.shows = Shows::controls;
	input.whose = from.kit ? Whose::drum : Whose::track;
	input.step = from.heldStep;
	input.drum = from.kit;
	snprintf(input.engine, sizeof input.engine, "%s", from.engineName);
	snprintf(input.preset, sizeof input.preset, "%s", from.soundName);
	static_assert(kSettingPages == engine_status::Device::kSettingPages);
	input.pages = std::min<uint8_t>(from.settingPages, kSettingPages);
	input.clips = from.clips;
	input.map = {.engine = from.engine,
	             .places = from.places,
	             .place = from.place,
	             .before = from.placeBefore,
	             .letGo = from.letGo,
	             .spare = {}};
	for (int i = 0; i < (1 + input.pages) * engine_status::Device::kControls; i++) {
		int const page = i / engine_status::Device::kControls, place = i % engine_status::Device::kControls;
		if (page > 0 && place == 0) {
			snprintf(input.pageNames[page - 1], sizeof input.pageNames[page - 1], "%s", from.pageNames[page - 1]);
		}
		(page == 0 ? input.controls[place] : input.settings[page - 1][place]) =
		    controlOf(page == 0 ? from.controls[place] : from.settings[page - 1][place]);
	}
	return input;
}

/// What the player's hands are on: the lowest encoder touched, and the keys held.
inline Hand handOf(Core const& core) {
	Hand hand;
	for (int i = 0; i < 8; i++) {
		if ((core.touched() >> i & 1) != 0) {
			hand.touched = i;
			break;
		}
	}
	hand.mute = core.muting();
	hand.solo = core.soloing();
	hand.remove = core.deleteHeld();
	hand.shift = core.shiftHeld();
	hand.page = core.devicePage();
	hand.drums = core.drumKeys();
	hand.firstDrum = core.firstDrum();
	hand.song = core.songShown();
	hand.songPage = core.songPage();
	hand.exportKey = core.exportKey();
	hand.map = core.mapShown();
	hand.haze = core.hazeShown();
	hand.hazeDrums = core.hazeDrums();
	hand.back = core.hazeByKey();
	hand.frozen = core.frozen();
	hand.freezeEnds = core.freezeEnds();
	return hand;
}

} // namespace surface::device
