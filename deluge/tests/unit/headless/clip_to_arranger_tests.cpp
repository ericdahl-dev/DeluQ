// A clip held in the song view and taken to the arranger with the Song button: the arranger then holds an instance of it
// (engine patch 0029).
#include "sampled_song.h"
#include "gui/views/arranger_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/matrix/pad.h"
#include "model/clip/clip.h"
#include "serial_test_peer.h"

using namespace sampled_song;

namespace {
/// Two clips, each on a track of its own, the first row of the song view the first one.
void loadTwoClips() {
	std::string const wav = putWav("TAKEN", 0.5, sine(300));
	loadSong(SongFile().audioClip(wav, 0, 22050, 192).audioClip(wav, 0, 22050, 192));
	currentSong->songViewYScroll = 0;
	currentSong->arrangementYScroll = 0;
	host_main::run(0.05);
}
void press(serial_ports::Plug& pic, uint8_t what) {
	CHECK_EQUAL(1, serial_test_peer::press(pic, what));
	host_main::run(0.03);
}
void letGo(serial_ports::Plug& pic, uint8_t what) {
	serial_test_peer::release(pic, what);
	host_main::run(0.03);
}
uint8_t const kSong = static_cast<uint8_t>(deluge::hid::button::SESSION_VIEW);
} // namespace

TEST_GROUP(ClipToArranger) {
	void teardown() override {
		if (std::getenv("HEADLESS_CARD") != nullptr) {
			currentUIMode = UI_MODE_NONE;
			changeRootUI(&sessionView);
		}
	}
};

// What plays by MIDI Follow then is the clip held. It was the one last touched in the arranger, through a pointer to its
// instance, which another instance put in, or a song loaded since, leaves pointing at anything: the engine crashed at
// the next note or knob.
TEST(ClipToArranger, TheClipHeldIsTheOneSelected) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoClips();
	Clip* const taken = currentSong->sessionClips.getClipAtIndex(0);
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	// An instance of the other clip, made and let go in the arranger
	changeRootUI(&arrangerView);
	host_main::run(0.03);
	int row = 0;
	while (currentSong->getOutputFromIndex(row) == taken->output) {
		row++;
	}
	press(pic, Pad(0, row).toChar());
	POINTERS_EQUAL(currentSong->sessionClips.getClipAtIndex(1), arrangerView.getClipForSelection());
	letGo(pic, Pad(0, row).toChar());
	changeRootUI(&sessionView);
	host_main::run(0.03);

	press(pic, Pad(3, 0).toChar());
	CHECK_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	press(pic, kSong);
	CHECK_EQUAL(UI_MODE_HOLDING_ARRANGEMENT_ROW, currentUIMode);
	POINTERS_EQUAL(taken, arrangerView.getClipForSelection());
	letGo(pic, kSong);
	letGo(pic, Pad(3, 0).toChar());
}

// The clip's row scrolled out of the song's list while it is held: there is nothing to take.
TEST(ClipToArranger, WithNoClipUnderThePadNothingIsTaken) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoClips();
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	press(pic, Pad(3, 1).toChar());
	CHECK_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	currentSong->songViewYScroll = 5;
	press(pic, kSong);
	POINTERS_EQUAL(&sessionView, getRootUI());
	letGo(pic, kSong);
	currentSong->songViewYScroll = 0;
	letGo(pic, Pad(3, 1).toChar());
}
