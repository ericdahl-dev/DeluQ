// A song's tempo, saved and loaded, is the same tempo: in the clock and in the tempo's parameter, which holds it in
// hundredths of a BPM for automation and sets the clock when the arranger plays. Found by the wild session
// (wild_session_tests.cpp). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "modulation/params/param.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"

using namespace sampled_song;

namespace {
/// The tempo's parameter: hundredths of a BPM.
int32_t hundredths() {
	return static_cast<int32_t>(currentSong->paramManager.getUnpatchedParamSet()
	                                ->getClipValueStorage(deluge::modulation::params::UNPATCHED_TEMPO)
	                                ->getUnclampedValue());
}
} // namespace

TEST_GROUP(TempoKept){};

// 195 BPM is 565.38... samples a tick, which as a float is 194.99998 BPM: cut to hundredths that was 194.99.
TEST(TempoKept, ATempoSavedAndLoadedIsTheSameInItsParameter) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	for (int const bpm : {195, 95, 120, 133}) {
		loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}), 96));
		currentSong->setBPM(static_cast<float>(bpm), true);
		LONGS_EQUAL(bpm * 100, hundredths());
		saveAndLoadAgain();
		LONGS_EQUAL(bpm * 100, hundredths());
	}
}

// The arranger sets the clock from the parameter where they differ: a hundredth of a BPM slower than the song was saved.
TEST(TempoKept, ALoadedSongPlaysInTheArrangerAtTheTempoItWasSavedAt) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}), 96));
	currentSong->setBPM(195, true);
	uint64_t const saved = currentSong->timePerTimerTickBig;
	saveAndLoadAgain();
	{
		Playing playing(true);
		playing.render(0.3);
		double const drift = std::abs(static_cast<double>(currentSong->timePerTimerTickBig) - static_cast<double>(saved))
		                     / static_cast<double>(saved);
		CHECK_TEXT(drift < 1e-6, "the arranger plays the loaded song at another tempo");
	}
}
