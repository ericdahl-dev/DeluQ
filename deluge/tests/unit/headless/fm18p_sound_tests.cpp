// A Sound played by the hosted engine FM1-8P (engine patch 0019), loaded from the card's Soundtrack preset and rendered by
// the song as the audio routine renders it: its notes go to the hosted engine, and wherever the firmware ends a
// Sound's voices the engine falls silent too. The firmware's paths, by the Sound function they come through:
//   note-off, clip stopped, track muted, clip deleted while it plays  -> the notes' note-offs: release, the tail rings
//   song stop                                                        -> all notes off: release, the tail rings
//   song swap (AudioEngine::killAllVoices), sample and DX7 loads      -> killAllVoices: cut at once
//   preset change, track removed, clip detached, hibernation          -> wontBeRenderedForAWhile: cut, rendering skipped
// These tests call those Sound functions; the clip and song paths above them are the firmware's own, not run here.
// Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "fm18p_hosted.h"
#include "preset_from_the_card.h"
#include <memory>
#include <string>

namespace {
constexpr int kSecond = 345; // blocks of 128 frames

std::string soundtrack() {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, "SYNTHS/FM1-8P/T17 SOUNDTRACK.XML", FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	f_close(&file);
	return text;
}

// A track playing Soundtrack. When it goes, the trap has not fired: no engine was made or freed in the audio routine
// or while rendering.
struct Track {
	uint32_t refusedBefore = hosted::Slot::refusedSets();
	PresetFromTheCard preset{"FM8PSND", soundtrack()};
	Sound& sound() { return *preset.synth; }
	~Track() { LONGS_EQUAL(refusedBefore, hosted::Slot::refusedSets()); }
};
} // namespace

TEST_GROUP(Fm18pSound){};

TEST(Fm18pSound, ANoteGoesToTheEngineAndMakesNoVoice) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Track track;
	CHECK_FALSE(track.sound().hasActiveVoices());
	track.preset.note(true, 60);
	CHECK_TRUE(track.sound().hasActiveVoices());
	LONGS_EQUAL(0, track.sound().numActiveVoices()); // no Deluge Voice
	CHECK_TRUE(track.preset.loudestOf(kSecond / 2) > 0);
	CHECK_FALSE(track.sound().skippingRendering);
}

TEST(Fm18pSound, ANoteOffReleasesAndTheTailRingsOutToSilenceAndRenderingStops) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Track track;
	track.preset.note(true, 60);
	track.preset.loudestOf(kSecond / 2);
	track.preset.note(false, 60);
	CHECK_TRUE(track.sound().hasActiveVoices()); // the release
	CHECK_TRUE(track.preset.loudestOf(kSecond / 10) > 0);
	for (int second = 0; second < 40 && !track.sound().skippingRendering; second++) {
		track.preset.loudestOf(kSecond);
	}
	CHECK_FALSE(track.sound().hasActiveVoices());
	CHECK_TRUE(track.sound().skippingRendering);
	CHECK_TRUE(track.preset.loudestOf(kSecond / 10) == 0);
	// and a new note wakes it
	track.preset.note(true, 64);
	CHECK_TRUE(track.preset.loudestOf(kSecond / 2) > 0);
}

TEST(Fm18pSound, AllNotesOffReleasesEveryNoteAndTheTailRings) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Track track;
	for (int code : {48, 55, 60, 64}) {
		track.preset.note(true, code);
	}
	track.preset.loudestOf(kSecond / 2);
	track.preset.note(false, ALL_NOTES_OFF);
	CHECK_TRUE(track.sound().hasActiveVoices());
	CHECK_TRUE(track.preset.loudestOf(kSecond / 10) > 0); // rings
	for (int second = 0; second < 40 && track.sound().hasActiveVoices(); second++) {
		track.preset.loudestOf(kSecond);
	}
	CHECK_FALSE(track.sound().hasActiveVoices());
}

// A song swap, and the loads that kill a sound's voices: silent at once, while it plays and while it rings
TEST(Fm18pSound, KillAllVoicesCutsTheEngineWhilePlayingAndWhileRinging) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	for (bool ringing : {false, true}) {
		Track track;
		track.preset.note(true, 60);
		track.preset.loudestOf(kSecond / 2);
		if (ringing) {
			track.preset.note(false, 60);
			track.preset.loudestOf(kSecond / 20);
		}
		CHECK_TRUE(track.sound().hasActiveVoices());
		track.sound().killAllVoices();
		CHECK_FALSE(track.sound().hasActiveVoices());
		CHECK_FALSE(track.sound().hosted_.sounding());
	}
}

// A preset change, a removed track, a detached clip: cut, and the Sound agrees that it can stop rendering (the
// firmware freezes with E322 here if it doesn't)
TEST(Fm18pSound, WontBeRenderedForAWhileCutsTheEngineWhilePlayingAndWhileRinging) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	for (bool ringing : {false, true}) {
		Track track;
		track.preset.note(true, 60);
		track.preset.note(true, 67);
		track.preset.loudestOf(kSecond / 2);
		if (ringing) {
			track.preset.note(false, 60);
			track.preset.note(false, 67);
			track.preset.loudestOf(kSecond / 20);
		}
		track.sound().wontBeRenderedForAWhile();
		CHECK_FALSE(track.sound().hasActiveVoices());
		CHECK_TRUE(track.sound().skippingRendering);
	}
}

// Leaving the FM mode with notes on frees the engine; the Sound going away with a note on (the test's end) does too
TEST(Fm18pSound, LeavingTheModeWithNotesOnFreesTheEngine) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Track track;
	track.preset.note(true, 60);
	track.preset.loudestOf(kSecond / 10);
	AudioEngine::audioRoutineLocked = false;
	track.sound().setSynthMode(SynthMode::SUBTRACTIVE, currentSong);
	CHECK_FALSE(track.sound().hosted_);
	track.sound().setSynthMode(SynthMode::FM, currentSong);
	track.sound().hosted_.set(hosted::Kind::FM1_8P);
	AudioEngine::audioRoutineLocked = true;
	CHECK_TRUE(track.sound().hosted_);
	track.preset.note(true, 60);
	CHECK_TRUE(track.preset.loudestOf(kSecond / 2) > 0);
}
