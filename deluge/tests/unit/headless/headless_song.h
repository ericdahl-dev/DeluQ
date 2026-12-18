// The card's song, as the headless tests load it, and the run lengths they read from the environment (headless_env.h).
#pragma once
#include "CppUTest/TestHarness.h"
#include "deluq_instance.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "headless_env.h"
#include "model/song/song.h"
#include "storage/storage_manager.h"

extern Song* currentSong;

// Loads the card's song SONGS/HEADLESS.XML as a song chosen in the load-song UI is.
inline void loadHeadlessSong() {
	CHECK(deluq::loadCardSong());
}
