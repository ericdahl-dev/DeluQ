// The Mix page's knobs (mix_command.h) in the running firmware (headless profile): what a TurnParam command does
// (command_path_engine.h) is to turn the strip's track's parameter through the parameter-edit seam (engine patch 0002), as
// the Deluge's gold knob for it turns it. And its buttons: SelectTrack.
#pragma once
#include "command.h"
#include <cstdint>
#include <optional>

class Output;
class ModelStackWithAutoParam;

namespace mix_command {

/// Another song has taken the last one's place: steps short of a knob position are dropped.
void forgetSong();

/// Whether a track can be selected now (command_path::SelectTrack): no menu or browser open over the view, and no pad or
/// button held that the view acts on.
bool canSelect();
/// Whether a menu, a browser or the like is open over the view, or no view is up.
bool menuOpen();

/// The parameter a knob of the Mix page turns on a track, in the model stack in memory (MODEL_STACK_MAX_SIZE bytes),
/// from its active clip's parameters: the one its gold knob in knob mode 0 turns. The volume: a synth's patched
/// GLOBAL_VOLUME_POST_FX (Sound's modKnobs[0][1]), a kit's or an audio output's unpatched UNPATCHED_VOLUME
/// (GlobalEffectable::getParameterFromKnob()). The pan: LOCAL_PAN (modKnobs[0][0]) and UNPATCHED_PAN. Null for a MIDI or CV
/// output, which has neither, and for an output with no active clip. Allocates nothing.
ModelStackWithAutoParam* parameterOf(command_path::Param param, char* memory, Output* output);

/// That parameter as its knob position, -64 to +64, or nothing. Reads only; allocates nothing.
std::optional<int32_t> knobPosition(command_path::Param param, Output const* output);

} // namespace mix_command
