// The Push's Delete and Duplicate on Session's clips in the running firmware (command_path::DeleteClip, DuplicateClip). The
// Deluge wipes its undo history for both. Here each is a step of it, with the consequence the firmware has for a clip that
// comes or goes (ConsequenceClipExistence), which it uses for overdubs and the arranger's own clips.
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "io/midi/midi_follow.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/mode/playback_mode.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

namespace command_path {
namespace {

/// Whether Session's rows are up with nothing held or under way; if not, it says why.
bool canEdit() {
	char const* why = nullptr;
	if (getCurrentUI() != &sessionView) {
		why = "Works in song view";
	}
	else if (currentSong->sessionLayout != SessionLayoutType::SessionLayoutTypeRows) {
		why = "Works in rows layout";
	}
	else if (playbackHandler.recording != RecordingMode::OFF) {
		why = "Recording in progress";
	}
	else if (!isNoUIModeActive()) {
		return false;
	}
	if (why != nullptr) {
		display->displayPopup(why);
	}
	return why == nullptr;
}

bool inArranger(Clip const* clip) {
	auto& instances = clip->output->clipInstances;
	for (int32_t i = 0; i < instances.getNumElements(); i++) {
		if (instances.getElement(i)->clip == clip) {
			return true;
		}
	}
	return false;
}

/// Every clip's address of Session's, one over the other (exclusive or): with one more clip, the two differ by its address.
uintptr_t everyClip() {
	uintptr_t all = 0;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		all ^= reinterpret_cast<uintptr_t>(currentSong->sessionClips.getClipAtIndex(i));
	}
	return all;
}

/// Whether SessionView::removeClip() only says why it won't: for the last clip but pending overdubs, and the one the song's
/// tempo is tied to (SYNC SCALING).
bool refused(Clip* clip) {
	auto& clips = currentSong->sessionClips;
	bool another = false;
	for (int32_t i = 0; i < clips.getNumElements(); i++) {
		Clip* const other = clips.getClipAtIndex(i);
		another |= other != clip && !other->isPendingOverdub;
	}
	return clips.getNumElements() == 1 || (!clip->isPendingOverdub && !another)
	       || clip == currentSong->getSyncScalingClip();
}

/// Whether deleting it can be a step of the undo history: not a clip being recorded or about to be, nor one with a pending
/// overdub on its track. When playback stops the firmware deletes that one, and with it the track if no clip is left on it,
/// but leaves the history, which would still hold the deleted clip.
bool undoable(Clip* clip) {
	if (clip->isPendingOverdub || clip->getCurrentlyRecordingLinearly() || inArranger(clip)) {
		return false;
	}
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const other = currentSong->sessionClips.getClipAtIndex(i);
		if (other->isPendingOverdub && other->output == clip->output) {
			return false;
		}
	}
	return true;
}

/// What Duplicate was pressed on first, until it is copied. By the clip, not its row: the view can scroll before the next
/// press, and clips come and go.
struct ToCopy {
	uint32_t hold;
	Clip* clip; ///< Null once it has left the song's clips: another can have its address by then
};
std::optional<ToCopy> toCopy;

/// SessionView::cloneClip(), which takes the rows of both, for a clip that may be off the screen: the view is scrolled
/// for it to where neither row is below 0, and back.
void cloneToRow(int32_t index, int32_t row) {
	int32_t const scroll = currentSong->songViewYScroll;
	int32_t const to = scroll + row;
	int32_t const lower = std::min(index, to);
	if (std::max(index, to) - lower > std::numeric_limits<uint8_t>::max()) {
		return; // More rows apart than it can be told
	}
	currentSong->songViewYScroll = lower;
	sessionView.cloneClip(uint8_t(index - lower), uint8_t(to - lower));
	currentSong->songViewYScroll += scroll - lower; // It scrolls by one for a copy that goes in below its clip
}

void clipLeaves(Clip const* clip) {
	if (toCopy && toCopy->clip == clip) {
		toCopy->clip = nullptr;
	}
}
} // namespace

void forgetClipToCopy() {
	toCopy.reset();
}

bool act(DeleteClip const& command) {
	if (command.row == kNoRow) {
		display->displayPopup("Hold and press a clip");
		return false;
	}
	Clip* const clip = canEdit() ? sessionView.getClipOnScreen(command.row) : nullptr;
	if (clip == nullptr) {
		return false;
	}
	if (refused(clip)) {
		sessionView.removeClip(clip); // The undo history stays: nothing is deleted
		return false;
	}
	if (!undoable(clip)) {
		bool const kept = inArranger(clip); // The arrangement keeps it, as a clip of its own
		actionLogger.deleteAllLogs(); // As the Deluge does before each delete: steps in it may hold the clip or its track
		sessionView.removeClip(clip);
		display->displayPopup(kept ? "Kept in arranger. No undo" : "Clip deleted. No undo");
		return true;
	}
	Action* const action = actionLogger.getNewAction(ActionType::CLIP_DELETE, ActionAddition::NOT_ALLOWED);
	if (action == nullptr
	    || !action->recordClipExistenceChange(currentSong, &currentSong->sessionClips, clip, ExistenceChangeType::DELETE)) {
		actionLogger.deleteAllLogs(); // No memory for the step
		sessionView.removeClip(clip);
		return true;
	}
	actionLogger.closeAction(ActionType::CLIP_DELETE);
	if (playbackHandler.isEitherClockActive() && currentPlaybackMode == &session) {
		session.launchSchedulingMightNeedCancelling();
	}
	sessionView.redrawClipsOnScreen();
	display->displayPopup("Clip deleted");
	return true;
}

bool act(DuplicateClip const& command) {
	if (!canEdit()) {
		return false;
	}
	if (!toCopy || toCopy->hold != command.hold) {
		toCopy.reset();
		if (Clip* const clip = sessionView.getClipOnScreen(command.row)) {
			toCopy = {.hold = command.hold, .clip = clip};
			display->displayPopup("Now press where to");
		}
		return false;
	}
	int32_t const from = toCopy->clip != nullptr ? currentSong->sessionClips.getIndexForClip(toCopy->clip) : -1;
	if (from == -1) {
		toCopy.reset();
		display->displayPopup("That clip is gone");
		return false;
	}
	if (from == command.row + currentSong->songViewYScroll) {
		return false; // The clip itself: a row to copy it to is still to come
	}
	toCopy.reset();
	int32_t const before = currentSong->sessionClips.getNumElements();
	int32_t const scrollBefore = currentSong->getYScrollSongViewWithoutPendingOverdubs();
	uintptr_t const all = everyClip();
	cloneToRow(from, command.row);
	if (currentSong->sessionClips.getNumElements() != before + 1) {
		return false; // It has said why
	}
	// The clip that wasn't there before, wherever cloneClip() put it: undo deletes the one recorded, which must never be the
	// player's own
	auto* const copy = reinterpret_cast<Clip*>(all ^ everyClip());
	bool const found = currentSong->sessionClips.getIndexForClip(copy) != -1;
	Action* const action = found ? actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED) : nullptr;
	if (action != nullptr) {
		action->yScrollSongView[BEFORE] = scrollBefore; // cloneClip() may have scrolled before the action took its snapshots
	}
	if (action == nullptr
	    || !action->recordClipExistenceChange(currentSong, &currentSong->sessionClips, copy, ExistenceChangeType::CREATE)) {
		actionLogger.deleteAllLogs();
	}
	actionLogger.closeAction(ActionType::MISC);
	display->displayPopup("Clip copied");
	return true;
}

} // namespace command_path

// A clip leaves the song's clips, deleted for good or into the undo history, or is freed: each of them has MIDI Follow
// forget it first (MidiFollow::removeClip(Clip*, ModelStack*)), wrapped at link time by the compiler's name for it
// (CMakeLists.txt). Were it to change, ClipCommands' DuplicateCopiesNothingOnceTheClipPressedIsGone would fail.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void __real__ZN10MidiFollow10removeClipEP4ClipP10ModelStack(MidiFollow* follow, Clip* clip, ModelStack* modelStack);
void __wrap__ZN10MidiFollow10removeClipEP4ClipP10ModelStack(MidiFollow* follow, Clip* clip, ModelStack* modelStack);
void __wrap__ZN10MidiFollow10removeClipEP4ClipP10ModelStack(MidiFollow* follow, Clip* clip, ModelStack* modelStack) {
	command_path::clipLeaves(clip);
	__real__ZN10MidiFollow10removeClipEP4ClipP10ModelStack(follow, clip, modelStack);
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
