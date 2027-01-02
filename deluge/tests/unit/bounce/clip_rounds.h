// How long a clip has to play until it comes round to where it began, with everything in it (clip_loops.h): its rows with lengths
// of their own, there and back, notes that play every so many rounds, samples that take turns, swing, an LFO in time with the song, what ducks it.
// And what in it never comes round, in a musician's words: a loop has to leave something of that out.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class Clip;
class SoundDrum;

namespace bounce {

struct Rounds {
	/// A multiple of the clip's own loop, there and back if it plays so. At least a beat: a shorter clip is in its file several times,
	/// so that the rounding of its length to a whole sample is next to nothing.
	int64_t ticks = 0;
	/// What isn't in the loop, or not as the clip plays it, a sentence each without a full stop. Empty: it plays as its loop does.
	std::vector<std::string> notes;
	bool ducked = false;
	bool ducksOthers = false;
};

/// The longest a loop gets to come round, in bars of the song, if the clip itself isn't longer.
constexpr int32_t kMostBarsToComeRound = 64;

/// Of a clip of the current song, playing with these others. drum: one of its kit's, whose loop is as long as the kit's, and of which alone it is told
/// what isn't in it.
Rounds roundsOf(Clip& clip, std::vector<Clip*> const& others, SoundDrum const* drum = nullptr);

/// What of a clip's notes has to come round, in ticks: its own loop first, there and back if it plays so, then its rows' and the rounds of its notes
/// that play every so many times.
std::vector<int64_t> loopsOfNotes(Clip& clip);

} // namespace bounce
