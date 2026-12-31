// The song's tracks on outputs of their own (docs/studies/outputs-and-link.md): with a sound card of more than four
// outputs, each track also plays on a stereo pair after the mix's, picked by track_pairs.h. A track's pair has what it
// adds to the mix: its own effects, volume and pan, without the song's reverb, effects, compressor, glue and limiter.
// The mix has it as well, and is the same to the bit with this on or off.
//
// No engine patch: a track's sound is patch 0007's tap (deluq::outputRenderedTap, model/song/song.h), and which frames
// have gone to the sound card, and where they were in the render, is what the engine tells USB audio (usb_audio.h),
// whose host stand-ins (host_engine_io.cpp) pass it on. The frames go in the track ring (track_ring.h), beside the
// mix's. All on the firmware's thread; nothing waits or allocates.
#pragma once
#include <cstddef>
#include <cstdint>

namespace track_outputs {

/// The card now has this many pairs for tracks (host_audio::trackPairs()). With 0 nothing is left in the engine's way:
/// no tap of this module's, and the engine sends nothing here. Called often; between renders.
void follow(unsigned pairs);

/// A song is being deleted (Song::~Song(), command_path_engine.cpp): the next starts with every pair free.
void songGone();

// What the engine tells USB audio, from its stand-ins.
/// Whether the frames that go to the card are wanted (sendingToHost()).
bool wanted();
/// A render starts (startRender()): of the song as it is heard, or of stems, which leave the pairs silent.
void renderStarts(bool heard);
/// These frames of the mix, from this far into the render, have just gone in the Codec ring (sendToHost()).
void sent(size_t frames, size_t renderOffset);

/// The first of the two outputs that the song's track with this index (as output_meters.h numbers them) plays on by
/// itself, counted from 1 as an interface prints them: 3, 5, and so on to 17. 0: it is in the mix only, as every track is
/// with a card of two or four outputs, or none. As of the last render; on the firmware's thread, like the rest.
uint8_t firstOutputOf(int32_t index);

} // namespace track_outputs
