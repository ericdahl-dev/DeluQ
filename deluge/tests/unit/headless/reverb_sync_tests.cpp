// The reverb's sidechain sync, saved with a song and loaded again (engine patch 0052). It was written as it is and read as
// if converted, as the song's other syncs are, so it got a step longer each time: an 8th, a quarter, a half, a whole.
#include "sampled_song.h"
#include "processing/engines/audio_engine.h"

using namespace sampled_song;

TEST_GROUP(ReverbSync) {
	void teardown() override { AudioEngine::reverbSidechainVolume = -1; }
};

TEST(ReverbSync, StaysAsItWasHoweverOftenTheSongIsSavedAndLoaded) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	for (double const bpm : {60.0, 120.0, 180.0}) { // the tempo moves inputTickMagnitude, which the conversion goes by
		loadSong(SongFile(bpm).synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
		host_main::run(0.1);
		AudioEngine::reverbSidechainVolume = 1 << 29; // by hand: on automatic the engine sets the sync itself
		for (SyncLevel const sync : {SYNC_LEVEL_8TH, SYNC_LEVEL_16TH, SYNC_LEVEL_NONE}) {
			AudioEngine::reverbSidechain.syncLevel = sync;
			for (int times = 0; times < 3; times++) {
				saveAndLoadAgain();
				host_main::run(0.1);
				LONGS_EQUAL(sync, AudioEngine::reverbSidechain.syncLevel);
			}
		}
	}
}
