// The song on the Push's Device page (docs/ux/push-song-compressor.md) in the running firmware: its compressor's six knobs
// (Song::globalEffectable.compressor, dsp/compressor/rms_feedback.h), what they read as, how much is taken off now, and what
// TurnSong and ResetSong (command.h) do. Not the Master glue, a second compressor that every song goes through
// (dsp/master_bus.h): only whether that is on.
#pragma once
#include "engine_status.h"

class Song;

namespace song_compressor {

/// Another song has taken the last one's place: its six as they are now are the loaded ones, which a reset goes back to and
/// a change is marked against. In memory only.
void newSong();

/// Reads how much the compressor takes off. The firmware's number is the last render's alone, so this is called more often
/// than anybody reads the state: at each run of the Command path's task, every few milliseconds. On the firmware's thread,
/// which renders too: nothing is locked.
void sample();

/// What the song's page shows. device: this state's, already described. On the firmware's thread; allocates nothing. The
/// texts are made again only when a knob has moved.
void describe(engine_status::SongPage& page, engine_status::Device const& device);

} // namespace song_compressor
