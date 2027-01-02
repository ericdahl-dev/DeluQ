// The rule that decides how a track comes into the set for Live (Dex 97qr2sfg): as notes, played by a plugin on the track, or as the audio of its
// clips (clip_loops.h). One of DeluQ's own six synths is played by the DeluQ plugin, one of the Deluge's own by another developer's, DelugeSynth. The one place for it: the set and the report both go by asNotes().
//
// Notes, if all of this is so; else audio, and `why` says what stands against it:
// - it is a synth track;
// - nothing in its sound is unknown to the plugin, or played otherwise there, and it plays no samples or wavetables (plugin_sound.h);
// - nothing in its sound comes from outside of the plugin: another track that ducks it;
// - nothing in its sound moves in the clip: the plugin takes a knob's place once a block, at its start, so a move wouldn't be what DeluQ plays;
// - its notes are the same every time round, and a MIDI clip can hold them: no chance, no Fill, nothing for the first or last time only, no
//   locks, bends or pressure, no playing backwards, and none that sounds on over the end of the loop, where Live ends it;
// - all of its clips play the very same sound, since the one plugin holds one.
// When in doubt: audio.
//
// Rows with lengths of their own, and notes for every so many rounds, are written out for as many rounds as they need to come round. Swing is
// in the places of the notes.
#pragma once
#include "plugin_sound.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

class Clip;

namespace bounce {

struct ClipLoops;
struct TrackOfClips;

struct PlayedNote {
	int key = 0;
	int velocity = 0;
	double at = 0;     ///< In quarter notes from the clip's start
	double length = 0;
	bool operator==(PlayedNote const&) const = default;
};

/// A clip of a synth track as notes for the plugin.
struct ClipNotes {
	std::vector<std::string> why;  ///< What stands against it, each a sentence's end after "since"; empty: nothing
	Plugin plugin = Plugin::DELUQ;
	std::string synth;             ///< The plugin's name for the synth it plays
	std::string state;             ///< The plugin's, with this clip's sound
	std::array<float, kPluginKnobs> knobs{};
	std::vector<PlayedNote> notes; ///< By time, then by key
	double beats = 0;              ///< Until they come round
};
/// Of a clip of the current song, freshly loaded.
ClipNotes notesOf(Clip& clip);

/// How a track comes into the set.
struct AsNotes {
	std::vector<std::string> why; ///< Why it is audio; empty: it is notes
	ClipNotes const* sound = nullptr; ///< The one that all its clips have, if it is notes
	[[nodiscard]] explicit operator bool() const { return sound != nullptr; }
};
/// Of a track with a loop at least.
AsNotes asNotes(ClipLoops const& loops, TrackOfClips const& track);

} // namespace bounce
