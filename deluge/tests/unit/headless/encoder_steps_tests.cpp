// The vertical encoder turned fast: the firmware hands a view all the detents since it last looked as one offset, so more
// than 1 at once (engine patch 0017). What is dragged with it moves a place for each. And the save and load screens'
// backspace while the card is being read (engine patch 0021).
#include "sampled_song.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/encoders.h"
#include "hid/matrix/pad.h"
#include "instruments.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/output.h"
#include "serial_test_peer.h"
#include <memory>
#include <optional>
#include <vector>

extern bool sdRoutineLock;

using namespace sampled_song;

namespace {
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
/// The on-screen keyboard's place in the name typed.
struct Typed : deluge::gui::QwertyUI {
	static int16_t& position() { return enteredTextEditPos; }
};
} // namespace

TEST_GROUP(FastVerticalEncoder) {
	std::optional<serial_ports::Plug> pic;
	void teardown() override { pic.reset(); }

	/// Four audio clips, each on a track of its own.
	void loadFourTracks() {
		std::string const wav = putWav("ENCSTEPS", 0.5, sine(300));
		SongFile song;
		for (int i = 0; i < 4; i++) {
			song.audioClip(wav, 0, 22050, 192);
		}
		loadSong(song);
		plugIn();
	}
	void plugIn() {
		host_main::run(0.05);
		pic.emplace(serial_ports::Item::pic);
		serial_test_peer::drainAll(*pic, UART_ITEM_PIC);
	}
	void hold(int x, int y) {
		CHECK_EQUAL(1, serial_test_peer::press(*pic, Pad(x, y).toChar()));
		host_main::run(0.03);
	}
	void letGo(int x, int y) {
		serial_test_peer::release(*pic, Pad(x, y).toChar());
		host_main::run(0.03);
	}
	/// This many detents turned before the firmware looks.
	static void turn(int detents) {
		deluge::hid::encoders::scrollY.restore(detents);
		host_main::run(0.03);
	}
};

TEST(FastVerticalEncoder, AHeldClipMovesAPlaceForEachDetentAndNoFurtherThanTheEnds) {
	if (noCard()) {
		return;
	}
	loadFourTracks();
	auto& clips = currentSong->sessionClips;
	CHECK_EQUAL(4, clips.getNumElements());
	std::vector<Clip*> was;
	for (int i = 0; i < 4; i++) {
		was.push_back(clips.getClipAtIndex(i));
	}
	auto const inOrder = [&clips, &was](std::vector<int> const& order) {
		for (int i = 0; i < 4; i++) {
			POINTERS_EQUAL(was[order[i]], clips.getClipAtIndex(i));
		}
	};
	currentSong->songViewYScroll = 0;
	hold(3, 1); // the second clip
	CHECK_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	turn(2);
	inOrder({0, 2, 3, 1});
	turn(2); // it is the last
	inOrder({0, 2, 3, 1});
	turn(-2);
	inOrder({0, 1, 2, 3});
	turn(-5);
	inOrder({1, 0, 2, 3});
	turn(5);
	inOrder({0, 2, 3, 1});
	letGo(3, 1);
}

TEST(FastVerticalEncoder, AHeldTrackInTheArrangerMovesAPlaceForEachDetent) {
	if (noCard()) {
		return;
	}
	loadFourTracks();
	std::vector<Output*> was;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		was.push_back(output);
	}
	CHECK_EQUAL(4, was.size());
	auto const inOrder = [&was](std::vector<int> const& order) {
		Output* output = currentSong->firstOutput;
		for (int const i : order) {
			POINTERS_EQUAL(was[i], output);
			output = output->next;
		}
		POINTERS_EQUAL(nullptr, output);
	};
	currentSong->arrangementYScroll = 0;
	changeRootUI(&arrangerView);
	host_main::run(0.03);
	int const y = 1;
	POINTERS_EQUAL(was[1], arrangerView.outputsOnScreen[y]);
	hold(kDisplayWidth + 1, y);
	CHECK(isUIModeActive(UI_MODE_HOLDING_ARRANGEMENT_ROW_AUDITION));
	turn(2);
	inOrder({0, 2, 3, 1});
	POINTERS_EQUAL(was[1], arrangerView.outputsOnScreen[y]); // still under the pad held
	turn(-3);
	inOrder({1, 0, 2, 3});
	POINTERS_EQUAL(was[1], arrangerView.outputsOnScreen[y]);
	letGo(kDisplayWidth + 1, y);
	changeRootUI(&sessionView);
}

TEST(FastVerticalEncoder, AHeldKitRowMovesAPlaceForEachDetent) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	Song* const booted = currentSong;
	auto world = std::make_unique<Instruments>();
	AudioEngine::audioRoutineLocked = false;
	InstrumentClip* const clip = world->kit_clip;
	while (clip->noteRows.getNumElements() < 4) {
		CHECK(clip->noteRows.insertNoteRowAtIndex(clip->noteRows.getNumElements()) != nullptr);
	}
	for (int i = 0; i < 4; i++) {
		clip->noteRows.getElement(i)->colourOffset = i; // which row it is
	}
	auto const inOrder = [clip](std::vector<int> const& order) {
		for (int i = 0; i < 4; i++) {
			CHECK_EQUAL(order[i], clip->noteRows.getElement(i)->colourOffset);
		}
	};
	currentSong->setCurrentClip(clip);
	clip->yScroll = 0;
	changeRootUI(&instrumentClipView);
	uint32_t const mode = currentUIMode;
	instrumentClipView.lastAuditionedYDisplay = 1;
	currentUIMode = UI_MODE_NONE;
	enterUIMode(UI_MODE_AUDITIONING);
	enterUIMode(UI_MODE_DRAGGING_KIT_NOTEROW);
	instrumentClipView.verticalEncoderAction(2, false);
	inOrder({0, 2, 3, 1});
	CHECK_EQUAL(2, clip->yScroll);
	instrumentClipView.verticalEncoderAction(-3, false);
	inOrder({1, 0, 2, 3});
	CHECK_EQUAL(-1, clip->yScroll);
	currentUIMode = mode;
	AudioEngine::audioRoutineLocked = true;
	world.reset();
	currentSong = booted;
	AudioEngine::audioRoutineLocked = false;
	changeRootUI(&sessionView);
}

// On a Deluge the buttons' task runs while the card is read. A backspace then waits, pressed or held, as the keyboard's
// other keys do: it looks the name up on the card, and one read inside another freezes the firmware (E259).
TEST(FastVerticalEncoder, ABackspaceWaitsForTheCard) {
	if (noCard()) {
		return;
	}
	loadFourTracks();
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
	Typed::position() = 26;
	int const x = 14;
	int const y = kQwertyHomeRow + 2;
	auto const left = [] { return int(Typed::position()); };
	auto const wait = [] { // the UI's timers count the samples played, and nothing plays
		for (int i = 0; i < 20; i++) {
			host_main::run(0.01);
			AudioEngine::audioSampleTimer += 2205;
		}
	};
	sdRoutineLock = true;
	hold(x, y);
	CHECK_EQUAL(26, left());
	sdRoutineLock = false;
	host_main::run(0.03);
	CHECK_EQUAL(25, left());
	wait(); // held: it repeats
	int const repeated = left();
	CHECK(repeated < 25);
	sdRoutineLock = true;
	wait();
	int const whileLocked = left();
	sdRoutineLock = false;
	CHECK_EQUAL(repeated, whileLocked);
	wait();
	CHECK(left() < repeated);
	letGo(x, y);
	saveSongUI.close();
}
