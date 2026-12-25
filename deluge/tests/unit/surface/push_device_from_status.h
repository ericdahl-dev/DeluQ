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

/// What the page shows of the engine's state. A track with a hosted synth shows its controls. Any other shows the gold
/// knobs' place with no knob named: the engine doesn't publish what they turn yet, nor a kit's drum with a hosted synth.
inline Input inputOf(engine_status::Status const& status) {
	Input input{};
	input.track = status.song ? status.currentTrack : -1;
	engine_status::Device const& from = status.device;
	if (!status.song || status.currentTrack < 0) {
		return input;
	}
	if (from.engine == 0) {
		input.shows = Shows::goldKnobs;
		input.whose = from.kit ? (from.affectEntire ? Whose::kit : Whose::drum)
		              : status.current.kind == engine_status::Kind::midi ? Whose::midi
		              : status.current.kind == engine_status::Kind::cv   ? Whose::none
		                                                                 : Whose::track;
		return input;
	}
	input.shows = Shows::controls;
	input.whose = Whose::track;
	input.step = from.heldStep;
	snprintf(input.engine, sizeof input.engine, "%s", from.engineName);
	snprintf(input.preset, sizeof input.preset, "%s", from.soundName);
	for (int i = 0; i < engine_status::Device::kControls; i++) {
		engine_status::DeviceControl const& control = from.controls[i];
		Control& to = input.controls[i];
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
	return hand;
}

} // namespace surface::device
