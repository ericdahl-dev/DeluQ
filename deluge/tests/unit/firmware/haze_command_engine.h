// HAZE (deluge/hosted/haze) in the running firmware: what the Push's commands for it do (command.h: TurnHaze and on, and
// TurnParam's haze, a track's send), and what its page and the screens show of it.
//
// Step scaling: as the other pages, a control's whole range in 192 steps, 0.9 of a turn. TIME, LOOP and a frozen DELAY's
// POSITION move one value every 12 steps; PITCH and TONE rest at 0 and OPEN for 12.
#pragma once
#include "engine_status.h"
#include "haze/haze_values.h"
#include <cstdint>

class Output;

namespace haze_command {

/// Another song has taken the last one's place: its settings as they are now are the loaded ones, which a reset goes back to
/// and a change is marked against. In memory only.
void newSong();

/// Now and then (each run of the Command path's task): the sound's memory made or freed for what has changed without a
/// command, a track deleted say. Cheap: it looks at the tracks ten times a second.
void tend();

/// A track's send turned by so many positions of a volume's knob. False: nothing has changed.
bool turnSend(Output& output, int32_t positions);

/// What there is to show.
struct State {
	hosted::haze::Settings settings;
	hosted::haze::Settings loaded;
	bool sends = false;  ///< Any track does
	bool frozen = false;
	bool limited = false; ///< Grains were held back in the last 1.5 s
	double sixteenth = 0; ///< Samples, at the present tempo
	/// DELAY: which of hosted::haze::kTimes play, or kAll, kMinTime or kMinLoop if none fit
	int32_t timePlays = 0;
	int32_t loopPlays = 0;
	int32_t stepsBack = 0; ///< A frozen DELAY's POSITION, in sixteenths, and the most there may be
	int32_t mostStepsBack = 0;
};
/// On the firmware's thread, with a song there; allocates nothing.
State state();
/// The same, the tracks' sends and the current kit's shares, as the screens are told them (engine_status::collect()).
/// All zeros must be there already.
void describe(engine_status::Haze& haze);

} // namespace haze_command
