// Shift and Scale in a clip's view: the menu of scales (engine patch 0043).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/context_menu/context_menu.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/melodic_instrument.h"
#include "serial_test_peer.h"

using namespace sampled_song;

namespace {
constexpr int kAudition = kDisplayWidth + 1; // the column of the audition pads
}

TEST_GROUP(ScaleMenu) {
	void teardown() override {
		if (currentSong != nullptr) {
			changeRootUI(&sessionView);
		}
	}
};

TEST(ScaleMenu, ItDoesNotOpenOverAHeldNoteWhichStopsAsItIsLetGo) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
	auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
	CHECK(clip->inScaleMode);
	currentSong->setCurrentClip(clip);
	changeRootUI(&instrumentClipView);
	auto& synth = static_cast<MelodicInstrument&>(*clip->output);
	serial_ports::Plug pic(serial_ports::Item::pic);
	auto const run = [&pic] {
		for (int i = 0; i < 6; i++) {
			serial_test_peer::drainAll(pic, UART_ITEM_PIC);
			serial_test_peer::drainAll(pic, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	};
	using namespace deluge::hid::button;
	auto const press = [&](Button button) {
		serial_test_peer::press(pic, static_cast<uint8_t>(button));
		run();
	};
	auto const release = [&](Button button) {
		serial_test_peer::release(pic, static_cast<uint8_t>(button));
		run();
	};
	run();

	getCurrentUI()->padAction(kAudition, 3, 127);
	run();
	CHECK(!synth.notesAuditioned.empty());
	press(SHIFT);
	press(SCALE_MODE);
	release(SCALE_MODE);
	release(SHIFT);
	getCurrentUI()->padAction(kAudition, 3, 0);
	run();
	CHECK_TEXT(synth.notesAuditioned.empty(), "the note let go sounds on");
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());

	// With nothing held it opens, and Back leaves it.
	press(SHIFT);
	press(SCALE_MODE);
	release(SCALE_MODE);
	release(SHIFT);
	CHECK(getCurrentUI() != &instrumentClipView);
	press(BACK);
	release(BACK);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}
