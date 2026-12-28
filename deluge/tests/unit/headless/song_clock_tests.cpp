// When a sample of the song is heard (song_clock.h): the engine's count of samples, through the Codec ring, on the card
// clock. A synth's note, in simulated time, on a card the test takes the periods of: it is in the period that was said, at
// the time that was said.
#include "sampled_song.h"
#include "card_by_hand.h"
#include "model/clip/instrument_clip.h"
#include "model/voice/voice.h"
#include "simulated_time.h"
#include "song_clock.h"
#include <cmath>
#include <utility>
#include <vector>

using namespace sampled_song;

// audio_engine.cpp's own, which its header doesn't declare: what of the last render is still to go into the ring.
namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

TEST_GROUP(SongClock) {
	bool const atOnce = std::exchange(Voice::soundsAtOnce, true); // as deluq plays
	void teardown() override { Voice::soundsAtOnce = atOnce; }
};

TEST(SongClock, ANoteIsHeardWhenItSays) {
	mountTheCard();
	loadSong(SongFile(120).synth("type=\"saw\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"", "", SongFile::row(60, {{0, 24}})));
	// In simulated time the card's periods come as the engine idles, up to its longest sleep late (host_main.cpp): so may
	// every reading be.
	constexpr double kLate = 0.00018;
	std::vector<int32_t> heard;
	std::vector<int64_t> takenAt; // each period's
	{
		CardByHand card;
		uint64_t const first = host_audio::framesTaken();
		SimulatedTime time([&] {
			card.takePeriod(&heard);
			takenAt.push_back(host_audio::clockNow());
		});
		CHECK_FALSE(song_clock::latency().has_value());
		time.run(0.5);
		auto const latency = song_clock::latency();
		CHECK(latency.has_value());
		// From a render to the output: a ring, less what the card has taken since, and what is rendered and waits for room in
		// the ring, which every other period is one of the card's (renders are of two). No card has any more in it here.
		auto const waiting = AudioEngine::renderingBufferOutputEnd - AudioEngine::renderingBufferOutputPos;
		CHECK(waiting <= 32);
		CHECK(*latency > (32 + waiting) / kRate);
		CHECK(*latency < (128 + waiting) / kRate + kLate);

		currentSong->lastClipInstanceEnteredStartPos = -1;
		playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
		uint32_t const tick = (uint32_t)(playbackHandler.timeNextTimerTickBig >> 32); // the note's
		uint64_t const frame = song_clock::frameOf(tick);
		auto const at = song_clock::heardAt(tick);
		CHECK(at.has_value());
		size_t const from = heard.size() / 2;
		time.run(0.1);
		size_t loud = from;
		while (loud < heard.size() / 2 && std::abs(heard[loud * 2]) < 1 << 20) { // over the dither
			loud++;
		}
		CHECK(loud < heard.size() / 2);
		int const late = (int)(loud - (size_t)(frame - first)); // the saw takes some samples to be that loud
		printf("latency %.3f ms; the note is %d samples after its tick; the period it is in %.3f ms after the time said\n", *latency * 1e3, late,
		       (double)(takenAt[loud / 32] - *at) * 1e-6);
		CHECK(late >= 0);
		CHECK(late <= 40);
		// The period is taken once all of it is played: up to its length after the frame.
		CHECK(takenAt[(size_t)(frame - first) / 32] >= *at - (int64_t)(kLate * 1e9));
		CHECK(takenAt[(size_t)(frame - first) / 32] <= *at + (int64_t)((32 / kRate + kLate) * 1e9));
		playbackHandler.endPlayback();
	}
	CHECK_FALSE(song_clock::latency().has_value()); // the card is gone
}
