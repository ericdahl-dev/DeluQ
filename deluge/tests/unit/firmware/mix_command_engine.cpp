#include "mix_command_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "engine_status.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/performance_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "haze_command_engine.h"
#include "mix_command.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/clip_iterators.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <utility>

namespace params = deluge::modulation::params;

namespace deluge::gui {
extern UI* lastUIBeforeNullifying; // ui.cpp: getCurrentUI(), while none is open
}

namespace mix_command {
namespace {

using command_path::Param;

// Each knob between two turns: the steps are the surface's, the positions the firmware's.
Carry volumes[kSlots]{};
CenterStop pans[kSlots]{};
Carry sends[kSlots]{};

/// The Session grid's columns: the outputs with an active clip (engine_status::Status::gridCount).
int32_t gridColumns() {
	int32_t count = 0;
	for (Output const* o = currentSong->firstOutput; o != nullptr; o = o->next) {
		count += o->getActiveClip() != nullptr ? 1 : 0;
	}
	return count;
}

/// The track in a strip of the Mix page, as the page finds the one it shows there (push_mix_page.cpp,
/// Model::column()) from what engine_status::collect() publishes: the Push's window from the Deluge's left edge
/// (Song::songGridScrollX), then the Session grid's columns as SessionView::gridTrackFromIndex() orders them (private
/// to the view, so counted here as collect() counts them): the outputs with an active clip, the song's last at column
/// 0. Null for a strip the page leaves empty: past the grid's columns or engine_status::kMaxTracks, or a track past
/// kMaxTracks outputs, which the page can't show (engine_status::kNotListed). From the song as it is now, whatever the
/// surface saw.
Output* trackInStrip(int window, int strip) {
	int32_t const count = gridColumns();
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

/// Whether a strip is no longer the track the player saw there (command_path::Seen): the grid has another number of
/// columns, or the strip shows another of the song's outputs, or none. The one check of every command that names a
/// strip. Such a command is dropped, not sent after its track: where an output is in the song says which it was only
/// while none is added or deleted, so a track that moved can't be told from another that took its place, and a turn or
/// a press that changes nothing is seen and done again, on strips that are said anew by then.
bool moved(int window, int strip, command_path::Seen const& seen) {
	using command_path::Seen;
	if (seen.columns != Seen::kNotSaid && seen.columns != gridColumns()) {
		return true;
	}
	if (seen.track == Seen::kNotSaid) {
		return false;
	}
	Output const* const now = trackInStrip(window, strip);
	int32_t index = 0;
	for (Output const* o = currentSong->firstOutput; o != nullptr && o != now; o = o->next) {
		index++;
	}
	return now == nullptr || index != seen.track;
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
/// RECORD. The row is any but that of the arranger's loop, whose pad there is the loop's (ArrangerView::getLoopLaneY()).
void switchInArranger(Output* output, bool solo) {
	int32_t const row = currentSong->arrangementYScroll == -1 ? 1 : 0;
	uint32_t const mode = currentUIMode;
	Output* const shown = arrangerView.outputsOnScreen[row];
	arrangerView.outputsOnScreen[row] = output;
	currentUIMode = solo ? UI_MODE_HOLDING_HORIZONTAL_ENCODER_BUTTON : UI_MODE_HOLDING_ARRANGEMENT_ROW;
	arrangerView.handleStatusPadAction(row, 1, getRootUI());
	currentUIMode = mode;
	arrangerView.outputsOnScreen[row] = shown;
	uiNeedsRendering(getRootUI(), 0, 0xFFFFFFFF); // Its own row, wherever that is
}

/// Whether a loaded song waits for the one that plays to end its loop (LoadSongUI::performLoad()), or is still being read
/// while it plays: no view is up then, and the song that plays is still the old one. Not once they are swapped, when the
/// new one is still being completed with no view up.
bool loadedSongWaits() {
	return getRootUI() == nullptr && preLoadedSong != nullptr && currentPlaybackMode == &session
	       && playbackHandler.isEitherClockActive();
}

/// Where a clip that starts now would be in its loop, had it played on: at its end as the launch that is scheduled comes,
/// the new song's start. With none scheduled yet (LOAD still held), as if it had played since the song started.
int32_t placeInLoop(Clip const* clip) {
	int64_t const length = std::max<int64_t>(clip->loopLength, 1);
	int64_t const now = playbackHandler.getActualSwungTickCount();
	if (session.launchEventAtSwungTickCount == 0) {
		return int32_t(now % length);
	}
	int64_t const repeats = std::max<int64_t>(session.numRepeatsTilLaunch - 1, 0);
	int64_t const left = std::max<int64_t>(session.launchEventAtSwungTickCount - now, 0)
	                     + repeats * session.currentArmedLaunchLengthForOneRepeat;
	return int32_t((length - left % length) % length);
}

/// A track muted or soloed, or no more, while a loaded song waits. What Session's own functions do outside the wait
/// (toggleClipStatus() and soloClipAction(), at once), but for the launch: with nothing left to sync to those stop playing
/// and start again, which swaps the songs in the middle of it, or arm the clip for the launch that is scheduled, which is
/// the new song's. A take they end by moving that launch up. So the clips are switched here: what each is to be, then
/// those stopped that no longer play, then those started that now do. The arrangement's own clips too, which can play on in
/// a song that was playing its arrangement. Nothing is kept: it is all in the old song's clips, and goes with them.
bool switchInTheWait(Clip* clip, bool solo) {
	if (!solo && !clip->soloingInSessionMode && clip->getCurrentlyRecordingLinearly()) {
		return false; // A take: a mute would end it, which only a launch can
	}
	// What follows may reach the audio routine, which plays the ticks and so swaps the songs
	bool const locked = std::exchange(AudioEngine::audioRoutineLocked, true);
	Song* const song = currentSong;
	for (Clip* const c : AllClips::everywhere(song)) {
		c->wasActiveBefore = song->isClipActive(c);
	}
	bool const on = solo ? !clip->soloingInSessionMode : !clip->activeIfNoSolo;
	if (solo || clip->soloingInSessionMode) { // A mute ends a solo, and is no more than that
		clip->soloingInSessionMode = solo && on;
	}
	else {
		clip->activeIfNoSolo = on;
	}
	clip->armState = ArmState::OFF;
	clip->fillEventAtTickCount = 0;
	song->anyClipsSoloing = false;
	for (Clip* const c : AllClips::everywhere(song)) {
		if (c != clip && c->output == clip->output) { // One clip a track
			c->soloingInSessionMode = c->soloingInSessionMode && !clip->soloingInSessionMode;
			c->activeIfNoSolo = c->activeIfNoSolo && !clip->activeIfNoSolo;
		}
		song->anyClipsSoloing |= c->soloingInSessionMode;
	}
	for (Clip* const c : AllClips::everywhere(song)) {
		if (c->wasActiveBefore && !song->isClipActive(c)) {
			c->expectNoFurtherTicks(song);
		}
	}
	for (Clip* const c : AllClips::everywhere(song)) {
		if (!c->wasActiveBefore && song->isClipActive(c)) {
			char memory[MODEL_STACK_MAX_SIZE];
			ModelStackWithTimelineCounter* const stack = setupModelStackWithTimelineCounter(memory, song, c);
			c->output->setActiveClip(stack); // First: what setPos() does with the params is the active clip's
			// The ticks since the last one played are still to come
			c->setPos(stack, placeInLoop(c) - playbackHandler.getNumSwungTicksInSinceLastActionedSwungTick());
			c->resumePlayback(stack);
		}
	}
	AudioEngine::audioRoutineLocked = locked;
	return true;
}

/// The current clip's track, as engine_status::Status::currentTrack has it; null with none, or with no clip of its own
/// that plays or would.
Output* selectedTrack() {
	Clip const* const clip = currentSong->getCurrentClip();
	return clip != nullptr && clip->output != nullptr && clip->output->getActiveClip() != nullptr ? clip->output
	                                                                                                : nullptr;
}

/// Whether the song that plays waits for a loaded one to take its place. No view is up then, but presses still go to the one
/// that was (getCurrentUI(); LoadSongUI::performLoad()).
bool songWaits() {
	return getRootUI() == nullptr && currentSong != nullptr && preLoadedSong != nullptr && preLoadedSongIsComplete;
}

/// Whether what gets the presses in that wait is a view, or the browser the song was chosen in, and no menu.
bool viewWaits() {
	UI* const was = getCurrentUI();
	return was != nullptr
	       && (was == &loadSongUI || was == &sessionView || was == &arrangerView || was == &performanceView
	           || was->toClipMinder() != nullptr);
}

/// The view for a clip that is shown in place of another: the same view, if the clip has it, else the one it had last.
RootUI* viewFor(Clip* clip) {
	UI* const up = getCurrentUI(); // the root UI, or in the wait the view that was
	if (up == &automationView) {
		return &automationView;
	}
	if (clip->type != ClipType::INSTRUMENT) {
		return &audioClipView;
	}
	if (up == &deluge::gui::keyboardScreen || up == &instrumentClipView) {
		return static_cast<RootUI*>(up);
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
	if (songWaits()) {
		return !viewWaits();
	}
	return getRootUI() == nullptr || getCurrentUI() != static_cast<UI*>(getRootUI());
}

bool canSelect() {
	if (menuOpen()) {
		return false;
	}
	// The wait for a loaded song is a mode of its own, and another beside it a hold
	return isNoUIModeActive()
	       || (songWaits()
	           && (isUIModeActiveExclusively(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED)
	               || isUIModeActiveExclusively(UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_UNARMED)));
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
	if (at >= 0 && moved(command.window, command.strip, command.seen)) {
		return true; // The strips have moved: they are said now, for the next turn
	}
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
	if (slot(command.window, command.strip) >= 0 && moved(command.window, command.strip, command.seen)) {
		return true; // The strips have moved: they are said now, for the next press
	}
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
	if (songWaits()) {
		// Nothing is drawn, nor a view opened, but the presses still go to the one that was: it has to be one of this clip's
		if (getCurrentUI()->toClipMinder() != nullptr) {
			deluge::gui::lastUIBeforeNullifying = viewFor(clip);
		}
		view.sendMidiFollowFeedback();
		return true;
	}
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
	if (command.strip != SwitchTrack::kSelected && moved(command.window, command.strip, command.seen)) {
		return true; // The strips have moved: they are said now, for the next press
	}
	Output* const output = command.strip == SwitchTrack::kSelected ? selectedTrack()
	                       : slot(command.window, command.strip) < 0
	                           ? nullptr
	                           : trackInStrip(command.window, command.strip);
	if (output == nullptr) {
		return false;
	}
	bool const solo = command.what == SwitchTrack::What::solo;
	if (getRootUI() == nullptr) { // None is up while a song is loaded, until it is complete
		if (!loadedSongWaits()) {
			return false;
		}
		return switchInTheWait(output->getActiveClip(), solo);
	}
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
