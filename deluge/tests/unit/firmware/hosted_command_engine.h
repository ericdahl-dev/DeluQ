// The Push's Device page and a hosted engine's eight live controls (deluge/hosted/hosted_engine.h, engine patch 0020) in
// the running firmware (headless profile): what a TurnHosted command does (command.h, command_path_engine.h), and what the
// page shows (engine_status::Device). The controls are ordinary params of the Sound, so a turn goes through the
// parameter-edit seam (engine patch 0002) as a Mix page turn does: undoable, recorded as automation when recording, and
// with a step held in the track's clip, automation of that step.
//
// Step scaling: as the Mix page's volume (mix_command.h), two knob positions every three steps, the whole range in about
// 0.9 of a turn. A control with settings (a chorus with four) has them spread over that range.
#pragma once
#include "engine_status.h"

namespace hosted_command {

/// Another song has taken the last one's place: steps short of a knob position are dropped.
void forgetSong();

/// What the Device page shows of the current clip's track: all zero unless it is a synth with a hosted engine. On the firmware's thread; allocates nothing. The texts are made again only when a control, the sound or the
/// engine has changed since the last call: otherwise this is eight values compared and one copy.
void describe(engine_status::Device& device);

/// How many times describe() has made the texts again, since the program started: for the tests.
uint32_t described();

} // namespace hosted_command
