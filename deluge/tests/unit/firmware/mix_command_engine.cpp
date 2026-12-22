#include "mix_command_engine.h"
#include "definitions_cxx.hpp"
#include "engine_status.h"
#include "extern.h"
#include "gui/views/view.h"
#include "gui/ui_timer_manager.h"
#include "mix_command.h"
#include "model/clip/clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "popup_display.h"
#include "scheduler_api.h"
#include <algorithm>

namespace params = deluge::modulation::params;

namespace mix_command {
namespace {

int8_t task = -1;

/// Each slot's steps short of a knob position, between takes. The firmware's thread only.
Carry carries[kSlots]{};

void clearAll() {
	clear();
	for (Carry& carry : carries) {
		carry = {};
	}
}

/// The track in a strip of the Mix page, as the page finds the one it shows there (push_mix_page.cpp,
/// Model::column()) from what engine_status::collect() publishes: the Push's window from the Deluge's left edge
/// (Song::songGridScrollX), then the Session grid's columns as SessionView::gridTrackFromIndex() orders them (private
/// to the view, so counted here as collect() counts them): the outputs with an active clip, the song's last at column
/// 0. Null for a strip the page leaves empty: past the grid's columns or engine_status::kMaxTracks, or a track past
/// kMaxTracks outputs, which the page can't show (engine_status::kNotListed). From the song as it is now, whatever the
/// surface saw.
Output* trackInStrip(int window, int strip) {
	int32_t count = 0;
	for (Output const* o = currentSong->firstOutput; o != nullptr; o = o->next) {
		count += o->getActiveClip() != nullptr ? 1 : 0;
	}
	int32_t const column = std::max<int32_t>(0, currentSong->songGridScrollX + window) + strip;
	if (column >= std::min(count, engine_status::kMaxTracks)) {
		return nullptr;
	}
	int32_t index = 0;   // in the song's outputs, as engine_status::Status::tracks lists them
	int32_t back = count; // grid columns from the end
	for (Output* o = currentSong->firstOutput; o != nullptr; o = o->next, index++) {
		if (o->getActiveClip() != nullptr && --back == column) {
			return index < engine_status::kMaxTracks ? o : nullptr;
		}
	}
	return nullptr;
}

/// The volume of the track in a strip turned by knob positions, through the parameter-edit seam (engine patch 0002),
/// the code a gold-knob turn runs: the value set as the user's, undoable, recorded as automation when recording. With
/// no popup (docs/ux/push-mix-page.md section 12): the seam shows the gold knob's value popup
/// (View::displayModEncoderValuePopup()), which the Mix page's strip shows instead. A popup the turn would have put off
/// for its rate limit is dropped too (the flush timer it set), unless one was waiting already.
///
/// Known gaps, left as follow-ups (Dex 8sy351of; not worth an engine patch yet):
/// - A gold knob's value popup already waiting on its rate-limit flush when a turn lands: the turn writes the view's
///   private pending popup (View::displayModEncoderValuePopup(), called at view.cpp's modEncoderAction_existentParam()),
///   so the flush, outside Quiet, can show the Mix turn's value; and the turn takes the popup's display ownership, so a
///   gold knob's popup of another parameter right after may wait out MIN_DISPLAY_OWNERSHIP_TIME. The clean fix is in
///   engine patch 0002: no popup when whichModEncoder is kNoModEncoder.
void turn(int window, int strip, int32_t positions) {
	Output* const output = trackInStrip(window, strip);
	if (output == nullptr) {
		return;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	if (ModelStackWithAutoParam* const volume = volumeParam(memory, output); volume != nullptr) {
		bool const flushWaiting = uiTimerManager.isTimerSet(TimerName::MOD_ENCODER_POPUP_FLUSH);
		// A step held in the clip view (the view's modLength and modPos) is its clip's: the seam would step-automate
		// this track's volume over that step's region. Only the view's own clip takes it (as its gold knob would);
		// another track's volume turns as a plain value.
		uint32_t const heldLength = view.modLength;
		if (volume->getTimelineCounterAllowNull() != view.activeModControllableModelStack.getTimelineCounterAllowNull()) {
			view.modLength = 0;
		}
		popup_display::Quiet const quiet;
		view.modEncoderActionForParam(volume, positions);
		view.modLength = heldLength;
		if (!flushWaiting) {
			uiTimerManager.unsetTimer(TimerName::MOD_ENCODER_POPUP_FLUSH);
		}
	}
}

} // namespace

ModelStackWithAutoParam* volumeParam(char* memory, Output* output) {
	Clip* const clip = output->getActiveClip();
	if (clip == nullptr) {
		return nullptr;
	}
	ModelStackWithThreeMainThings* const stack = setupModelStackWithThreeMainThingsButNoNoteRow(
	    memory, currentSong, output->toModControllable(), clip, &clip->paramManager);
	ModelStackWithAutoParam* volume = nullptr;
	switch (output->type) {
	case OutputType::SYNTH: // Sound's modKnobs[0][1]
		volume = stack->getPatchedAutoParamFromId(params::GLOBAL_VOLUME_POST_FX);
		break;
	case OutputType::KIT: // GlobalEffectable::getParameterFromKnob(), knob mode 0, the upper knob
	case OutputType::AUDIO:
		volume = stack->getUnpatchedAutoParamFromId(params::UNPATCHED_VOLUME);
		break;
	default: // MIDI and CV: no volume of their own
		break;
	}
	// Both look the parameter up allowing its creation, which a ParamSet's fixed array never needs: nothing is allocated
	// (ParamSet::getAutoParamFromId())
	return volume != nullptr && volume->autoParam != nullptr ? volume : nullptr;
}

std::optional<int32_t> volumeKnobPosition(Output const* output) {
	char memory[MODEL_STACK_MAX_SIZE];
	// The stack needs the output's controls unconst; nothing here changes them
	ModelStackWithAutoParam* const volume = volumeParam(memory, const_cast<Output*>(output));
	if (volume == nullptr) {
		return std::nullopt;
	}
	return volume->paramCollection->paramValueToKnobPos(volume->paramCollection->getValueForControl(volume), volume);
}

void poll() {
	static bool polling = false; // What a turn does can reach the scheduler again, and so this
	if (polling || sdRoutineLock) {
		return;
	}
	polling = true;
	for (int at = 0; at < kSlots; at++) {
		int32_t const positions = carries[at].positions(takeSteps(at));
		if (positions != 0 && currentSong != nullptr) {
			turn(at / kStrips * kStrips, at % kStrips, positions);
		}
	}
	polling = false;
}

void install() {
	clearAll(); // Turns asked for while uninstalled are stale
	if (task < 0) {
		// Often enough for a turn to feel immediate; not while the card is busy
		task = addRepeatingTask(&poll, 20, 0.005, 0.01, 0.03, "mix command", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	}
	installed.store(true, std::memory_order_release);
}

void uninstall() {
	installed.store(false, std::memory_order_release);
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	clearAll();
}

} // namespace mix_command
