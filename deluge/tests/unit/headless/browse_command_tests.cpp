// The Push's Browse (command_path::BrowseTrack; docs/push2-ux-spec.md 5.8), from the Push 2 through to the running firmware:
// it opens what the view that is up is about. Needs the card's song (HEADLESS_CARD), which opens in a synth clip.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "gui/ui/browser/sample_browser.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "headless_song.h"
#include "hid/led/pad_leds.h"
#include "host_main.h"
#include "gui/ui/sound_editor.h"
#include "model/clip/instrument_clip.h"
#include "processing/engines/audio_engine.h"
#include "push_on_link.h"
#include "sampled_song.h"
#include "simulated_time.h"
#include <cstdlib>
#include <memory>
#include <optional>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
constexpr uint8_t kBrowse = 111;
constexpr uint8_t kScene = 36;
} // namespace

TEST_GROUP(BrowseByView) {
	std::unique_ptr<PushOnLink> link;
	std::optional<SimulatedTime> time;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0); // The scheduler's tasks, which simulated time needs there
		time.emplace([] {});
		link = std::make_unique<PushOnLink>();
		command_path::install();
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		runFirmware();
		CHECK(getRootUI() == &instrumentClipView);
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		closeAll();
		command_path::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
	}
	void runFirmware(int slices = 5) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	void press(uint8_t cc, bool down) {
		link->fromPush({0xB0, cc, uint8_t(down ? 127 : 0)});
		runFirmware(3);
	}
	void tapBrowse() {
		press(kBrowse, true);
		press(kBrowse, false);
		runFirmware();
	}
	static void closeAll() {
		while (getCurrentUI() != nullptr && getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
	}
};

TEST(BrowseByView, InAClipItOpensTheTracksPresetsAndInSessionTheSongs) {
	if (!ready) {
		return;
	}
	tapBrowse();
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
	CHECK(loadInstrumentPresetUI.outputTypeToLoad == getCurrentClip()->output->type);
	CHECK(isNoUIModeActive());
	closeAll();
	changeRootUI(&sessionView);
	runFirmware();
	tapBrowse();
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
}

// Both at once, before the firmware has read either: a quick tap.
TEST(BrowseByView, AQuickTapDoesTheSame) {
	if (!ready) {
		return;
	}
	link->fromPush({0xB0, kBrowse, 127});
	link->fromPush({0xB0, kBrowse, 0});
	runFirmware();
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
}

// Held, it is the Deluge's LOAD, for what is pressed with it; let go after a while it opens nothing.
TEST(BrowseByView, HeldForLongItOpensNothing) {
	if (!ready) {
		return;
	}
	press(kBrowse, true);
	runFirmware(80);
	press(kBrowse, false);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	CHECK(isNoUIModeActive());
}

TEST(BrowseByView, InAnAudioClipItOpensTheSamples) {
	if (!ready || sampled_song::noRealCard()) {
		return;
	}
	sampled_song::mountTheCard();
	sampled_song::loadSong(sampled_song::SongFile().audioClip(sampled_song::putWav("BROWSED2", 0.5, sampled_song::sine(300)), 0, 22050, 192));
	currentSong->setCurrentClip(currentSong->sessionClips.getClipAtIndex(0));
	changeRootUI(&audioClipView);
	runFirmware();
	tapBrowse();
	POINTERS_EQUAL(&sampleBrowser, getCurrentUI());
}
