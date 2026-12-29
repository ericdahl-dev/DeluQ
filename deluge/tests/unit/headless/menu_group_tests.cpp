// The buttons that turn the pages of a horizontal menu, and choose on them, in a menu made of several (the envelopes, the
// LFOs) that has not been drawn as pages: vertical menus are set, or it has only just been opened (engine patch 0054).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/menu_item/horizontal_menu_group.h"
#include "gui/ui/menus.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "model/clip/clip.h"
#include "model/settings/runtime_feature_settings.h"

using namespace sampled_song;

// menus.cpp's, which menus.h doesn't declare.
namespace deluge::gui {
extern menu_item::HorizontalMenuGroup envMenuGroup;
} // namespace deluge::gui

TEST_GROUP(MenuGroup) {
	uint32_t horizontal = 0;
	void setup() override {
		// Read once the engine has started, which gives the settings their defaults. Before that it is 0, off: put back after
		// the test, that stayed for all the later ones, and the settings menu saved it to the card (Dex nmcyc9g8).
		bootOnce();
		horizontal = runtimeFeatureSettings.get(RuntimeFeatureSettingType::HorizontalMenus);
	}
	void teardown() override {
		runtimeFeatureSettings.set(RuntimeFeatureSettingType::HorizontalMenus, horizontal);
		if (currentSong != nullptr) {
			changeRootUI(&sessionView);
		}
	}
};

TEST(MenuGroup, ItsPageButtonsDoNothingInAVerticalMenu) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	loadSong(SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(0);
	currentSong->setCurrentClip(clip);
	changeRootUI(&instrumentClipView);
	host_main::run(0.1);
	using namespace deluge::hid::button;
	auto& group = deluge::gui::envMenuGroup;
	auto const press = [](auto button) {
		soundEditor.buttonAction(button, true, false);
		soundEditor.buttonAction(button, false, false);
		host_main::run(0.2); // longer than the page buttons' debounce time
	};
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::HorizontalMenus, RuntimeFeatureStateToggle::On);
	CHECK(soundEditor.setup(clip, &group, 0));
	CHECK(openUI(&soundEditor));
	CHECK(group.renderingStyle() == deluge::gui::menu_item::Submenu::HORIZONTAL);
	group.renderOLED(); // a page from this visit would otherwise remain cached
	CHECK(group.getTitle() != group.MenuItem::getTitle());
	host_main::run(0.2);
	MenuItem* const first = group.getCurrentItem();
	press(CROSS_SCREEN_EDIT);
	CHECK(first != group.getCurrentItem());
	press(BACK);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());

	runtimeFeatureSettings.set(RuntimeFeatureSettingType::HorizontalMenus, RuntimeFeatureStateToggle::Off);
	CHECK(soundEditor.setup(clip, &group, 0));
	CHECK(openUI(&soundEditor));
	CHECK(group.getTitle() == group.MenuItem::getTitle());
	MenuItem* const was = group.getCurrentItem();
	for (auto const button : {CROSS_SCREEN_EDIT, SCALE_MODE, SYNTH, KIT, MIDI, CV}) {
		press(button);
		POINTERS_EQUAL(&soundEditor, getCurrentUI());
		POINTERS_EQUAL(&group, soundEditor.getCurrentMenuItem());
		POINTERS_EQUAL(was, group.getCurrentItem());
	}
}
