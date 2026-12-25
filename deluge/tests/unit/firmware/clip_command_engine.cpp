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
#include "model/output.h"
#include "model/song/song.h"
#include "playback/mode/playback_mode.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include <cstdint>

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

/// Whether SessionView::removeClip() would refuse it, or it isn't a plain clip: that function then says why, or does it.
bool plain(Clip* clip) {
	int others = 0;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const other = currentSong->sessionClips.getClipAtIndex(i);
		others += other != clip && !other->isPendingOverdub ? 1 : 0;
	}
	return others > 0 && !clip->isPendingOverdub && !clip->getCurrentlyRecordingLinearly()
	       && clip != currentSong->getSyncScalingClip();
}
} // namespace

bool act(DeleteClip const& command) {
	if (command.row == kNoRow) {
		display->displayPopup("Hold and press a clip");
		return false;
	}
	Clip* const clip = canEdit() ? sessionView.getClipOnScreen(command.row) : nullptr;
	if (clip == nullptr) {
		return false;
	}
	if (!plain(clip)) {
		sessionView.removeClip(clip);
		return true;
	}
	if (inArranger(clip)) {
		// The arrangement keeps it, as a clip of its own: undo has no step for that
		actionLogger.deleteAllLogs();
		sessionView.removeClip(clip);
		display->displayPopup("Kept in arranger. No undo");
		return true;
	}
	Action* const action = actionLogger.getNewAction(ActionType::CLIP_DELETE, ActionAddition::NOT_ALLOWED);
	midiFollow.removeClip(clip);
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
	Clip* const clip = canEdit() ? sessionView.getClipOnScreen(command.from) : nullptr;
	if (clip == nullptr) {
		return false;
	}
	if (command.to == kNoRow) {
		display->displayPopup("Now press where to");
		return false;
	}
	int32_t const before = currentSong->sessionClips.getNumElements();
	uintptr_t const all = everyClip();
	sessionView.cloneClip(uint8_t(command.from), uint8_t(command.to));
	if (currentSong->sessionClips.getNumElements() != before + 1) {
		return false; // It has said why
	}
	// The clip that wasn't there before, wherever cloneClip() put it: undo deletes the one recorded, which must never be the
	// player's own
	auto* const copy = reinterpret_cast<Clip*>(all ^ everyClip());
	bool const found = currentSong->sessionClips.getIndexForClip(copy) != -1;
	Action* const action = found ? actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED) : nullptr;
	if (action == nullptr
	    || !action->recordClipExistenceChange(currentSong, &currentSong->sessionClips, copy, ExistenceChangeType::CREATE)) {
		actionLogger.deleteAllLogs();
	}
	actionLogger.closeAction(ActionType::MISC);
	display->displayPopup("Clip copied");
	return true;
}

} // namespace command_path
