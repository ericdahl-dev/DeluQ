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
// - otherwise, the longest session clip's loop, played as the song starts at boot (session).
// Then tailSeconds more with the song stopped, for reverb and delay to ring out.
#pragma once
#include <cstdint>
#include <string>

namespace master_record {
class Files;
}

namespace bounce {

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
	/// How many bars; 0: the arrangement's end, or the longest clip's loop.
	double bars = 0;
	/// Seconds rendered after the song's end with the song stopped.
	double tailSeconds = 0;
	/// Where the snapshot of the card is made (removed again once the engine has it open).
	std::string tempDir = "/tmp";
	/// Where the WAV goes; null uses the file system.
	master_record::Files* files = nullptr;
};

struct Result {
	bool ok = false;
	std::string error;       ///< What went wrong, if not ok
	std::string lengthRule;  ///< Which length rule it took: "bars given", "arrangement end" or "clip loop"
	uint64_t songFrames = 0; ///< The song's frames, before the tail
	uint64_t frames = 0;     ///< Frames written to the WAV file: songFrames and the tail
	int32_t peak = 0;        ///< The loudest sample written, of either channel, as a magnitude of the 32-bit ring
	double wallSeconds = 0;  ///< How long the render took (load to last frame)
};

/// The longest bounce asked for: more bars, or a longer tail, is refused (and a bounce longer than the WAV format's
/// 4 GB, about 4 h 30 min, fails before it renders).
constexpr double kMaxBars = 10000;
constexpr double kMaxTailSeconds = 600;
/// What's wrong with the options' numbers (bars and tail: 0 or more, finite, at most the limits above), or "".
std::string badNumbers(Options const& options);

/// Bounces the song. One card per process: the first bounce snapshots it, later ones in the same process use that
/// snapshot (the engine keeps the card open), and a different card is an error.
Result run(Options const& options);

} // namespace bounce
