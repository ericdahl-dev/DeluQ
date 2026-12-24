// A song just loaded into the song view has no current clip until one is opened, and the arranger's automation view is a
// press of Clip away (engine patch 0026).
#include "sampled_song.h"
#include "gui/views/arranger_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "serial_test_peer.h"

using namespace sampled_song;

TEST_GROUP(NoCurrentClip){};

TEST(NoCurrentClip, ClipInTheArrangerOpensItsAutomation) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadSong(SongFile().audioClip(putWav("NOCLIP", 0.5, sine(300)), 0, 22050, 192));
	currentSong->setCurrentClip(nullptr);
	changeRootUI(&arrangerView);
	host_main::run(0.1);
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	serial_test_peer::press(pic, static_cast<uint8_t>(deluge::hid::button::CLIP_VIEW));
	serial_test_peer::release(pic, static_cast<uint8_t>(deluge::hid::button::CLIP_VIEW));
	host_main::run(0.2); // its screen drawn
	POINTERS_EQUAL(&automationView, getRootUI());
	automationView.onArrangerView = false;
	changeRootUI(&sessionView);
	host_main::run(0.1);
}
