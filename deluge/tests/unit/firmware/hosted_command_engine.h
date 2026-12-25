// The Push's Device page and a hosted engine's eight live controls (deluge/hosted/hosted_engine.h, engine patch 0020) in
// the running firmware (headless profile): what a TurnHosted command does (command.h, command_path_engine.h), and what the
// page shows (engine_status::Device). The controls are ordinary params of the Sound, so a turn goes through the
// parameter-edit seam (engine patch 0002) as a Mix page turn does: undoable, recorded as automation when recording, and
// with a step held in the track's clip, automation of that step.
//
// Step scaling (docs/ux/push-device-page.md section 5): as the Mix page's volume (mix_command.h), two knob positions every
// three steps, the whole range in about 0.9 of a turn. A control with a center rests on it for 12 steps, as the pan does
// (mix_command::CenterStop). A control with settings (a chorus with four) moves one setting every kStepsASetting steps and
// lands on the middle of its zone. A control that does nothing with the sound loaded (Engine::controlIdle()) isn't turned.
#pragma once
#include "engine_status.h"

namespace hosted_command {

/// Steps of the Push 2's encoder from one setting to the next: about 20 degrees.
inline constexpr int32_t kStepsASetting = 12;

/// Another song has taken the last one's place: steps short of a knob position are dropped.
void forgetSong();

/// What the Device page shows of the current clip's track: its hosted engine's controls (a synth's, or those of a kit's
/// selected drum with Affect Entire off), or with no hosted engine what the Deluge's two gold knobs turn now. On the
/// firmware's thread; allocates nothing. A hosted engine's texts are made again only when a control, the sound or the
/// engine has changed since the last call: otherwise this is eight values compared and one copy.
void describe(engine_status::Device& device);

/// What the Deluge's two gold knobs turn now, the upper first, and whose it is.
void describeGoldKnobs(engine_status::Device::Whose& whose, engine_status::GoldKnob (&gold)[2]);

/// How many times describe() has made the texts again, since the program started: for the tests.
uint32_t described();

} // namespace hosted_command
