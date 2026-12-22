// The Mix page's volume turns (mix_command.h) in the running firmware (headless profile): a task of the firmware's own
// scheduler takes the turns the surface asked for and turns each strip's track's volume through the parameter-edit
// seam (engine patch 0002), as the Deluge's volume gold knob turns it.
#pragma once
#include <cstdint>
#include <optional>

class Output;
class ModelStackWithAutoParam;

namespace mix_command {

/// Starts the task, dropping any turn asked for before. On the firmware's thread, after start-up.
void install();
/// What the task runs: every strip's turns taken and applied.
void poll();
/// Stops the task; turns still waiting are dropped.
void uninstall();

/// The volume a track's volume gold knob turns, in the model stack in memory (MODEL_STACK_MAX_SIZE bytes): a synth's
/// patched GLOBAL_VOLUME_POST_FX (Sound's modKnobs[0][1]), a kit's or an audio output's unpatched UNPATCHED_VOLUME
/// (GlobalEffectable::getParameterFromKnob(), knob mode 0), in its active clip's parameters. Null for a MIDI or CV
/// output, which has none, and for an output with no active clip. Allocates nothing.
ModelStackWithAutoParam* volumeParam(char* memory, Output* output);

/// A track's volume as its knob position, -64 to +64, or nothing (volumeParam()). Reads only; allocates nothing.
std::optional<int32_t> volumeKnobPosition(Output const* output);

} // namespace mix_command
