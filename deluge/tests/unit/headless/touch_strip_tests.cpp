// The Push 2's touch strip in the running firmware (docs/push2-ux-spec.md 7.3): the strip's MIDI through the surface
// link, and the Command path's task on the firmware's scheduler (command_path_engine.h). In Note view the instrument of
// the clip that is up is bent as a MIDI keyboard's pitch wheel bends it: X_PITCH_BEND in its expression parameters, which
// the voices scale by the sound's main bend range (model/voice/voice.cpp, BEND_RANGE_MAIN), and back to none on
// release. Outside it a swipe turns the Y encoder, and the task says where the view is among its rows.
// Push 2 doc, "2.10 Touch Strip": touched is note on 12, velocity 127, released 0; the position pitch bend, 0xE0, low
// 7 bits first, 0 the bottom to 16320 the top (0x40 0x7F). Needs the card (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "headless_song.h"
#include "instruments.h"
#include "note_repeat.h"
#include "note_repeat_engine.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "hid/led/pad_leds.h"
#include "model/clip/instrument_clip.h"
#include "modulation/params/param_manager.h"
#include "modulation/params/param_set.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "surface_link.h"
#include <climits>
#include <cstdlib>
#include <memory>

namespace {
struct SilentPush : surface::Push2Io {
	void send(surface::MidiMessage /*message*/) override {}
	void sendSysex(std::span<uint8_t const> /*message*/) override {}
};
constexpr int kTop = 16320;
} // namespace

TEST_GROUP(TouchStripInTheFirmware) {
	SilentPush push;
	std::unique_ptr<surface::Link> link;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		link = std::make_unique<surface::Link>(push);
		note_repeat::install(); // Says whether the firmware is in Note view
		command_path::install();
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		command_path::uninstall();
		note_repeat::uninstall();
		link.reset();
	}
	/// What the Push 2 sent played on the link, then the firmware run a while: its tasks take it.
	void send(surface::MidiMessage message) {
		link->fromPush(message);
		runFirmware();
	}
	void runFirmware() {
		for (int i = 0; i < 10; i++) {
			link->pump();
			host_main::run(0.01);
			note_repeat::poll();
			command_path::poll();
		}
		link->pump();
	}
	void touch(bool on) { send({0x90, 12, uint8_t(on ? 127 : 0)}); }
	void at(int position) { send({0xE0, uint8_t(position & 0x7F), uint8_t(position >> 7)}); }
	/// The card's song in its synth clip's view.
	void openClipView() {
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		runFirmware();
		CHECK(getRootUI() == &instrumentClipView);
	}
	/// The clip view, then Note view, entered with the Push 2's Note button (CC 50).
	void openNoteView() {
		openClipView();
		send({0xB0, 50, 127});
		send({0xB0, 50, 0});
		CHECK(getRootUI() == &deluge::gui::keyboardScreen);
		CHECK(note_repeat::surfaceRepeater().inNoteView());
	}
	/// The synth's pitch bend as it stands: X_PITCH_BEND in its clip's expression parameters, which a bend makes; none
	/// (0) before that.
	static int32_t synthBend() {
		ExpressionParamSet* expression = getCurrentInstrumentClip()->paramManager.getExpressionParamSet();
		return expression != nullptr ? expression->getExpressionValue(X_PITCH_BEND) : 0;
	}
};

// In Note view the strip at the top bends the synth all the way up: the 14-bit value less the center, as a 32-bit
// parameter value, (16320 - 8192) << 18 = 0x7F000000, the same a MIDI keyboard's pitch wheel at the top gives
// (MelodicInstrument::receivedPitchBend()); the bottom, 0, is -8192 << 18, the least there is. Letting go puts it back
// to none.
TEST(TouchStripInTheFirmware, InNoteViewTheStripBendsTheSynthAndLettingGoPutsItBack) {
	if (!ready) {
		return;
	}
	openNoteView();
	touch(true);
	at(kTop);
	CHECK_EQUAL(0x7F000000, synthBend());
	at(0);
	CHECK_EQUAL(INT32_MIN, synthBend());
	touch(false);
	CHECK_EQUAL(0, synthBend());
}

// A kit's drums layout bends every drum, at the kit's main bend range level (Kit::receivedPitchBendForDrum(), as a
// MIDI keyboard's pitch wheel on the kit's channel): the drum keeps the bend's top 8 bits, (16320 - 8192) * 4 >> 8, 127.
// The instrument tests' kit (instruments.h: one sound drum), in a song of its own.
TEST(TouchStripInTheFirmware, InAKitsDrumsLayoutTheStripBendsTheDrums) {
	if (!ready) {
		return;
	}
	Song* const booted = currentSong;
	{
		Instruments world;
		AudioEngine::audioRoutineLocked = false;
		currentSong->setCurrentClip(world.kit_clip);
		setRootUILowLevel(&deluge::gui::keyboardScreen);
		getCurrentUI()->opened();
		runFirmware();
		CHECK(note_repeat::surfaceRepeater().inNoteView());
		touch(true);
		at(kTop);
		CHECK_EQUAL(127, world.drum->lastExpressionInputsReceived[BEND_RANGE_MAIN][X_PITCH_BEND]);
		touch(false);
		CHECK_EQUAL(0, world.drum->lastExpressionInputsReceived[BEND_RANGE_MAIN][X_PITCH_BEND]);
		setRootUILowLevel(&instrumentClipView);
	}
	currentSong = booted;
}

// Outside Note view an eighth of the strip up is one row up, through the Y encoder's detents: the clip's yScroll one
// more. The task says where the view is: a row higher, a row more below and one less above.
TEST(TouchStripInTheFirmware, OutsideNoteViewASwipeScrollsTheClipsRows) {
	if (!ready) {
		return;
	}
	openClipView();
	auto const before = command_path::says().rows;
	CHECK(before.has_value());
	int32_t const yScroll = getCurrentInstrumentClip()->yScroll;
	touch(true);
	at(0);
	at(2048);
	touch(false);
	CHECK_EQUAL(yScroll + 1, getCurrentInstrumentClip()->yScroll);
	auto const after = command_path::says().rows;
	CHECK(after.has_value());
	CHECK_EQUAL(before->below + 1, after->below);
	CHECK_EQUAL(before->above - 1, after->above);
}

// The engine stopped cleanly with the bend held (Link::stop()): the center is asked for, so the sound isn't left bent.
TEST(TouchStripInTheFirmware, StoppingWithTheBendHeldAsksForTheCenter) {
	if (!ready) {
		return;
	}
	openNoteView();
	touch(true);
	at(kTop);
	link->stop();
	command_path::poll();
	CHECK_EQUAL(0, synthBend());
}

// The clip changed with the bend held (Note view stays up, on the kit's drums layout): letting go centers the synth
// that was bent, not the kit now up, whose drums were never bent.
TEST(TouchStripInTheFirmware, LettingGoAfterAClipChangeCentersTheInstrumentThatWasBent) {
	if (!ready) {
		return;
	}
	Song* const booted = currentSong;
	{
		Instruments world;
		AudioEngine::audioRoutineLocked = false;
		currentSong->setCurrentClip(world.synth_clip);
		setRootUILowLevel(&deluge::gui::keyboardScreen);
		getCurrentUI()->opened();
		runFirmware();
		CHECK(note_repeat::surfaceRepeater().inNoteView());
		touch(true);
		at(kTop);
		CHECK_EQUAL(0x7F000000, world.synth_clip->paramManager.getExpressionParamSet()->getExpressionValue(X_PITCH_BEND));
		currentSong->setCurrentClip(world.kit_clip);
		touch(false);
		CHECK_EQUAL(0, world.synth_clip->paramManager.getExpressionParamSet()->getExpressionValue(X_PITCH_BEND));
		CHECK_EQUAL(0, world.drum->lastExpressionInputsReceived[BEND_RANGE_MAIN][X_PITCH_BEND]);
		setRootUILowLevel(&instrumentClipView);
	}
	currentSong = booted;
}

// A bend asked for while the task was uninstalled is dropped by the next install(), not applied then.
TEST(TouchStripInTheFirmware, ABendAskedWhileUninstalledIsDroppedAtInstall) {
	if (!ready) {
		return;
	}
	openNoteView();
	command_path::uninstall();
	touch(true);
	at(kTop);
	command_path::install();
	command_path::poll();
	CHECK_EQUAL(0, synthBend());
}

// A bend held while another song takes this one's place, one that opens in Note view too, as a song started by a MIDI
// "next song" can: the new song isn't bent, however the finger moves, until it has been lifted. Then the strip bends it.
TEST(TouchStripInTheFirmware, ABendHeldWhileASongLoadsLeavesTheNewSongAlone) {
	if (!ready) {
		return;
	}
	openNoteView();
	touch(true);
	at(kTop);
	CHECK_EQUAL(0x7F000000, synthBend());
	link->fromPush({0xE0, 0x00, 0x70}); // moved during the load
	link->pump();
	loadHeadlessSong();
	changeRootUI(&deluge::gui::keyboardScreen);
	at(kTop);
	CHECK_EQUAL(0, synthBend());
	at(4096);
	CHECK_EQUAL(0, synthBend());
	touch(false);
	CHECK_EQUAL(0, synthBend());
	touch(true);
	at(kTop);
	CHECK_EQUAL(0x7F000000, synthBend());
	touch(false);
	CHECK_EQUAL(0, synthBend());
}

// Put down only while the song loads: the same, as the bend is asked for on the song before.
TEST(TouchStripInTheFirmware, ABendBegunWhileASongLoadsLeavesTheNewSongAlone) {
	if (!ready) {
		return;
	}
	openNoteView();
	link->fromPush({0x90, 12, 127});
	link->fromPush({0xE0, 0x40, 0x7F});
	link->pump();
	loadHeadlessSong();
	changeRootUI(&deluge::gui::keyboardScreen);
	command_path::poll();
	CHECK_EQUAL(0, synthBend());
	at(kTop);
	CHECK_EQUAL(0, synthBend());
	touch(false);
	touch(true);
	at(kTop);
	CHECK_EQUAL(0x7F000000, synthBend());
	touch(false);
}
