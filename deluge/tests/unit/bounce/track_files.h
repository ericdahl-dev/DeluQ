// A song's tracks as files of their own, written in the one pass of an offline bounce (bounce.h, Options::tracks; Dex
// i1mk776y): a WAV for every track that sounds, one for what the song's reverb gives back and one for HAZE's return.
//
// A track's file has what it adds to the mix: its own effects, delay, volume, pan and ducking, without the song's reverb,
// HAZE, effects, compressor, glue and limiter. The tracks and HAZE.WAV add up to the mix as it is ahead of the reverb and
// the song's effects; REVERB.WAV is what is added to it next.
//
// No engine patch: the tracks are patch 0007's tap (deluq::outputRenderedTap), as for the tracks' own outputs
// (track_outputs.h), whose place this module takes in the bounce profile: the engine tells it which frames of a render went
// out. HAZE's return is what hosted::haze::returns() adds, whose call is wrapped at link time in the bounce profile alone.
// So the engine that plays live has none of this.
//
// The files: 44.1 kHz, 24 bits, one length. One channel if left and right are the same in every bit of every frame, else
// two. A track without a sound has no file. Written in blocks of about a third of a second, with silence left out of the
// disk's blocks, and synced to the disk only once all are whole. Until then the folder has a hidden name; it gets its own at
// the end, so nobody finds half an export. A hidden folder that a power cut left is removed by the next export beside it.
//
// On the firmware's thread only, as the offline codec.
#pragma once
#include "master_record.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bounce {

/// What became of a track, or of a return.
struct TrackFile {
	std::string name;    ///< The track's, or REVERB or HAZE
	std::string file;    ///< Its file's name in the folder; empty: none
	bool stereo = false;
	int32_t peak = 0;    ///< Of the 32-bit full scale. 0 with no file: it made no sound
	bool clipped = false; ///< It is louder than a file can hold, somewhere
	std::string missing; ///< Why it sounded and has no file; empty if all is well
	bool cutOff = false; ///< It still sounded where the files end
};

class TrackFiles {
public:
	explicit TrackFiles(master_record::Files& files);
	/// Without finish(): nothing is left of it.
	~TrackFiles();
	TrackFiles(TrackFiles const&) = delete;
	TrackFiles& operator=(TrackFiles const&) = delete;

	/// Starts on the current song's tracks, for this folder, which must not be there. What went wrong, or "".
	std::string open(std::string const& folder);
	/// Of the next frames that the engine sends out, these many aren't the files', and then these many more are: together, as
	/// many as the offline codec is told to take.
	void take(uint64_t skipped, uint64_t frames);
	/// Frames until the end of the last sound louder than -72 dBFS, in any file.
	uint64_t soundsUntil();
	/// Makes the files this long, which is where all has died away or, with !diedAway, where they had to end, and gives the folder its name. What went wrong for all of it, or "": a single file that
	/// couldn't be written is told of in tracks(), and the others are there.
	std::string finish(uint64_t frames, bool diedAway);
	/// In the song view's order of columns, then REVERB and HAZE.
	[[nodiscard]] std::vector<TrackFile> const& tracks() const;

	struct State; ///< track_files.cpp's own

private:
	std::unique_ptr<State> state_;
};

} // namespace bounce
