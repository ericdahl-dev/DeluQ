// The PIC says when nothing is held any more, and the firmware lets go of what it still has as held: the safeguard for a
// release that was lost. DeluQ's surface says it too (surface_core.h, Core::tick()). Here, what the firmware does with it.
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/matrix/matrix_driver.h"
#include "hid/matrix/pad.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/melodic_instrument.h"
#include "pic_protocol.h"
#include "serial_test_peer.h"

using namespace sampled_song;

TEST_GROUP(NothingHeld){};

TEST(NothingHeld, TheFirmwareLetsGoOfWhatItStillHas) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
	auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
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
	run();
	constexpr int kAudition = kDisplayWidth + 1;
	auto const pad = static_cast<uint8_t>(Pad(kAudition, 3).toChar());
	auto const shift = static_cast<uint8_t>(deluge::hid::button::SHIFT);
	serial_test_peer::press(pic, pad);
	serial_test_peer::press(pic, shift);
	run();
	CHECK(matrixDriver.isPadPressed(kAudition, 3));
	CHECK(Buttons::isShiftButtonPressed());
	CHECK(!synth.notesAuditioned.empty());
	pic.exchange(std::array<uint8_t, 1>{pic_protocol::kNoPresses}, {}); // and no release of either
	run();
	CHECK_FALSE(matrixDriver.isPadPressed(kAudition, 3));
	CHECK_FALSE(Buttons::isShiftButtonPressed());
	CHECK(synth.notesAuditioned.empty());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	changeRootUI(&sessionView);
}
