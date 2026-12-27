#include "mix_command_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "engine_status.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/view.h"
#include "haze_command_engine.h"
#include "mix_command.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include <algorithm>

namespace params = deluge::modulation::params;

namespace mix_command {
namespace {

using command_path::Param;

// Each knob between two turns: the steps are the surface's, the positions the firmware's.
Carry volumes[kSlots]{};
CenterStop pans[kSlots]{};
Carry sends[kSlots]{};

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

/// A track's parameter turned by knob positions, through the parameter-edit seam (engine patch 0002), the code a
/// gold-knob turn runs: the value set as the user's, undoable, recorded as automation when recording, the track marked
/// edited. With no popup (docs/ux/push-mix-page.md section 12): the seam shows none for its turns (engine patch 0010), and
/// the Mix page's strip shows the value.
void turn(Output* output, Param param, int32_t positions) {
	char memory[MODEL_STACK_MAX_SIZE];
	if (ModelStackWithAutoParam* const turned = parameterOf(param, memory, output); positions != 0 && turned != nullptr) {
		HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, positions);
	}
}

/// The knob position a turn of a track's parameter starts from, as the seam finds it: on a held note its lock's, on a held
/// step the value there (View::modEncoderAction_existentParam()).
int32_t positionToTurn(ModelStackWithAutoParam* stack) {
	HeldStep const held(*stack);
	int32_t value = 0;
	if (instrumentClipView.noteLocks.getHeldValue(stack, &value) == HeldNoteLock::NONE) {
		value = view.modLength != 0 ? stack->autoParam->getValuePossiblyAtPos(int32_t(view.modPos), stack)
		                            : stack->paramCollection->getValueForControl(stack);
	}
	return stack->paramCollection->paramValueToKnobPos(value, stack);
}

/// A track muted or soloed in the Arranger, or no more, by the code its status pad runs (ArrangerView's; what that calls to
/// start and stop the track is private to it). That finds the track by the pad's row, and what is meant by the UI mode, so
/// both are set for the call: the X encoder's push held is a solo, and a clip's pad held a mute that doesn't look at
/// RECORD.
void switchInArranger(Output* output, bool solo) {
	uint32_t const mode = currentUIMode;
	Output* const shown = arrangerView.outputsOnScreen[0];
	arrangerView.outputsOnScreen[0] = output;
	currentUIMode = solo ? UI_MODE_HOLDING_HORIZONTAL_ENCODER_BUTTON : UI_MODE_HOLDING_ARRANGEMENT_ROW;
	arrangerView.handleStatusPadAction(0, 1, getRootUI());
	currentUIMode = mode;
	arrangerView.outputsOnScreen[0] = shown;
	uiNeedsRendering(getRootUI(), 0, 0xFFFFFFFF); // Its own row, wherever that is
}

/// The current clip's track, as engine_status::Status::currentTrack has it; null with none, or with no clip of its own
/// that plays or would.
Output* selectedTrack() {
	Clip const* const clip = currentSong->getCurrentClip();
	return clip != nullptr && clip->output != nullptr && clip->output->getActiveClip() != nullptr ? clip->output
	                                                                                                : nullptr;
}

/// The view for a clip that is shown in place of another: the same view, if the clip has it, else the one it had last.
RootUI* viewFor(Clip* clip) {
	if (getRootUI() == &automationView) {
		return &automationView;
	}
	if (clip->type != ClipType::INSTRUMENT) {
		return &audioClipView;
	}
	if (getRootUI() == &deluge::gui::keyboardScreen || getRootUI() == &instrumentClipView) {
		return getRootUI();
	}
	return static_cast<InstrumentClip*>(clip)->onKeyboardScreen ? static_cast<RootUI*>(&deluge::gui::keyboardScreen)
	                                                            : &instrumentClipView;
}

} // namespace

HeldStep::HeldStep(ModelStackWithAutoParam const& turned) : length_(view.modLength) {
	if (turned.getTimelineCounterAllowNull() != view.activeModControllableModelStack.getTimelineCounterAllowNull()) {
		view.modLength = 0;
	}
}
HeldStep::~HeldStep() {
	view.modLength = length_;
}

bool menuOpen() {
	return getRootUI() == nullptr || getCurrentUI() != static_cast<UI*>(getRootUI());
}

bool canSelect() {
	return !menuOpen() && isNoUIModeActive();
}

ModelStackWithAutoParam* parameterOf(Param param, char* memory, Output* output) {
	Clip* const clip = output->getActiveClip();
	if (clip == nullptr || param == Param::haze) { // HAZE's send is no parameter
		return nullptr;
	}
	ModelStackWithThreeMainThings* const stack = setupModelStackWithThreeMainThingsButNoNoteRow(
	    memory, currentSong, output->toModControllable(), clip, &clip->paramManager);
	bool const pan = param == Param::pan;
	ModelStackWithAutoParam* found = nullptr;
	switch (output->type) {
	case OutputType::SYNTH: // Sound's modKnobs[0]
		found = stack->getPatchedAutoParamFromId(pan ? params::LOCAL_PAN : params::GLOBAL_VOLUME_POST_FX);
		break;
	case OutputType::KIT: // GlobalEffectable::getParameterFromKnob(), knob mode 0
	case OutputType::AUDIO:
		found = stack->getUnpatchedAutoParamFromId(pan ? params::UNPATCHED_PAN : params::UNPATCHED_VOLUME);
		break;
	default: // MIDI and CV: none of their own
		break;
	}
	// Both look the parameter up allowing its creation, which a ParamSet's fixed array never needs: nothing is allocated
	// (ParamSet::getAutoParamFromId())
	return found != nullptr && found->autoParam != nullptr ? found : nullptr;
}

std::optional<int32_t> knobPosition(Param param, Output const* output) {
	char memory[MODEL_STACK_MAX_SIZE];
	// The stack needs the output's controls unconst; nothing here changes them
	ModelStackWithAutoParam* const stack = parameterOf(param, memory, const_cast<Output*>(output));
	if (stack == nullptr) {
		return std::nullopt;
	}
	return stack->paramCollection->paramValueToKnobPos(stack->paramCollection->getValueForControl(stack), stack);
}

void forgetSong() {
	std::ranges::fill(volumes, Carry{});
	std::ranges::fill(pans, CenterStop{});
	std::ranges::fill(sends, Carry{});
}

} // namespace mix_command

namespace command_path {

bool act(TurnParam const& command) {
	using namespace mix_command;
	int const at = slot(command.window, command.strip);
	Output* const output = at < 0 ? nullptr : trackInStrip(command.window, command.strip);
	if (output == nullptr) {
		return false;
	}
	switch (command.param) {
	case Param::volume: {
		int32_t const positions = volumes[at].positions(command.steps);
		turn(output, command.param, positions);
		return positions != 0;
	}
	case Param::pan: {
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* const pan = parameterOf(command.param, memory, output);
		if (pan == nullptr) {
			return false;
		}
		CenterStop::Turn const turned = pans[at].turn(command.steps, positionToTurn(pan));
		turn(output, command.param, turned.first);
		turn(output, command.param, turned.then);
		return turned != CenterStop::Turn{};
	}
	case Param::haze:
		return haze_command::turnSend(*output, sends[at].positions(command.steps));
	}
	return false;
}

bool act(SelectTrack const& command) {
	using namespace mix_command;
	Output* const output =
	    slot(command.window, command.strip) < 0 ? nullptr : trackInStrip(command.window, command.strip);
	if (output == nullptr || !canSelect()) {
		return false;
	}
	Clip* const clip = output->getActiveClip();
	if (clip == currentSong->getCurrentClip()) {
		return false;
	}
	currentSong->setCurrentClip(clip);
	if (!rootUIIsClipMinderScreen()) {
		// Session and the Arranger, as SessionView::gridSelectPressedClipIfHeld() has it: the song's clips are drawn again,
		// and a controller that follows is told the clip's values
		uiNeedsRendering(getRootUI());
		view.sendMidiFollowFeedback();
		return true;
	}
	int32_t& scroll = currentSong->xScroll[NAVIGATION_CLIP];
	if (scroll >= clip->loopLength) {
		scroll = 0; // The last clip was longer
	}
	changeRootUI(viewFor(clip));
	return true;
}

bool act(SwitchTrack const& command) {
	using namespace mix_command;
	Output* const output = command.strip == SwitchTrack::kSelected ? selectedTrack()
	                       : slot(command.window, command.strip) < 0
	                           ? nullptr
	                           : trackInStrip(command.window, command.strip);
	if (output == nullptr || getRootUI() == nullptr) { // None is up while songs are swapped
		return false;
	}
	bool const solo = command.what == SwitchTrack::What::solo;
	if (currentPlaybackMode == &arrangement) {
		switchInArranger(output, solo);
	}
	else if (solo) {
		session.soloClipAction(output->getActiveClip(), true, kInternalButtonPressLatency);
	}
	else {
		session.toggleClipStatus(output->getActiveClip(), nullptr, true, kInternalButtonPressLatency);
	}
	return true;
}

} // namespace command_path
