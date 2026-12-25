// Tracks are armed for recording with Record held and their mute pads, in the arranger and in the views that show its
// tracks: its automation view and the performance view. It lasts while Record is held (engine patch 0040).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/views/arranger_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/performance_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/output.h"
#include "serial_test_peer.h"

using namespace sampled_song;

TEST_GROUP(RecordArming){};

TEST(RecordArming, LettingGoOfRecordEndsItInEveryViewOfTheArrangersTracks) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	serial_ports::Plug pic(serial_ports::Item::pic);
	auto const record = static_cast<uint8_t>(deluge::hid::button::RECORD);
	auto const run = [&pic] {
		for (int i = 0; i < 10; i++) {
			serial_test_peer::drainAll(pic, UART_ITEM_PIC);
			host_main::run(0.01);
		}
	};
	struct Shown {
		char const* name;
		RootUI* view;
	};
	for (Shown const shown : {Shown{"arranger", &arrangerView}, Shown{"automation", &automationView},
	                          Shown{"performance", &performanceView}}) {
		loadSong(SongFile().audioClip(putWav("ARMED", 0.5, sine(300)), 0, 22050, 192));
		currentSong->arrangementYScroll = 0;
		currentSong->lastClipInstanceEnteredStartPos = 0; // in the arranger
		changeRootUI(&arrangerView);
		run();
		automationView.onArrangerView = shown.view == &automationView;
		if (shown.view != &arrangerView) {
			changeRootUI(shown.view);
			run();
		}
		POINTERS_EQUAL_TEXT(shown.view, getRootUI(), shown.name);
		Output* const track = arrangerView.outputsOnScreen[0];
		CHECK_TEXT(track != nullptr, shown.name);
		bool const was = track->armedForRecording;

		serial_test_peer::press(pic, record);
		run();
		CHECK_TEXT(Buttons::isButtonPressed(deluge::hid::button::RECORD), shown.name);
		getCurrentUI()->padAction(kDisplayWidth, 0, 127);
		getCurrentUI()->padAction(kDisplayWidth, 0, 0);
		CHECK_EQUAL_TEXT(!was, track->armedForRecording, shown.name);
		LONGS_EQUAL_TEXT(UI_MODE_VIEWING_RECORD_ARMING, currentUIMode, shown.name);
		serial_test_peer::release(pic, record);
		run();
		LONGS_EQUAL_TEXT(UI_MODE_NONE, currentUIMode, shown.name);
	}
	automationView.onArrangerView = false;
	currentSong->lastClipInstanceEnteredStartPos = -1;
	changeRootUI(&sessionView);
	host_main::run(0.1);
}
