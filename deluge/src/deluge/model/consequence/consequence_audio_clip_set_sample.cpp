/*
 * Copyright © 2019-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#include "model/consequence/consequence_audio_clip_set_sample.h"
#include "io/debug/log.h"
#include "model/clip/audio_clip.h"
#include "model/model_stack.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"

ConsequenceAudioClipSetSample::ConsequenceAudioClipSetSample(AudioClip* newClip) {

	clip = newClip;
	filePathToRevertTo.set(&newClip->sampleHolder.filePath);
	endPosToRevertTo = newClip->sampleHolder.endPos;
	// DeluQ patch 0136
	startPosToRevertTo = newClip->sampleHolder.startPos;
	nameToRevertTo.set(&newClip->name);
}

Error ConsequenceAudioClipSetSample::revert(TimeType time, ModelStack* modelStack) {

	String filePathBeforeRevert;
	filePathBeforeRevert.set(&clip->sampleHolder.filePath);
	uint64_t endPosBeforeRevert = clip->sampleHolder.endPos;
	// DeluQ patch 0136 begin: the clip plays what it did from where it did, by the name it had
	uint64_t const startPosBeforeRevert = clip->sampleHolder.startPos;
	String nameBeforeRevert;
	nameBeforeRevert.set(&clip->name);
	// DeluQ patch 0136 end
	// don't keep cached since we undid the set
	clip->unassignVoiceSample(true);

	clip->sampleHolder.setAudioFile(nullptr);
	clip->sampleHolder.filePath.set(&filePathToRevertTo);
	clip->sampleHolder.endPos = endPosToRevertTo;
	// DeluQ patch 0136
	clip->sampleHolder.startPos = startPosToRevertTo;
	clip->name.set(&nameToRevertTo);

	if (filePathToRevertTo.isEmpty()) {

		clip->sampleHolder.setAudioFile(nullptr);

		// Deactivate Clip if it'd otherwise suddenly start recording again
		if (playbackHandler.playbackState && playbackHandler.recording == RecordingMode::NORMAL) {
			clip->activeIfNoSolo = false;
		}
	}
	else {
		Error error = clip->sampleHolder.loadFile(false, false, true);
		if (error != Error::NONE) {
			display->displayError(error); // Rare, shouldn't cause later problems.
		}

		if (playbackHandler.isEitherClockActive() && modelStack->song->isClipActive(clip)) {
			ModelStackWithTimelineCounter* modelStackWithTimelineCounter = modelStack->addTimelineCounter(clip);

			clip->resumePlayback(modelStackWithTimelineCounter);
		}
	}

	clip->renderData.xScroll = -1; // Force re-render

	filePathToRevertTo.set(&filePathBeforeRevert);
	endPosToRevertTo = endPosBeforeRevert;
	// DeluQ patch 0136
	startPosToRevertTo = startPosBeforeRevert;
	nameToRevertTo.set(&nameBeforeRevert);

	return Error::NONE;
}
