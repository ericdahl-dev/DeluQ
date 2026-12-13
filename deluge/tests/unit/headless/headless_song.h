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

// Whether the environment variable is set to 1, or not set to 0: unset or empty, otherwise.
inline bool envFlagOr(char const* name, bool otherwise) {
	char const* value = std::getenv(name);
	if (value == nullptr || value[0] == '\0') {
		return otherwise;
	}
	return envFlag(name);
}

// Whether the headless session publishes to the HDMI kiosk: unless HEADLESS_HDMI_MIRROR=0 (Eric, 2026-12-13, 1eik2uul).
inline bool hdmiMirrorWanted() {
	return envFlagOr("HEADLESS_HDMI_MIRROR", true);
}

// Whether the Push 2 talks MIDI with the surface: when it is the surface (HEADLESS_PUSH2_DISPLAY=1), unless
// HEADLESS_PUSH2_MIDI=0 (quut810b).
inline bool push2MidiWanted() {
	return envFlag("HEADLESS_PUSH2_DISPLAY") && envFlagOr("HEADLESS_PUSH2_MIDI", true);
}
