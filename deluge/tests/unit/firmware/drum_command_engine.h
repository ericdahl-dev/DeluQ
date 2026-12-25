// The kit's drums on the keys under the Push's Device page (docs/ux/push-device-page-2.md section 6) in the running firmware:
// which there are, and what SelectDrum and LetGoDrum (command.h) do. ResetDrum is the hosted engines' (hosted_command_engine.cpp).
#pragma once
#include "engine_status.h"

namespace drum_command {

/// The drums the keys are for. On the firmware's thread; allocates nothing.
void describe(engine_status::KitDrums& drums);

/// Another song has taken the last one's place: no key sounds a drum any more.
void forgetSong();

} // namespace drum_command
