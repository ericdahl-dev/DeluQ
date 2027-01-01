// The offline bounce (Dex liw2iywv): a song on the card rendered to a WAV file by an engine of its own, faster than real
// time, without a sound card. The bounce's program (deluq-bounce, bounce_main.cpp, which scripts/bounce.sh runs) is a
// process apart from the live engine's (deluq): its own firmware, booted on its own snapshot of the card image, with
// no Push 2, HDMI screen, USB MIDI or ALSA device. The codec is the offline one (host_audio_offline.h): it takes what the
// engine renders as fast as the engine renders it, and the scheduler's clock follows the samples rendered while it
// does, so the song's length is exact whatever the wall time.
//
// The length (Options::bars, docs/manual.md "Bounce"):
// - bars given (more than 0): that many bars of the song's time signature, played from the top (session).
// - otherwise, the arrangement's end if the song has an arrangement (any clip instance), played as the arrangement.
// - otherwise, the longest session clip's loop, played as the song starts at boot (session). A clip that is on plays until all its notes have been
//   heard (rows with lengths of their own, there and back, every so many rounds). For tracks, until the loops of all the clips that are on meet. Both within
//   kMostBarsToMeet bars.
// Then tailSeconds more with the song stopped, for reverb and delay to ring out.
#pragma once
#include "clip_loops.h"
#include "export_lines.h"
#include "master_record.h"
#include "track_files.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bounce {

/// What the tracks' files are of.
enum class Of : uint8_t {
	theSong,     ///< Its arrangement if it has one, else the song view
	arrangement, ///< An error if it has none
	songView,    ///< The clips that are on, though the song has an arrangement
	nothing,     ///< No such files: the clips' loops alone
};

struct Options {
	/// The card image the song is on. Never written, nor opened for writing: the bounce runs on a snapshot of it.
	std::string card;
	/// The song on the card, e.g. "SONGS/HEADLESS.XML". Ignored if songFile is given.
	std::string song;
	/// A song file on the host, copied into the snapshot as SONGS/<its file name> and bounced from there.
	std::string songFile;
	/// The WAV file written: 44.1 kHz, stereo, 24-bit PCM (master_record::WavFile: a hidden .<name>.part beside it
	/// while it is written, renamed when finished, synced to the disk).
	std::string out;
	/// In place of out: a folder, which must not be there yet, for the song's tracks, each a WAV of its own (track_files.h).
	std::string tracks;
	/// With tracks: every clip of the song view as a loop, in the same folder (clip_loops.h), and a set for Ableton Live that has them (live_set.h). Then a song whose tracks are silent, or
	/// that has nothing on, is no error if a clip sounds.
	bool clips = false;
	/// With clips: a track in the set that the DeluQ plugin plays as DeluQ does is notes, with the plugin on it (track_notes.h). Else every
	/// track is audio. The loops are all in the folder in either case.
	bool withNotes = false;
	Of tracksOf = Of::theSong; ///< With tracks, and without bars. Of::nothing goes with clips
	/// How many bars; 0: the arrangement's end, or the longest clip's loop.
	double bars = 0;
	/// Seconds rendered after the song's end with the song stopped.
	/// None given: none for a mix; for tracks, until they have died away (kMaxTracksTail at most).
	std::optional<double> tailSeconds;
	/// Where the snapshot of the card is made (removed again once the engine has it open).
	std::string tempDir = "/tmp";
	/// The most frames of a WAV: what its format holds, about 4 h 30 min in stereo. Less for a test.
	uint64_t mostFrames = master_record::kMaxWavDataBytes / master_record::kWavBytesPerFrame;
	/// Where the WAV goes; null uses the file system.
	master_record::Files* files = nullptr;
};

struct Result {
	bool ok = false;
	std::string error;       ///< What went wrong, if not ok
	/// Which length rule it took: "bars given", "arrangement end", "clip loop", or for tracks "loops meet" or that they don't
	std::string lengthRule;
	uint64_t songFrames = 0; ///< The song's frames, before the tail
	uint64_t frames = 0;     ///< Frames written to the WAV file: songFrames and the tail
	int32_t peak = 0;        ///< The loudest sample written, of either channel, as a magnitude of the 32-bit ring
	double wallSeconds = 0;  ///< How long the render took (load to last frame)
	/// The samples the song uses that aren't on the card, or that the engine can't play: it is silent there. With Options::tracks that is an
	/// error, though the files are there.
	std::vector<std::string> lostSamples;
	/// With Options::tracks and no arrangement: false if the loops hadn't met after kMostBarsToMeet bars.
	bool loopsMeet = true;
	std::vector<TrackFile> tracks; ///< With Options::tracks: what became of each
	std::string noTracks;          ///< With Options::clips: why there are no tracks' files, if so
	std::optional<ClipLoops> loops; ///< With Options::clips
	std::string lacks; ///< With Options::clips: the lists and the set that couldn't be written, for a folder that is INCOMPLETE
	std::optional<export_lines::Why> failed; ///< With Options::tracks: there is no folder, and why
};

/// The longest bounce asked for: more bars, or a longer tail, is refused (and a bounce longer than the WAV format's
/// 4 GB, about 4 h 30 min, fails before it renders, or once it is that long if a tempo that slows down makes it so).
constexpr double kMaxBars = 10000;
constexpr double kMaxTailSeconds = 600;
/// The longest a song without an arrangement is for its tracks, in bars, should its loops not meet sooner.
constexpr int32_t kMostBarsToMeet = 64;
/// How long its tracks may go on dying away, in seconds.
constexpr double kMaxTracksTail = 60;
/// What's wrong with the options' numbers (bars and tail: 0 or more, finite, at most the limits above), or "".
std::string badNumbers(Options const& options);

/// Bounces the song. One card per process: the first bounce snapshots it, later ones in the same process use that
/// snapshot (the engine keeps the card open), and a different card is an error.
Result run(Options const& options);

} // namespace bounce
