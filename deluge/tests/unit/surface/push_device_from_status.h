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

/// What the page shows of the engine's state: a hosted synth's controls (the track's, or its kit's selected drum's), or
/// with none what the Deluge's two gold knobs turn.
inline Input inputOf(engine_status::Status const& status) {
	Input input{};
	input.track = status.song ? status.currentTrack : -1;
	engine_status::Device const& from = status.device;
	if (!status.song || status.currentTrack < 0) {
		return input;
	}
	input.drums = status.drums;
	if (from.engine == 0) {
		input.shows = Shows::goldKnobs;
		using From = engine_status::Device::Whose;
		input.whose = from.whose == From::track  ? Whose::track
		              : from.whose == From::kit  ? Whose::kit
		              : from.whose == From::drum ? Whose::drum
		              : from.whose == From::midi ? Whose::midi
		              : from.whose == From::song ? Whose::song
		              : from.whose == From::songOff ? Whose::songOff
		                                         : Whose::none;
		for (int i = 0; i < 2; i++) {
			engine_status::GoldKnob const& knob = from.gold[i];
			GoldKnob& to = input.gold[i];
			snprintf(to.name, sizeof to.name, "%s", knob.name);
			to.number = knob.number;
			to.position = knob.position;
			to.bipolar = knob.bipolar;
			to.pan = knob.pan;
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
	input.recordOn = from.recordOn;
	for (int i = 0; i < (1 + input.pages) * engine_status::Device::kControls; i++) {
		int const page = i / engine_status::Device::kControls, place = i % engine_status::Device::kControls;
		if (page > 0 && place == 0) {
			snprintf(input.pageNames[page - 1], sizeof input.pageNames[page - 1], "%s", from.pageNames[page - 1]);
		}
		engine_status::DeviceControl const& control = page == 0 ? from.controls[place] : from.settings[page - 1][place];
		Control& to = page == 0 ? input.controls[place] : input.settings[page - 1][place];
		snprintf(to.why, sizeof to.why, "%s", control.why);
		snprintf(to.name, sizeof to.name, "%s", control.name);
		snprintf(to.text, sizeof to.text, "%s", control.text);
		to.position = positionOf(control.value, control.bipolar);
		to.preset = positionOf(control.presetValue, control.bipolar);
		to.choices = control.choices;
		to.bipolar = control.bipolar;
		to.idle = control.idle;
		using From = engine_status::DeviceControl::State;
		to.state = control.state == From::unset ? State::unset
		           : control.state == From::set ? State::set
		           : control.overridden         ? State::overridden
		                                        : State::automated;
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
	return hand;
}

} // namespace surface::device
