// The kit's drums on the keys under the Push's Device page (docs/ux/push-device-page-2.md section 6) in the running firmware:
// which there are, and what SelectDrum and LetGoDrum (command.h) do. ResetDrum is the hosted engines' (hosted_command_engine.cpp).
#pragma once
#include "engine_status.h"

namespace drum_command {

/// The drums the keys are for. On the firmware's thread; allocates nothing.
void describe(engine_status::KitDrums& drums);

/// The shares of HAZE's send of the drums describe() lists, and their places in their kit. Likewise.
void describeShares(engine_status::Haze& haze);

/// Another song has taken the last one's place: no key sounds a drum any more.
void forgetSong();

} // namespace drum_command
