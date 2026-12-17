// What the engine is doing, as another thread reads it (the HDMI dashboard's publisher, on the surface runner's thread)
// without ever touching the song: the song's name, the current clip's output, the tempo, the play position and the
// outputs' names, in the song's order, as output_meters.h numbers them.
//
// A task on the firmware's own scheduler collects it, ten times a second, at the lowest priority. That is the
// firmware's thread, which renders the audio too, so collecting allocates nothing, takes no lock and waits for nobody:
// bounded copies into a fixed-size struct, published under a sequence lock (one writer that never waits, readers that
// retry). No firmware headers: the HDMI kiosk and SurfaceTests use Status too.
#pragma once
#include <cstdint>

namespace engine_status {

/// Outputs listed, in the song's order; the rest are only counted. The same as output_meters::kMaxOutputs.
constexpr int32_t kMaxTracks = 64;

enum class Kind : uint8_t { none, synth, kit, midi, cv, audio };
constexpr char const* kindName(Kind kind) {
	constexpr char const* names[] = {"", "SYNTH", "KIT", "MIDI", "CV", "AUDIO"};
	return names[static_cast<uint8_t>(kind)];
}

struct Track {
	/// As the Deluge names it, cut to fit (the kiosk cuts it to its screen, so this keeps what tells two apart); with
	/// its kind before a name that is only a number ("SYNTH 0"), and its channel for an output with no name of its own
	/// ("MIDI 3").
	char name[31];
	Kind kind;
};

/// Plain bytes, all zero when there is no song.
struct Status {
	bool song;          ///< Whether there is a song (not while one is being replaced)
	bool playing;
	bool recording;     ///< Playing, and recording
	bool countIn;       ///< Playing, but only counting in to a recording: the song hasn't started, and has no position
	bool externalClock; ///< Playing to a clock from outside, not the engine's own
	char songName[64];  ///< Empty for a song never saved
	Track current;      ///< The current clip's output: the one last worked on
	float bpm;
	int32_t bar;        ///< From 1, in bars of 4 beats as the Deluge counts them; 0 when stopped or counting in
	int32_t beat;       ///< 1 to 4; 0 when stopped or counting in
	int32_t trackCount; ///< The song's outputs, which can be more than kMaxTracks
	Track tracks[kMaxTracks];
};

/// The engine's state now. Only on the firmware's thread.
void collect(Status& status);

/// Adds the task that publishes the state (and publishes it once, now), or takes it away. Only on the firmware's
/// thread. install() is false, with a line on stderr, if the scheduler's task list is full.
bool install();
void uninstall();

/// From any thread: the state last published. False, leaving status as it was, if none has been since install(), or it
/// was being written each time this tried.
bool read(Status& status);

} // namespace engine_status
