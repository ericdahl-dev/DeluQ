#include "hosted_command_engine.h"
#include "command_path_engine.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/view.h"
#include "control_curves.h"
#include "hosted_slot.h"
#include "mix_command.h"
#include "mix_command_engine.h"
#include "model/clip/clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "modulation/params/param_set.h"
#include "processing/sound/sound_instrument.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace params = deluge::modulation::params;

namespace hosted_command {
namespace {

constexpr int kControls = engine_status::Device::kControls;
static_assert(kControls == hosted::Engine::kControls);

// Each encoder between two turns: the steps are the surface's, the positions the firmware's.
mix_command::Carry carries[kControls]{};
mix_command::CenterStop centers[kControls]{}; ///< For a control with a center
int32_t settingSteps[kControls]{};          ///< For a control with settings: steps short of the next one
/// The sound those are for: another one's steps short of a position aren't this one's.
Sound const* carriedFor = nullptr;

void forgetTurns() {
	std::ranges::fill(carries, mix_command::Carry{});
	std::ranges::fill(centers, mix_command::CenterStop{});
	std::ranges::fill(settingSteps, 0);
}

/// The current clip's track, if it is a synth with a hosted engine.
struct Target {
	Sound* sound = nullptr;
	Clip* clip = nullptr;
	int32_t track = -1; ///< In the song's outputs
};
Target target() {
	Clip* const clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr;
	if (clip == nullptr || clip->output == nullptr || clip->output->type != OutputType::SYNTH) {
		return {};
	}
	auto* const sound = static_cast<SoundInstrument*>(clip->output);
	if (!sound->hosted_ || clip->paramManager.getUnpatchedParamSet() == nullptr) {
		return {};
	}
	int32_t track = 0;
	for (Output const* o = currentSong->firstOutput; o != nullptr && o != clip->output; o = o->next) {
		track++;
	}
	return {sound, clip, track};
}

/// A param value as the knob position an unpatched param's knob shows, -64 to 64 (ParamSet::paramValueToKnobPos()).
int32_t knobOf(int32_t value) {
	return std::clamp<int32_t>(int32_t((int64_t(value) + (1 << 24)) >> 25), -64, 64);
}

// What describe() made last, and what it made it from.
struct Seen {
	Sound const* sound = nullptr;
	uint8_t engine = 0;
	int32_t positions[kControls]{};
	engine_status::DeviceControl::State states[kControls]{};
	engine_status::Device device{};
} seen;
uint32_t made = 0;

} // namespace

void forgetSong() {
	forgetTurns();
	carriedFor = nullptr;
	seen = {};
}

uint32_t described() {
	return made;
}

void describe(engine_status::Device& device) {
	std::memset(&device, 0, sizeof device);
	Target const at = target();
	if (at.sound == nullptr) {
		return;
	}
	Sound const* const sound = at.sound;
	hosted::Slot const& slot = sound->hosted_;
	UnpatchedParamSet* const set = at.clip->paramManager.getUnpatchedParamSet();
	using State = engine_status::DeviceControl::State;
	int32_t positions[kControls];
	State states[kControls];
	for (int i = 0; i < kControls; i++) {
		AutoParam const& param = set->params[params::UNPATCHED_HOSTED_1 + i];
		int32_t const value = param.getCurrentValue();
		bool const automated = param.isAutomated();
		states[i] = automated ? State::automated : value == hosted::Slot::kUnset ? State::unset : State::set;
		positions[i] = slot.controlPosition(i, value); // the marker plays the sound's own, automated or not
	}
	auto const engine = static_cast<uint8_t>(slot.kind());
	bool sameIdle = true;
	for (int i = 0; i < kControls; i++) {
		sameIdle = sameIdle && slot.controlIdle(i) == seen.device.controls[i].idle;
	}
	if (sameIdle && seen.sound == sound && seen.engine == engine && std::ranges::equal(positions, seen.positions)
	    && std::ranges::equal(states, seen.states)
	    && std::strncmp(slot.soundName(), seen.device.soundName, sizeof seen.device.soundName - 1) == 0) {
		device = seen.device;
		return;
	}
	device.engine = engine;
	hosted::EngineInfo const* const info = hosted::infoOf(slot.kind());
	snprintf(device.engineName, sizeof device.engineName, "%s", info != nullptr ? info->menuName : "");
	snprintf(device.soundName, sizeof device.soundName, "%s", slot.soundName());
	for (int i = 0; i < kControls; i++) {
		engine_status::DeviceControl& control = device.controls[i];
		hosted::ControlInfo const about = slot.controlInfo(i);
		if (about.name[0] == 0) {
			continue; // The engine doesn't use it
		}
		snprintf(control.name, sizeof control.name, "%s", about.name);
		slot.controlText(i, positions[i], control.text);
		control.position = static_cast<uint8_t>(knobOf(positions[i]) + 64);
		control.preset = static_cast<uint8_t>(knobOf(slot.controlPosition(i, hosted::Slot::kUnset)) + 64);
		control.idle = slot.controlIdle(i);
		control.bipolar = about.bipolar;
		control.choices = about.choices;
		control.state = states[i];
	}
	seen.sound = sound;
	seen.engine = engine;
	std::ranges::copy(positions, seen.positions);
	std::ranges::copy(states, seen.states);
	seen.device = device;
	made++;
}

} // namespace hosted_command

namespace command_path {

bool act(TurnHosted const& command) {
	using namespace hosted_command;
	Target const at = target();
	if (at.sound == nullptr || command.control < 0 || command.control >= kControls || command.track != at.track
	    || command.engine != static_cast<uint8_t>(at.sound->hosted_.kind())
	    || at.sound->hosted_.controlName(command.control) == nullptr) {
		return false; // Another track by now, or another engine, or none
	}
	hosted::Slot& slot = at.sound->hosted_;
	if (slot.controlIdle(command.control) || command.steps == 0) {
		return false; // Nothing would be heard: nothing is written
	}
	if (carriedFor != at.sound) {
		forgetTurns();
		carriedFor = at.sound;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	// Found again for each turn: the seam may move the stack to a take of the clip (arrangement recording)
	auto const param = [&]() -> ModelStackWithAutoParam* {
		Clip* const clip = currentSong->getCurrentClip();
		ModelStackWithAutoParam* const found =
		    setupModelStackWithThreeMainThingsButNoNoteRow(memory, currentSong, clip->output->toModControllable(), clip,
		                                                   &clip->paramManager)
		        ->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + command.control);
		return found != nullptr && found->autoParam != nullptr ? found : nullptr;
	};
	ModelStackWithAutoParam* turned = param();
	if (turned == nullptr) {
		return false;
	}
	// Where the seam will start from: on a held step the value there (View::modEncoderAction_existentParam()). A control
	// nobody has set holds the marker, which as a knob position is the middle; its turn starts from where the sound has
	// the control, so the seam is asked for the way from the middle to there as well. One edit, and one undo back to unset.
	int32_t value = 0;
	{
		mix_command::HeldStep const held(*turned);
		value = view.modLength != 0 ? turned->autoParam->getValuePossiblyAtPos(int32_t(view.modPos), turned)
		                            : turned->paramCollection->getValueForControl(turned);
	}
	int32_t const position = slot.controlPosition(command.control, value);
	int32_t const start = knobOf(position);
	hosted::ControlInfo const about = slot.controlInfo(command.control);
	int32_t first = 0;
	int32_t then = 0;
	if (about.choices > 1) {
		int32_t& waiting = settingSteps[command.control];
		if ((waiting > 0 && command.steps < 0) || (waiting < 0 && command.steps > 0)) {
			waiting = 0; // Turned back
		}
		waiting += command.steps;
		int32_t const settings = waiting / kStepsASetting;
		waiting -= settings * kStepsASetting;
		int32_t const now = hosted::curve::choice(position, about.choices);
		int32_t const to = std::clamp<int32_t>(now + settings, 0, about.choices - 1);
		first = to == now ? 0 : knobOf(hosted::curve::choicePosition(to, about.choices)) - start;
	}
	else if (about.bipolar) {
		mix_command::CenterStop::Turn const turn = centers[command.control].turn(command.steps, start);
		first = turn.first;
		then = turn.then;
	}
	else {
		first = carries[command.control].positions(command.steps);
	}
	first = std::clamp<int32_t>(start + first, -64, 64) - start;
	if (first == 0 && then == 0) {
		return false;
	}
	{
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, start + first - knobOf(value));
	}
	if (then != 0 && (turned = param()) != nullptr) {
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, then);
	}
	slot.controlsEdited();
	return true;
}

} // namespace command_path
