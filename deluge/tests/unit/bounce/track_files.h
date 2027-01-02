// A song's tracks as files of their own, written in the one pass of an offline bounce (bounce.h, Options::tracks; Dex
// i1mk776y): a WAV for every track that sounds, one for what the song's reverb gives back and one for HAZE's return. A kit is a WAV
// for each of its drums that sounds (Dex ne7w19tr).
//
// A track's file has what it adds to the mix: its own effects, delay, volume, pan and ducking, without the song's reverb,
// HAZE, effects, compressor, glue and limiter. The tracks and HAZE.WAV add up to the mix as it is ahead of the reverb and
// the song's effects; REVERB.WAV is what is added to it next, as loud as it is against the tracks before the song's volume.
//
// A drum's file has the kit's volume, pan and ducking too. What a kit's own effects do to all its drums together can't be told apart, so its drums
// are without them, and the whole kit has a file as well (TrackFile::wholeKit), to be used in the drums' place.
//
// The tracks are heard through track_tap.h, and the folder is export_folder.h's.
//
// The files: 44.1 kHz, 24 bits, one length. One channel if left and right are the same in every bit of every frame, else
// two (track_wav.h). A track without a sound has no file. They are synced to the disk only once all are whole.
//
// On the firmware's thread only, as the offline codec.
#pragma once
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bounce {

/// What became of a track, or of a return.
struct TrackFile {
	std::string name;    ///< The track's, "KIT, DRUM" for a drum, or REVERB or HAZE
	std::string file;    ///< Its file's name in the folder; empty: none
	bool stereo = false;
	int32_t peak = 0;    ///< Of the 32-bit full scale. 0 with no file: it made no sound
	bool clipped = false; ///< It is louder than a file can hold, somewhere
	std::string missing; ///< Why it sounded and has no file; empty if all is well
	bool cutOff = false; ///< It still sounded where the files end
	bool wholeKit = false; ///< It is a kit with effects over all its drums, which have files of their own, without those
	int column = 0;
	int drum = 0;
	std::set<std::string, std::less<>> samples;
};

class ExportFolder;

class TrackFiles {
public:
	/// What finish() says of a song whose tracks make no sound.
	static constexpr char const* kSilent = "no track makes a sound";

	/// Starts on the current song's tracks, for this folder, which is open.
	explicit TrackFiles(ExportFolder& folder);
	~TrackFiles();
	TrackFiles(TrackFiles const&) = delete;
	TrackFiles& operator=(TrackFiles const&) = delete;

	/// Of the next frames that the engine sends out, these many aren't the files', and then these many more are: together, as
	/// many as the offline codec is told to take.
	void take(uint64_t skipped, uint64_t frames);
	/// Frames until the end of the last sound louder than -72 dBFS, in any file.
	uint64_t soundsUntil();
	/// Makes the files this long, which is where all has died away or, with !diedAway, where they had to end, and puts them on
	/// the disk. What went wrong for all of it, or "": a single file that couldn't be written is told of in tracks(), and
	/// the others are there.
	std::string finish(uint64_t frames, bool diedAway);
	/// In the song view's order of columns, a kit's drums after it, then REVERB and HAZE. A kit that is all in its drums' files, and the drums of
	/// a kit that makes no sound, aren't told of.
	[[nodiscard]] std::vector<TrackFile> const& tracks() const;

	struct State; ///< track_files.cpp's own

private:
	std::unique_ptr<State> state_;
};

} // namespace bounce
