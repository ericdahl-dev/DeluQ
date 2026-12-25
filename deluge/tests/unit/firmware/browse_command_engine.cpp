// The Push's Browse in the running firmware (command_path::BrowseTrack): in a clip, the presets of its track,
// or the samples for an audio clip.
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/menu_item/file_selector.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/view.h"
#include "hid/led/indicator_leds.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/instrument.h"
#include "model/song/song.h"
#include "processing/engines/audio_engine.h"

namespace command_path {

bool act(BrowseTrack const& /*command*/) {
	using deluge::gui::keyboardScreen;
	// Only a tap of LOAD that nothing else was pressed with, as View::buttonAction() has it: those are the Deluge's own
	if (currentUIMode != UI_MODE_HOLDING_LOAD_BUTTON
	    || int32_t(AudioEngine::audioSampleTimer - view.timeSaveButtonPressed) >= kShortPressTime) {
		return false;
	}
	UI* const ui = getCurrentUI();
	bool const inClip =
	    ui == &instrumentClipView || ui == &keyboardScreen || (ui == &automationView && !automationView.onArrangerView);
	Clip* const clip = getCurrentClip();
	if (ui == &audioClipView && clip != nullptr && clip->type == ClipType::AUDIO) {
		// As Shift and the pad of an oscillator's sample (paramShortcutsForAudioClips)
		currentUIMode = UI_MODE_NONE;
		indicator_leds::setLedState(IndicatorLED::LOAD, false);
		if (soundEditor.setup(clip, &deluge::gui::menu_item::file0SelectorMenu, 0)) {
			openUI(&soundEditor);
		}
		return false;
	}
	if (!inClip || clip == nullptr || clip->type != ClipType::INSTRUMENT) {
		return false; // The songs
	}
	auto* const instrument = static_cast<Instrument*>(clip->output);
	OutputType const type = instrument->type;
	if (type != OutputType::SYNTH && type != OutputType::KIT && type != OutputType::MIDI_OUT) {
		return false; // CV has no presets
	}
	// As InstrumentClipMinder::buttonAction() has it for the type's own button
	currentUIMode = UI_MODE_NONE;
	indicator_leds::setLedState(IndicatorLED::LOAD, false);
	loadInstrumentPresetUI.setupLoadInstrument(type, instrument, static_cast<InstrumentClip*>(clip));
	openUI(&loadInstrumentPresetUI);
	return false;
}

} // namespace command_path
