#include "mix_command_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "engine_status.h"
#include "gui/views/view.h"
#include "mix_command.h"
#include "model/clip/clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include <algorithm>

namespace params = deluge::modulation::params;

namespace mix_command {
namespace {

/// Each knob's steps short of a knob position, between turns: the steps are the surface's, the positions the firmware's.
Carry carries[command_path::kParams][kSlots]{};

/// The track in a strip of the Mix page, as the page finds the one it shows there (push_mix_page.cpp,
/// Model::column()) from what engine_status::collect() publishes: the Push's window from the Deluge's left edge
/// (Song::songGridScrollX), then the Session grid's columns as SessionView::gridTrackFromIndex() orders them (private
/// to the view, so counted here as collect() counts them): the outputs with an active clip, the song's last at column
/// 0. Null for a strip the page leaves empty: past the grid's columns or engine_status::kMaxTracks, or a track past
/// kMaxTracks outputs, which the page can't show (engine_status::kNotListed). From the song as it is now, whatever the
/// surface saw.
Output* trackInStrip(int window, int strip) {
	int32_t count = 0;
	for (Output const* o = currentSong->firstOutput; o != nullptr; o = o->next) {
		count += o->getActiveClip() != nullptr ? 1 : 0;
	}
	int32_t const column = std::max<int32_t>(0, currentSong->songGridScrollX + window) + strip;
	if (column >= std::min(count, engine_status::kMaxTracks)) {
		return nullptr;
	}
	int32_t index = 0;   // in the song's outputs, as engine_status::Status::tracks lists them
	int32_t back = count; // grid columns from the end
	for (Output* o = currentSong->firstOutput; o != nullptr; o = o->next, index++) {
		if (o->getActiveClip() != nullptr && --back == column) {
			return index < engine_status::kMaxTracks ? o : nullptr;
		}
	}
	return nullptr;
}

/// The parameter a knob of the Mix page turns on a track, in the model stack in memory, or null where the track has none.
ModelStackWithAutoParam* parameterOf(command_path::Param param, char* memory, Output* output) {
	switch (param) {
	case command_path::Param::volume:
		return volumeParam(memory, output);
	}
	return nullptr;
}

/// A parameter of the track in a strip turned by knob positions, through the parameter-edit seam (engine patch 0002),
/// the code a gold-knob turn runs: the value set as the user's, undoable, recorded as automation when recording, the
/// track marked edited. With no popup (docs/ux/push-mix-page.md section 12): the seam shows none for its turns (engine
/// patch 0010), and the Mix page's strip shows the value.
void turn(int window, int strip, command_path::Param param, int32_t positions) {
	Output* const output = trackInStrip(window, strip);
	if (output == nullptr) {
		return;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	if (ModelStackWithAutoParam* const turned = parameterOf(param, memory, output); turned != nullptr) {
		// A step held in the clip view (the view's modLength and modPos) is its clip's: the seam would step-automate
		// this track's parameter over that step's region. Only the view's own clip takes it (as its gold knob would);
		// another track's turns as a plain value.
		uint32_t const heldLength = view.modLength;
		if (turned->getTimelineCounterAllowNull() != view.activeModControllableModelStack.getTimelineCounterAllowNull()) {
			view.modLength = 0;
		}
		view.modEncoderActionForParam(turned, positions);
		view.modLength = heldLength;
	}
}

} // namespace

ModelStackWithAutoParam* volumeParam(char* memory, Output* output) {
	Clip* const clip = output->getActiveClip();
	if (clip == nullptr) {
		return nullptr;
	}
	ModelStackWithThreeMainThings* const stack = setupModelStackWithThreeMainThingsButNoNoteRow(
	    memory, currentSong, output->toModControllable(), clip, &clip->paramManager);
	ModelStackWithAutoParam* volume = nullptr;
	switch (output->type) {
	case OutputType::SYNTH: // Sound's modKnobs[0][1]
		volume = stack->getPatchedAutoParamFromId(params::GLOBAL_VOLUME_POST_FX);
		break;
	case OutputType::KIT: // GlobalEffectable::getParameterFromKnob(), knob mode 0, the upper knob
	case OutputType::AUDIO:
		volume = stack->getUnpatchedAutoParamFromId(params::UNPATCHED_VOLUME);
		break;
	default: // MIDI and CV: no volume of their own
		break;
	}
	// Both look the parameter up allowing its creation, which a ParamSet's fixed array never needs: nothing is allocated
	// (ParamSet::getAutoParamFromId())
	return volume != nullptr && volume->autoParam != nullptr ? volume : nullptr;
}

std::optional<int32_t> volumeKnobPosition(Output const* output) {
	char memory[MODEL_STACK_MAX_SIZE];
	// The stack needs the output's controls unconst; nothing here changes them
	ModelStackWithAutoParam* const volume = volumeParam(memory, const_cast<Output*>(output));
	if (volume == nullptr) {
		return std::nullopt;
	}
	return volume->paramCollection->paramValueToKnobPos(volume->paramCollection->getValueForControl(volume), volume);
}

void forgetSong() {
	for (auto& ofParam : carries) {
		std::ranges::fill(ofParam, Carry{});
	}
}

} // namespace mix_command

namespace command_path {

bool act(TurnParam const& command) {
	int const at = mix_command::slot(command.window, command.strip);
	if (at < 0) {
		return false;
	}
	int32_t const positions = mix_command::carries[int(command.param)][at].positions(command.steps);
	if (positions == 0) {
		return false;
	}
	mix_command::turn(command.window, command.strip, command.param, positions);
	return true;
}

} // namespace command_path
