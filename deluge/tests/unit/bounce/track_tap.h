// What each track of a song adds to the mix, as an offline bounce renders it (bounce.h): its own effects, delay, volume, pan
// and ducking, without the song's reverb, HAZE, effects, compressor, glue and limiter. And what the reverb and HAZE give back.
//
// No engine patch: the tracks are patch 0007's tap (deluq::outputRenderedTap), as for the tracks' own outputs
// (track_outputs.h), whose place this module takes in the bounce profile: the engine tells it which frames of a render went
// out. HAZE's return is what hosted::haze::returns() adds, whose call is wrapped at link time in the bounce profile alone.
// So the engine that plays live has none of this.
//
// On the firmware's thread only, as the offline codec.
#pragma once
#include "dsp/stereo_sample.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

class Output;

namespace bounce {

/// One at a time. The outputs must live as long as it does.
class TrackTap {
public:
	/// The next frames of one of them, at a file's level (32 bits): the outputs in the order given, then the reverb and HAZE. It is called for every one
	/// in turn with the same count, and with silence for one that made nothing.
	using Sink = std::function<void(size_t which, StereoSample const* frames, size_t count)>;

	TrackTap(std::vector<Output const*> const& outputs, Sink sink);
	~TrackTap();
	TrackTap(TrackTap const&) = delete;
	TrackTap& operator=(TrackTap const&) = delete;

	/// Of the next frames that the engine sends out, these many aren't the sink's, and then these many more are: together, as
	/// many as the offline codec is told to take.
	void take(uint64_t skipped, uint64_t frames);

	struct State; ///< track_tap.cpp's own

private:
	std::unique_ptr<State> state_;
};

} // namespace bounce
