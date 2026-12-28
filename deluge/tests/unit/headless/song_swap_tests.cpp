// A song loaded while another plays (load_song_ui.cpp): before it is read, what of the playing song won't sound again is
// deleted, to make room (Song::deleteSoundsWhichWontSound(), engine patch 0022).
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "hid/button.h"
#include "host_audio.h"
#include "model/output.h"
#include "serial_test_peer.h"
#include <functional>

using namespace sampled_song;

TEST_GROUP(SongSwap) {
	void teardown() override {
		if (currentSong != nullptr && playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
};

// A track with two clips, both stopped: the one it played last, and another, chosen since (its pad pressed in the song
// view), which the knobs control and so is kept. The track must be kept with it. It was deleted with the first clip:
// the firmware froze with E470, or without that check used the deleted track.
TEST(SongSwap, ATrackIsKeptWhileAClipOfItIs) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const wav = putWav("SWAP", 0.5, sine(300));
	std::string text = SongFile()
	                       .audioClip(wav, 0, 22050, 192)
	                       .audioClip(wav, 0, 22050, 192, "", "", false)
	                       .audioClip(wav, 0, 22050, 192, "", "", false)
	                       .text();
	// The third clip on the second's track
	std::string const third = "trackName=\"AUDIO3\"";
	text.replace(text.find(third), third.size(), "trackName=\"AUDIO2\"");
	writeCardFile("SONGS/SWAP.XML", text.data(), text.size());
	loadSong("SONGS/SWAP.XML");
	Clip* const first = currentSong->sessionClips.getClipAtIndex(1);
	Clip* const second = currentSong->sessionClips.getClipAtIndex(2);
	POINTERS_EQUAL(first->output, second->output);
	Output* const track = first->output;
	Clip* const lastPlayed = track->getActiveClip();
	CHECK(lastPlayed == first || lastPlayed == second);
	Clip* const chosen = lastPlayed == first ? second : first;
	changeRootUI(&sessionView);
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.05);
	view.setActiveModControllableTimelineCounter(chosen);
	POINTERS_EQUAL(chosen, view.activeModControllableModelStack.getTimelineCounterAllowNull());

	currentSong->deleteSoundsWhichWontSound();

	bool chosenThere = false;
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		chosenThere |= currentSong->sessionClips.getClipAtIndex(i) == chosen;
	}
	CHECK(chosenThere);
	bool trackThere = false;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		trackThere |= output == track;
	}
	CHECK(trackThere);
	playbackHandler.endPlayback();
	loadSong("SONGS/SWAP.XML");
}

// With too little memory for both songs (engine patch 0089), a failed load can leave the playing song with one less clip on a
// track, and a macro pointing at the deleted clip.
TEST(SongSwap, AFailedLoadClearsOnlyThePrunedClipsLaunchMacro) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	mountTheCard();
	std::string text = SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}})).text();
	auto const start = text.find("<instrumentClip ");
	auto const end = text.find("</sessionClips>");
	CHECK(start != std::string::npos && end != std::string::npos);
	std::string inactive = text.substr(start, end - start);
	std::string const on = "isPlaying=\"1\"";
	inactive.replace(inactive.find(on), on.size(), "isPlaying=\"0\"");
	text.insert(end, inactive);
	writeCardFile("SONGS/SWAPMACRO.XML", text.data(), text.size());
	loadSong("SONGS/SWAPMACRO.XML");
	Song* const playing = currentSong;
	LONGS_EQUAL(2, playing->sessionClips.getNumElements());
	Clip* const kept = playing->sessionClips.getClipAtIndex(0);
	Clip* const pruned = playing->sessionClips.getClipAtIndex(1);
	POINTERS_EQUAL(kept->output, pruned->output);
	playing->sessionMacros[0] = {.kind = CLIP_LAUNCH, .clip = pruned};
	playing->sessionMacros[1] = {.kind = CLIP_LAUNCH, .clip = kept};

	std::string broken = SongFile().audioClip("", 0, 0, 384).text();
	std::string const track = "trackName=\"AUDIO1\"";
	broken.replace(broken.find(track), track.size(), "trackName=\"NOBODY\"");
	writeCardFile("SONGS/SWAPBAD.XML", broken.data(), broken.size());
	changeRootUI(&sessionView);
	playbackHandler.setupPlaybackUsingInternalClock();
	view.setActiveModControllableTimelineCounter(kept);
	CHECK(kept->isActiveOnOutput());
	CHECK_FALSE(pruned->isActiveOnOutput());
	{
		Blocks taken;
		takeAllMemoryBut(1000, taken);
		loadSong("SONGS/SWAPBAD.XML");
	}

	POINTERS_EQUAL(playing, currentSong);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	CHECK(playbackHandler.isEitherClockActive());
	LONGS_EQUAL(1, playing->sessionClips.getNumElements());
	POINTERS_EQUAL(kept, playing->sessionClips.getClipAtIndex(0));
	LONGS_EQUAL(NO_MACRO, playing->sessionMacros[0].kind);
	POINTERS_EQUAL(nullptr, playing->sessionMacros[0].clip);
	LONGS_EQUAL(CLIP_LAUNCH, playing->sessionMacros[1].kind);
	POINTERS_EQUAL(kept, playing->sessionMacros[1].clip);
}

// While the song loaded waits for the playing one's loop to end, no view is open, but the buttons still go to the one
// that was: Shift and Scale, which open the scale menu from the clip view, opened it with no view under it, and the
// firmware's drawing then called itself without end (engine patch 0023).
TEST(SongSwap, AMenuIsNotOpenedWhileTheLoadedSongWaitsToStart) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const wav = putWav("SWAP", 0.5, sine(300));
	std::string const text =
	    SongFile()
	        .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
	        .audioClip(wav, 0, 22050, 384)
	        .text();
	writeCardFile("SONGS/SWAP1.XML", text.data(), text.size());
	writeCardFile("SONGS/SWAP2.XML", text.data(), text.size());
	loadSong("SONGS/SWAP1.XML");
	currentSong->setCurrentClip(currentSong->sessionClips.getClipAtIndex(0));
	changeRootUI(&instrumentClipView);
	CHECK(getCurrentInstrumentClip()->inScaleMode);
	host_main::run(0.05);
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	CHECK(host_audio::start("null"));
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.1);
	static bool pressed;
	static bool loaded;
	static serial_ports::Plug* plug;
	pressed = false;
	loaded = false;
	plug = &pic;
	addOnceTask(
	    [] {
		    loadSongUI.queueLoadNextSongIfAvailable(1);
		    loaded = true;
	    },
	    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	TaskID const presser = addRepeatingTask(
	    [] {
		    if (!pressed && currentUIMode == UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED) {
			    pressed = true;
			    serial_test_peer::press(*plug, uint8_t(deluge::hid::button::SHIFT));
			    serial_test_peer::press(*plug, uint8_t(deluge::hid::button::SCALE_MODE));
			    serial_test_peer::release(*plug, uint8_t(deluge::hid::button::SCALE_MODE));
			    serial_test_peer::release(*plug, uint8_t(deluge::hid::button::SHIFT));
		    }
	    },
	    50, 0.001, 0.001, 0.01, "press", RESOURCE_NONE);
	for (int i = 0; i < 500 && !loaded; i++) {
		host_main::run(0.01);
	}
	removeTask(presser);
	host_main::run(0.1);
	playbackHandler.endPlayback();
	host_audio::stop();
	CHECK(pressed);
	CHECK(loaded);
	CHECK(getCurrentUI() == getRootUI());
}
