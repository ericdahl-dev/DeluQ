// The Push's Quantize in the running firmware (command_path::Quantize): the Deluge's own quantize and humanize
// (InstrumentClipView::tempoEncoderAction()), which it does while an audition pad is held. Here no row has to be, and none
// sounds.
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/ui/ui.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "hid/display/display.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include <algorithm>

namespace command_path {
namespace {
bool wholeClip = false; ///< Whether Quantize began it for every row, and not a row held

/// Why it can't be done now, or null.
char const* whyNot() {
	UI* const ui = getCurrentUI();
	bool const notes = ui == &instrumentClipView || (ui == &automationView && automationView.inNoteEditor());
	if (!notes || getCurrentClip() == nullptr || getCurrentClip()->type != ClipType::INSTRUMENT) {
		return "Quantize works in a clip";
	}
	if (!runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::Quantize)) {
		return "Quantize is off in Community Features";
	}
	return nullptr;
}

void begin(int8_t direction) {
	// As the Deluge begins it, which it does only with a row auditioned: silent, from 0 %, with its popup
	enterUIMode(UI_MODE_AUDITIONING);
	instrumentClipView.tempoEncoderAction(direction, true, false);
	exitUIMode(UI_MODE_AUDITIONING);
	wholeClip = isUIModeActive(UI_MODE_QUANTIZE);
}
} // namespace

bool act(Quantize const& command) {
	if (command.what == Quantize::What::letGo) {
		if (wholeClip && isUIModeActive(UI_MODE_QUANTIZE)) {
			exitUIMode(UI_MODE_QUANTIZE);
			if (display->hasPopupOfType(PopupType::QUANTIZE)) {
				display->cancelPopup();
			}
			actionLogger.closeAction(ActionType::NOTE_NUDGE); // The next hold's is an undo step of its own
		}
		wholeClip = false;
		return false;
	}
	if (char const* const why = whyNot(); why != nullptr) {
		display->displayPopup(why);
		return false;
	}
	if (command.what == Quantize::What::tapped) {
		display->displayPopup("Hold and turn Tempo");
		return false;
	}
	auto const steps = int8_t(std::clamp(command.steps, -20, 20)); // From -100 % to 100 %
	if (steps == 0) {
		return false;
	}
	if (!isUIModeActive(UI_MODE_QUANTIZE)) {
		wholeClip = false;
		if (isUIModeActive(UI_MODE_AUDITIONING)) {
			instrumentClipView.tempoEncoderAction(steps, false, false); // The rows held, let go by their buttons
		}
		else if (isNoUIModeActive()) {
			begin(steps);
		}
	}
	if (isUIModeActive(UI_MODE_QUANTIZE)) {
		instrumentClipView.tempoEncoderAction(steps, wholeClip, false);
	}
	return false;
}

} // namespace command_path
