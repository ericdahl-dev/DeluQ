// The card's song, as the headless tests load it, and the run lengths they read from the environment.
#pragma once
#include "CppUTest/TestHarness.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "model/song/song.h"
#include "storage/storage_manager.h"
#include <cstdlib>

extern Song* currentSong;

// Loads the card's song SONGS/HEADLESS.XML as a song chosen in the load-song UI is.
inline void loadHeadlessSong() {
	CHECK(StorageManager::initSD() == Error::NONE);
	currentSong->setSongFullPath("SONGS/HEADLESS.XML");
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
}

// A length in seconds from the environment variable, or otherwise if it isn't set.
inline double envSeconds(char const* name, double otherwise) {
	char const* value = std::getenv(name);
	return value != nullptr ? std::atof(value) : otherwise;
}

// Whether the environment variable is set to 1.
inline bool envFlag(char const* name) {
	char const* value = std::getenv(name);
	return value != nullptr && value[0] == '1' && value[1] == '\0';
}
