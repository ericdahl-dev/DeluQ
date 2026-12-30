// Every clip of the song view as a WAV that loops (bounce.h, Options::clips; Dex x4plh8a0), in the export's folder (and in its set for Live, live_set.h):
//
//   Clips/01 BASS - SECTION 1.WAV   its track, as the tracks' own files are numbered, and its section
//   CLIPS.JSON                      every clip and its file, for a program (loopsAsJson())
//   CLIPS.TXT                       the same for a person, with what isn't in a loop as the clip plays it (loopsAsText())
//
// What a file has: what the clip adds to the mix, as its track's own file (track_files.h), as it sounds once it has been round before, so the
// tail of its last round is in its start. It lasts until all in the clip comes round together (clip_rounds.h).
//
// How: a section's clips play together, so that what ducks one of them does, but nothing else in the song does; two clips of one
// track can't, so the second gets a render of its own. The song is loaded again for each render. The clips play for some rounds, the next is kept, and
// then the song stops and each clip's tail is timed: a tail longer than the rounds before the kept one is rendered again with more
// of them.
//
// The seam: the file's last 5 ms fade into the 5 ms that the song played ahead of the file's first frame, so its end leads into its start.
//
// The length: the exact one is rarely a whole number of samples, and a file's is the nearest. Whoever plays it by the beat has the exact length in
// beats from CLIPS.JSON, and nothing adds up. (In samples alone, each time round would be up to half a sample off.)
#pragma once
#include "track_wav.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace bounce {

class ExportFolder;

/// What became of a clip of the song view.
struct ClipLoop {
	int column = 0;        ///< Its track's column in the song view, from 1, as in the files' names
	std::string track;     ///< The track's name
	int section = 0;       ///< From 1, as DeluQ counts them
	int inSection = 1;     ///< Which of the track's clips in this section it is, from 1
	std::string name;      ///< The clip's own, if it has one
	bool on = false;       ///< It is on in the song view as the song was saved
	std::string file;      ///< In the export's folder; empty: none
	double clipBeats = 0;  ///< The clip's length, in quarter notes
	double beats = 0;      ///< The file's, exactly
	uint64_t frames = 0;   ///< The file's length
	double exactFrames = 0; ///< What the file's length would be if a sample could be cut
	bool stereo = false;
	int32_t peak = 0;      ///< Of the 32-bit full scale
	std::vector<std::string> notes; ///< What the loop doesn't have as the clip plays it, or why there is no file
	std::string missing;   ///< Why it sounded and has no file; empty if all is well
};

struct TrackOfClips {
	int column = 0;
	std::string name;
	char const* kind = "";     ///< synth, kit, audio, midi or cv
	std::string color;         ///< #rrggbb
};
struct SectionOfClips {
	int section = 0;
	std::string color;
	int beatsInABar = 0; ///< Its own time signature; 0: the song's
	int beatUnit = 0;
};

struct ClipLoops {
	std::string song;
	double tempo = 0; ///< Quarter notes a minute
	int beatsInABar = 4;
	int beatUnit = 4;
	std::vector<TrackOfClips> tracks;     ///< With clips or without, in the song view's order
	std::vector<SectionOfClips> sections; ///< Those with clips
	std::vector<ClipLoop> clips;          ///< By section, then by track
	double renderedSeconds = 0;           ///< Of sound, for all of them
};

/// How to run the engine: the bounce's (bounce.cpp). Each says false, with why, if it couldn't.
struct Player {
	std::function<bool(std::string& why)> loadSong;
	std::function<void()> play;                                    ///< The song view, from the top
	std::function<bool(uint64_t frames, std::string& why)> render; ///< These many more frames
	std::function<void()> stop;
	std::function<uint64_t()> ahead; ///< Frames that go out before what plays next
};

/// The song's loops, into the folder. What went wrong for all of them, or "": a single file that couldn't be written is told of
/// in the list.
std::string renderClipLoops(ExportFolder& folder, Player const& player, std::string const& songName, ClipLoops& loops);

std::string loopsAsJson(ClipLoops const& loops);
std::string loopsAsText(ClipLoops const& loops);

} // namespace bounce
