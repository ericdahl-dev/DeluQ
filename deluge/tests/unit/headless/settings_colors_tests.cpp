// The pad colors in the Deluge's settings (active, stopped, muted, solo, FILL and ONCE) survive a save and a read as start-up
// does it, each in its own place (Dex 17kktfkl, engine patch 0090). FlashStorage::readSettings() used to put ONCE's saved
// color into FILL's setting and leave ONCE's alone, so after a first save and a restart FILL showed ONCE's color.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "gui/menu_item/colour.h"
#include "storage/flash_storage.h"

namespace {
using deluge::gui::menu_item::Colour;
using deluge::gui::menu_item::activeColourMenu;
using deluge::gui::menu_item::fillColourMenu;
using deluge::gui::menu_item::mutedColourMenu;
using deluge::gui::menu_item::onceColourMenu;
using deluge::gui::menu_item::soloColourMenu;
using deluge::gui::menu_item::stoppedColourMenu;

struct Colours {
	Colour::Option active, stopped, muted, solo, fill, once;
};

Colours now() {
	return {activeColourMenu.value, stoppedColourMenu.value, mutedColourMenu.value,
	        soloColourMenu.value,   fillColourMenu.value,    onceColourMenu.value};
}
void set(Colours const& c) {
	activeColourMenu.value = c.active;
	stoppedColourMenu.value = c.stopped;
	mutedColourMenu.value = c.muted;
	soloColourMenu.value = c.solo;
	fillColourMenu.value = c.fill;
	onceColourMenu.value = c.once;
}
} // namespace

TEST_GROUP(SettingsColors) {
	Colours before;
	void setup() override {
		bootOnce();
		before = now();
	}
	void teardown() override {
		set(before);
		FlashStorage::writeSettings();
	}
};

TEST(SettingsColors, EachColorComesBackInItsOwnSetting) {
	set({Colour::PINK, Colour::WHITE, Colour::CYAN, Colour::YELLOW, Colour::GREEN, Colour::BLUE});
	FlashStorage::writeSettings();
	// What a restart does: the settings start as something else, and are read.
	set({Colour::RED, Colour::RED, Colour::RED, Colour::RED, Colour::RED, Colour::RED});
	FlashStorage::readSettings();
	Colours const got = now();
	CHECK_EQUAL(Colour::PINK, got.active);
	CHECK_EQUAL(Colour::WHITE, got.stopped);
	CHECK_EQUAL(Colour::CYAN, got.muted);
	CHECK_EQUAL(Colour::YELLOW, got.solo);
	CHECK_EQUAL(Colour::GREEN, got.fill);
	CHECK_EQUAL(Colour::BLUE, got.once);
}
