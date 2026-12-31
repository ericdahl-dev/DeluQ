// The Deluge's settings menu, used as from the front panel (Dex nsapv3zr): opened with Shift and the select knob, a
// setting changed, and left with Back, which saves the settings to the Deluge's flash (FlashStorage::writeSettings()).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "gui/menu_item/flash/status.h"
#include "gui/menu_item/horizontal_menu.h"
#include "gui/menu_item/runtime_feature/setting.h"
#include "gui/menu_item/runtime_feature/settings.h"
#include "gui/menu_item/stereo_width.h"
#include "gui/ui/menus.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/display/display.h"
#include "hid/led/pad_leds.h"
#include "host_encoder_pins.h"
#include "serial_test_peer.h"
#include "simulated_time.h"
#include "deluq_instance.h"
#include "host_flash.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "storage/flash_storage.h"
#include "storage/storage_manager.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <thread>
#undef printf

extern Song* currentSong;

// menus.cpp's, which menus.h doesn't declare.
namespace deluge::gui {
extern menu_item::flash::Status flashStatusMenu;
extern menu_item::Submenu resetSettingsSubmenu;
extern menu_item::runtime_feature::Settings runtimeFeatureSettingsMenu;
extern menu_item::HorizontalMenu songMasterMenu;
extern menu_item::StereoWidth stereoWidthMenu;
} // namespace deluge::gui
using deluge::gui::flashStatusMenu;

// runtime_feature/settings.cpp's.
namespace deluge::gui::menu_item::runtime_feature {
extern SettingToggle menuMasterGlue;
extern SettingToggle menuMasterLimiter;
} // namespace deluge::gui::menu_item::runtime_feature

namespace {
/// The front panel, as a hand uses it, with the firmware's main loop running meanwhile. In simulated time, with no sound
/// card playing: the scheduler has all of a step to notice a button in, however busy the machine is, and a step takes no
/// longer than the work in it.
class Hand {
public:
	void press(uint8_t button) {
		serial_test_peer::press(pic_, button);
		time_.run(kStep);
	}
	void release(uint8_t button) {
		serial_test_peer::release(pic_, button);
		time_.run(kStep);
	}
	void tap(uint8_t button) {
		press(button);
		release(button);
	}
	/// Lets the screen catch up: it is drawn only while the PIC takes the pads' colors, which nothing else here does.
	void waitForTheScreen() {
		for (int i = 0; i < 5; i++) {
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC_PADS);
			time_.run(0.05);
		}
	}
	void turnSelect(int detents) {
		for (int i = 0; i < std::abs(detents); i++) {
			host_encoder_pins::turn(front_panel::Encoder::SELECT, detents > 0 ? 1 : -1);
			time_.run(kStep);
		}
	}
	/// Shift + the select knob's push, from a view.
	void openSettings() {
		press(deluge::hid::button::SHIFT);
		tap(deluge::hid::button::SELECT_ENC);
		release(deluge::hid::button::SHIFT);
	}
	/// From the settings menu: PLAY CURSOR (flash::Status), opened. Its options are Fast, Disabled and Slow.
	void openPlayCursor() {
		for (int i = 0; i < 20 && soundEditor.getCurrentMenuItem() == &settingsRootMenu; i++) {
			tap(deluge::hid::button::SELECT_ENC);
			if (soundEditor.getCurrentMenuItem() == &flashStatusMenu) {
				return;
			}
			if (soundEditor.getCurrentMenuItem() != &settingsRootMenu) {
				tap(deluge::hid::button::BACK);
			}
			turnSelect(1);
		}
	}

private:
	/// Long enough for the scheduler to read the button, or the four pin changes of a detent, and act on it.
	static constexpr double kStep = 0.012;
	serial_ports::Plug pic_{serial_ports::Item::pic};
	SimulatedTime time_{[] {}};
};

/// Which item of a menu is selected, which the menu keeps to itself.
struct Selected : deluge::gui::menu_item::Submenu {
	static MenuItem* in(Submenu& menu) {
		auto const current = menu.*(&Selected::current_item_);
		return current == (menu.*(&Selected::items)).end() ? nullptr : *current;
	}
};

/// Turns the select knob to an item of the open menu.
void turnTo(Hand& hand, MenuItem* item) {
	auto* const menu = static_cast<deluge::gui::menu_item::Submenu*>(soundEditor.getCurrentMenuItem());
	for (int i = 0; i < 60 && Selected::in(*menu) != item; i++) {
		hand.turnSelect(1);
	}
	POINTERS_EQUAL(item, Selected::in(*menu));
}

/// Goes through the open menu and every menu in it, and turns each setting this many detents. Not into RESET SETTINGS.
/// Returns how many items it opened or toggled.
int turnEverySetting(Hand& hand, int detents) {
	auto* const menu = static_cast<deluge::gui::menu_item::Submenu*>(soundEditor.getCurrentMenuItem());
	std::set<MenuItem*> seen;
	int opened = 0;
	while (true) {
		MenuItem* const item = Selected::in(*menu);
		if (item == nullptr || !seen.insert(item).second) {
			return opened; // the end of the menu, where the knob turns no further (or, on seven segments, round again)
		}
		if (item != &deluge::gui::resetSettingsSubmenu) {
			opened++;
			hand.tap(deluge::hid::button::SELECT_ENC); // opens it, or turns a switch over
			MenuItem* const now = soundEditor.getCurrentMenuItem();
			if (getCurrentUI() == &soundEditor && now != menu && now != item) {
				return opened; // the push went back up instead, as on the voice count
			}
			if (now == item && item->isSubmenu()) {
				opened += turnEverySetting(hand, detents);
			}
			else if (now != menu) {
				hand.turnSelect(detents);
			}
			for (int i = 0; i < 5 && (getCurrentUI() != &soundEditor || soundEditor.getCurrentMenuItem() != menu); i++) {
				hand.tap(deluge::hid::button::BACK);
			}
			CHECK(getCurrentUI() == &soundEditor);
			POINTERS_EQUAL(menu, soundEditor.getCurrentMenuItem());
		}
		hand.turnSelect(1);
	}
}

/// The settings file a child test starts with (SettingsRestart).
constexpr char const* kChildSettings = "DELUQ_TEST_CHILD_SETTINGS";

/// A folder of the test's own, gone with it.
class Scratch {
public:
	Scratch() {
		char name[] = "/tmp/deluq-settings-XXXXXX";
		CHECK(mkdtemp(name) != nullptr);
		folder_ = name;
	}
	~Scratch() { std::filesystem::remove_all(folder_); }
	Scratch(Scratch const&) = delete;
	Scratch& operator=(Scratch const&) = delete;
	std::string settings() const { return folder_ + "/settings.flash"; }
	std::string card() const { return folder_ + "/card.img"; }

private:
	std::string folder_;
};

/// Runs one SettingsRestartChild test in this program started afresh, with the scratch folder's settings file and its
/// own copy of the card image: whether it passed. What it printed if it didn't.
bool startAgain(char const* test, Scratch const& scratch) {
	namespace fs = std::filesystem;
	if (!fs::exists(scratch.card())) {
		fs::copy_file(std::getenv("HEADLESS_CARD"), scratch.card());
	}
	std::string const command = std::string(kChildSettings) + "='" + scratch.settings() + "' HEADLESS_CARD='"
	                            + scratch.card() + "' '" + fs::read_symlink("/proc/self/exe").string()
	                            + "' -sg SettingsRestartChild -sn " + test + " 2>&1";
	FILE* const child = popen(command.c_str(), "r");
	std::string said;
	std::array<char, 256> part;
	while (std::fgets(part.data(), part.size(), child) != nullptr) {
		said += part.data();
	}
	bool const passed = pclose(child) == 0 && said.find(" tests, 1 ran, ") != std::string::npos;
	if (!passed) {
		std::fputs(said.c_str(), stdout);
	}
	return passed;
}
} // namespace

TEST_GROUP(SettingsMenu) {
	void setup() override {
		bootOnce();
		changeRootUI(&sessionView);
		host_main::run(0.05);
	}
};

// Leaving the menu ended the engine: the flash's drivers weren't there.
TEST(SettingsMenu, LeavingItLeavesTheEngineRunning) {
	Hand hand;
	hand.openSettings();
	CHECK(getCurrentUI() == &soundEditor);
	POINTERS_EQUAL(&settingsRootMenu, soundEditor.getCurrentMenuItem());
	hand.tap(deluge::hid::button::BACK);
	CHECK(getCurrentUI() == &sessionView);
	auto const calls = host_main::audioRoutineTiming().calls;
	host_main::run(0.1);
	CHECK(host_main::audioRoutineTiming().calls > calls);
}

// A disk that takes half a second to sync the settings' file holds the audio up no more than one that is quick:
// the routine is called on meanwhile.
TEST(SettingsMenu, ASlowDiskHoldsUpNoAudioRoutineCall) {
	Scratch const scratch;
	std::atomic<bool> synced{false};
	host_flash::flash().open({.file = scratch.settings(), .sync = [&synced](int) {
		                          std::this_thread::sleep_for(std::chrono::milliseconds(500));
		                          synced = true;
		                          return 0;
	                          }});
	FlashStorage::writeSettings();
	host_main::resetAudioRoutineTiming();
	host_main::run(0.3);
	CHECK_FALSE(synced); // the disk was at it all along
	CHECK(host_main::audioRoutineTiming().calls > 0);
	CHECK(host_main::audioRoutineTiming().longestGapSeconds < 0.25);
	host_flash::flash().close();
	CHECK(synced);
}

// The settings over a restart of the engine, each start a process of its own: this program again, running one of the
// SettingsRestartChild tests below on a card image and a settings file of the test's own.
TEST_GROUP(SettingsRestart) {
	Scratch scratch;
	/// Whether the child test passed.
	bool start(char const* test) {
		return startAgain(test, scratch);
	}
	/// This PC or board has no card image: nothing to start from.
	static bool noCard() { return std::getenv("HEADLESS_CARD") == nullptr; }
};

TEST(SettingsRestart, ASettingChangedInTheMenuIsKept) {
	if (noCard()) {
		return;
	}
	CHECK(start("FindsTheDefaults")); // no file yet
	CHECK_FALSE(std::filesystem::exists(scratch.settings()));
	CHECK(start("ChangesPlayCursorInTheMenu"));
	CHECK(start("FindsPlayCursorChanged"));
}

TEST(SettingsRestart, ADamagedFileStartsWithTheDefaults) {
	if (noCard()) {
		return;
	}
	CHECK(start("ChangesPlayCursorInTheMenu"));
	std::filesystem::resize_file(scratch.settings(), 1000);
	CHECK(start("FindsTheDefaults"));
}

TEST(SettingsRestart, ResetInTheMenuIsKept) {
	if (noCard()) {
		return;
	}
	CHECK(start("ChangesPlayCursorInTheMenu"));
	CHECK(start("ResetsTheSettingsInTheMenu"));
	CHECK(start("FindsTheDefaults"));
}

// The community features, which are on the card.
TEST(SettingsRestart, TheMasterGlueAndLimiterSwitchedOnInTheMenuAreKept) {
	if (noCard()) {
		return;
	}
	CHECK(start("SwitchesTheMasterGlueAndLimiterOn")); // from off
	CHECK(start("FindsTheMasterGlueAndLimiterOn"));
}

// The song's stereo width, from song view, on the Deluge's OLED, which only the instance has.
TEST(SettingsRestart, TheSongsWidthIsInItsMasterMenu) {
	if (noCard()) {
		return;
	}
	CHECK(start("TurnsTheSongsWidthInItsMasterMenu"));
}

// A Deluge loads the song the STARTUP SONG setting says. DeluQ starts with the card's SONGS/HEADLESS.XML whatever it
// says, so no saved setting puts another song (or an empty one) in its place.
TEST(SettingsRestart, TheStartupSongSettingLeavesTheCardsSong) {
	if (noCard()) {
		return;
	}
	CHECK(start("SavesTemplateAsTheStartupSong"));
	CHECK(start("PlaysTheCardsSongAllTheSame"));
}

// Whatever is set in the menu, the next start is one that plays, with its screen: every setting there is turned, up or
// down, and saved.
TEST(SettingsRestart, NoSettingKeepsTheNextStartFromPlaying) {
	if (noCard()) {
		return;
	}
	for (char const* turned : {"TurnsEverySettingUp", "TurnsEverySettingDown"}) {
		CHECK(start(turned));
		CHECK(start("PlaysWithItsScreen"));
	}
}

// What the tests above start. Run any other way they do nothing.
TEST_GROUP(SettingsRestartChild) {
	std::unique_ptr<deluq::Instance> instance;
	/// deluq's instance, with a sound card that plays nothing.
	bool startedByAParent() {
		char const* const file = std::getenv(kChildSettings);
		if (file == nullptr) {
			return false;
		}
		instance = std::make_unique<deluq::Instance>(
		    deluq::Config{.soundCard = {.open = [](std::string&) { return true; }, .lost = [] { return false; }, .close = [] {}},
		                  .settingsFile = file});
		instance->run(0.3);
		return true;
	}
	void toSongView() {
		changeRootUI(&sessionView);
		host_main::run(0.05);
	}
	void turnEverySettingAndLeave(int detents) {
		toSongView();
		Hand hand;
		hand.openSettings();
		CHECK(turnEverySetting(hand, detents) > 100);
		hand.tap(deluge::hid::button::BACK);
		CHECK(getCurrentUI() == &sessionView);
	}
	void teardown() override { instance.reset(); } // the clean stop
};

TEST(SettingsRestartChild, FindsTheDefaults) {
	if (!startedByAParent()) {
		return;
	}
	CHECK_EQUAL(FLASH_CURSOR_SLOW, PadLEDs::flashCursor);
}

TEST(SettingsRestartChild, ChangesPlayCursorInTheMenu) {
	if (!startedByAParent()) {
		return;
	}
	toSongView();
	Hand hand;
	hand.openSettings();
	hand.openPlayCursor();
	CHECK(soundEditor.getCurrentMenuItem() == &flashStatusMenu);
	hand.turnSelect(-1); // Slow to Disabled
	CHECK_EQUAL(FLASH_CURSOR_OFF, PadLEDs::flashCursor);
	hand.tap(deluge::hid::button::BACK);
	hand.tap(deluge::hid::button::BACK);
	CHECK(getCurrentUI() == &sessionView);
}

TEST(SettingsRestartChild, FindsPlayCursorChanged) {
	if (!startedByAParent()) {
		return;
	}
	CHECK_EQUAL(FLASH_CURSOR_OFF, PadLEDs::flashCursor);
	CHECK_EQUAL(64, FlashStorage::defaultVelocity); // and nothing else is
	CHECK(playbackHandler.midiOutClockEnabled);
}

// ACTIONS, RESET SETTINGS and RESET FLASH are each the first of their menu; then OK.
TEST(SettingsRestartChild, ResetsTheSettingsInTheMenu) {
	if (!startedByAParent()) {
		return;
	}
	CHECK_EQUAL(FLASH_CURSOR_OFF, PadLEDs::flashCursor);
	toSongView();
	Hand hand;
	hand.openSettings();
	for (int i = 0; i < 4; i++) {
		hand.tap(deluge::hid::button::SELECT_ENC);
	}
	CHECK_EQUAL(FLASH_CURSOR_SLOW, PadLEDs::flashCursor);
}

TEST(SettingsRestartChild, SwitchesTheMasterGlueAndLimiterOn) {
	if (!startedByAParent()) {
		return;
	}
	CHECK_FALSE(runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::MasterGlue));
	CHECK_FALSE(runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::MasterLimiter));
	toSongView();
	Hand hand;
	hand.openSettings();
	turnTo(hand, &deluge::gui::runtimeFeatureSettingsMenu);
	hand.tap(deluge::hid::button::SELECT_ENC);
	for (auto* const item : {&deluge::gui::menu_item::runtime_feature::menuMasterGlue,
	                         &deluge::gui::menu_item::runtime_feature::menuMasterLimiter}) {
		turnTo(hand, item);
		hand.tap(deluge::hid::button::SELECT_ENC);
	}
	hand.tap(deluge::hid::button::BACK);
	hand.tap(deluge::hid::button::BACK);
	CHECK(getCurrentUI() == &sessionView);
}

TEST(SettingsRestartChild, FindsTheMasterGlueAndLimiterOn) {
	if (!startedByAParent()) {
		return;
	}
	CHECK(runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::MasterGlue));
	CHECK(runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::MasterLimiter));
}

// The select knob's push opens the song's menu, and MASTER in it holds LEVEL, PAN and WIDTH side by side, which SYNTH,
// KIT and MIDI pick.
TEST(SettingsRestartChild, TurnsTheSongsWidthInItsMasterMenu) {
	if (!startedByAParent()) {
		return;
	}
	toSongView();
	Hand hand;
	hand.tap(deluge::hid::button::SELECT_ENC);
	POINTERS_EQUAL(&soundEditorRootMenuSongView, soundEditor.getCurrentMenuItem());
	turnTo(hand, &deluge::gui::songMasterMenu);
	hand.tap(deluge::hid::button::SELECT_ENC);
	POINTERS_EQUAL(&deluge::gui::songMasterMenu, soundEditor.getCurrentMenuItem());
	hand.waitForTheScreen(); // these buttons pick from what it shows
	hand.tap(deluge::hid::button::MIDI);
	POINTERS_EQUAL(&deluge::gui::stereoWidthMenu, Selected::in(deluge::gui::songMasterMenu));
	CHECK_EQUAL(0, currentSong->globalEffectable.stereoWidth);
	hand.turnSelect(-2);
	CHECK(currentSong->globalEffectable.stereoWidth < 0);
}

TEST(SettingsRestartChild, SavesTemplateAsTheStartupSong) {
	if (!startedByAParent()) {
		return;
	}
	FlashStorage::defaultStartupSongMode = StartupSongMode::TEMPLATE;
	FlashStorage::writeSettings();
}

TEST(SettingsRestartChild, PlaysTheCardsSongAllTheSame) {
	if (!startedByAParent()) {
		return;
	}
	CHECK(FlashStorage::defaultStartupSongMode == StartupSongMode::TEMPLATE);
	instance->run(0.5);
	STRCMP_EQUAL("HEADLESS", currentSong->name.get());
	CHECK(StorageManager::fileExists("SONGS/DEFAULT.XML") == false);
}

TEST(SettingsRestartChild, TurnsEverySettingUp) {
	if (startedByAParent()) {
		turnEverySettingAndLeave(3);
	}
}

TEST(SettingsRestartChild, TurnsEverySettingDown) {
	if (startedByAParent()) {
		turnEverySettingAndLeave(-3);
	}
}

TEST(SettingsRestartChild, PlaysWithItsScreen) {
	if (!startedByAParent()) {
		return;
	}
	instance->run(0.5);
	CHECK(display->haveOLED());
	STRCMP_EQUAL("HEADLESS", currentSong->name.get());
	CHECK(playbackHandler.isEitherClockActive());
	CHECK(instance->stop().songLoaded);
}
