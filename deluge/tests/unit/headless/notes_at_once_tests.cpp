// Engine patch 0018: when a note's voice is first heard. Upstream leaves out the first render of every voice, so a note
// sounds from the render after the one it starts in and yet ends on time; with Voice::soundsAtOnce it sounds from its own.
#include "sampled_song.h"
#include <utility>

#include "model/voice/voice.h"

using namespace sampled_song;

namespace {
/// The first frame that isn't silent of a song with a square wave's note at its start.
size_t firstHeard(bool atOnce) {
	mountTheCard();
	loadSong(SongFile(120).synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(60, {{0, 96}})));
	bool const was = std::exchange(Voice::soundsAtOnce, atOnce);
	size_t first = 0;
	{
		Playing song;
		song.render(0.1);
		while (first < song.heard.left.size() && song.heard.left[first] == 0) {
			first++;
		}
	}
	Voice::soundsAtOnce = was;
	return first;
}
} // namespace

TEST_GROUP(NotesAtOnce){};

// Renders are 128 frames here, the most the engine does at once, so a render later is 2.9 ms.
TEST(NotesAtOnce, ANoteSoundsARenderSoonerWithIt) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	CHECK_FALSE(Voice::soundsAtOnce); // off unless asked for
	size_t const upstream = firstHeard(false);
	size_t const atOnce = firstHeard(true);
	CHECK(upstream < 256);
	CHECK_EQUAL(128, upstream - atOnce);
}
