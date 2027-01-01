// What each track of a song adds to the mix, as an offline bounce renders it (bounce.h): its own effects, delay, volume, pan
// and ducking, without the song's reverb, HAZE, effects, compressor, glue and limiter. What each drum of a kit adds to it. And what the reverb and
// HAZE give back.
//
// No engine patch: the tracks are patch 0007's tap (deluq::outputRenderedTap), as for the tracks' own outputs
// (track_outputs.h), whose place this module takes in the bounce profile: the engine tells it which frames of a render went
// out. HAZE's return is what hosted::haze::returns() adds. That call and the two for the drums are wrapped at link time in the bounce
// profile alone (../firmware/CMakeLists.txt). So the engine that plays live has none of this.
//
// A drum: what its render (Sound::render()) adds to its kit's buffer, chokes and all. The kit then puts its volume, pan and ducking on that buffer
// (processReverbSendAndVolume()), and the same call is made for each drum by itself. The kit's effects are between the two, and
// aren't on its drums: they work on all of them together. KitChecks tells whether there were any.
//
// The reverb: the engine takes the song's volume off what tracks send to it, and not off the tracks until later. Here it is put back, so that the
// reverb is as loud against the tracks as it is heard. That is right for a volume that stands still, as it does for the tracks' files (bounce.cpp).
//
// On the firmware's thread only, as the offline codec.
#pragma once
#include "dsp/stereo_sample.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

class Output;
class SoundDrum;

namespace bounce {

/// One at a time. The outputs and drums must live as long as it does.
class TrackTap {
public:
	/// A track, or one of its drums.
	struct Source {
		Output const* output = nullptr;
		SoundDrum const* drum = nullptr;
	};
	/// Files selected by voices in one render. Only the frames kept for a WAV count.
	struct Samples {
		std::vector<char const*> files;
		void addTo(std::set<std::string, std::less<>>& played) const;
	};
	/// The next frames of one of them, at a file's level (32 bits): the sources in the order given, then the reverb and HAZE. It is called for every one
	/// in turn with the same count, and with silence for one that made nothing.
	using Sink = std::function<void(size_t which, StereoSample const* frames, size_t count, Samples const& samples)>;

	TrackTap(std::vector<Source> const& sources, Sink sink);
	~TrackTap();
	TrackTap(TrackTap const&) = delete;
	TrackTap& operator=(TrackTap const&) = delete;

	/// Of the next frames that the engine sends out, these many aren't the sink's, and then these many more are: together, as
	/// many as the offline codec is told to take.
	void take(uint64_t skipped, uint64_t frames);
	/// As loud as this the reverb may be only its arithmetic's noise (kQuiet, track_wav.h): that is louder in a song turned down.
	[[nodiscard]] int32_t reverbsQuiet() const;

	struct State; ///< track_tap.cpp's own

private:
	std::unique_ptr<State> state_;
};

/// Whether the drums of each kit add up to the kit, heard as the sink hears them. They do but for a rounding each, unless the kit has effects of its
/// own over all of them.
class KitChecks {
public:
	/// Further off than this the kit has effects: -90 dBFS.
	static constexpr int64_t kMostOff = 1 << 16;

	/// The tap's: a kit, and then its drums.
	explicit KitChecks(std::vector<TrackTap::Source> sources);
	void hear(size_t which, StereoSample const* frames, size_t count);
	/// Of the kit that is this source.
	[[nodiscard]] bool hasEffects(size_t which) const { return hasEffects_[which]; }

private:
	[[nodiscard]] bool isAKit(size_t which) const;
	void compare();
	struct Sum {
		int64_t l;
		int64_t r;
	};
	std::vector<TrackTap::Source> sources_;
	std::vector<bool> hasEffects_;
	size_t kit_ = SIZE_MAX; ///< The one whose drums are heard next
	std::vector<StereoSample> whole_; ///< What it is
	std::vector<Sum> drums_;          ///< What its drums add up to so far
};

} // namespace bounce
