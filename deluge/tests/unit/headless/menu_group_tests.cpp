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
	uint32_t const horizontal = runtimeFeatureSettings.get(RuntimeFeatureSettingType::HorizontalMenus);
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
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::HorizontalMenus, RuntimeFeatureStateToggle::Off);
	CHECK(soundEditor.setup(clip, &deluge::gui::envMenuGroup, 0));
	CHECK(openUI(&soundEditor));
	host_main::run(0.1);
	POINTERS_EQUAL(&soundEditor, getCurrentUI());
	using namespace deluge::hid::button;
	for (auto const button : {CROSS_SCREEN_EDIT, SCALE_MODE, SYNTH, KIT, MIDI, CV}) {
		MenuItem* const was = soundEditor.getCurrentMenuItem();
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
		host_main::run(0.2); // longer than the menu takes two presses for one
		POINTERS_EQUAL(&soundEditor, getCurrentUI());
		POINTERS_EQUAL(was, soundEditor.getCurrentMenuItem());
	}
}
