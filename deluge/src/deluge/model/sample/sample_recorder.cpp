/*
 * Copyright © 2016-2023 Synthstrom Audible Limited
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

#include "model/sample/sample_recorder.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
#include "drivers/pic/pic.h"
#include "gui/ui/browser/sample_browser.h"
#include "gui/ui/root_ui.h"
#include "gui/ui_timer_manager.h"
#include "memory/general_memory_allocator.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/song/clip_iterators.h" // DeluQ patch 0119
#include "model/song/song.h"
#include "processing/engines/audio_engine.h"
#include "processing/stem_export/stem_export.h"
#include "replace_file.h" // DeluQ patch 0100
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include "util/exceptions.h"
#include "util/fixedpoint.h"
#include "util/functions.h"
#include <algorithm>
#include <array> // DeluQ patch 0121
#include <new>
#include <span> // DeluQ patch 0121

extern "C" {
#include "drivers/ssi/ssi.h"
#include "fatfs/diskio.h"

LBA_t clst2sect(           /* !=0:Sector number, 0:Failed (invalid cluster#) */
                FATFS* fs, /* Filesystem object */
                DWORD clst /* Cluster# to be converted */
);
}

extern "C" void routineForSD(void);

extern uint8_t currentlyAccessingCard;

#define MAX_FILE_SIZE_MAGNITUDE 32

SampleRecorder::~SampleRecorder() {
	D_PRINTLN("~SampleRecorder()");
	if (sample != nullptr) {
		sample->cardLacksSome = sample->cardLacksSome || hadCardError; // DeluQ patch 0128
		detachSample();
	}
	// Only set when recording from a specific track
	if (outputRecordingFrom != nullptr) {
		outputRecordingFrom->removeRecorder();
	}
}

// This can be called when this SampleRecorder is destructed routinely - or earlier if we've aborted and the sample file
// is being deleted IMPORTANT!!!! You have to set sample to NULL after calling this, if not destructing
void SampleRecorder::detachSample() {

	// If we were holding onto the reasons for the first couple of Clusters, release them now
	if (keepingReasonsForFirstClusters) {
		int32_t numClustersToRemoveFor = std::min(kNumClustersLoadedAhead, sample->clusters.getNumElements());
		numClustersToRemoveFor = std::min(numClustersToRemoveFor, firstUnwrittenClusterIndex);

		for (int32_t l = 0; l < numClustersToRemoveFor; l++) {
			Cluster* cluster = sample->clusters.getElement(l)->cluster;

			// Some bug-hunting
			if (!cluster->numReasonsHeldBySampleRecorder) {
				FREEZE_WITH_ERROR("E345");
			}
			cluster->numReasonsHeldBySampleRecorder--;

			audioFileManager.removeReasonFromCluster(*cluster, "E257");
		}
	}

	int32_t removeForClustersUntilIndex = currentRecordClusterIndex;
	if (currentRecordCluster) {
		removeForClustersUntilIndex++; // If there's a currentRecordCluster (usually will be if aborting), need to
		                               // remove its "reason" too
	}

	while (firstUnwrittenClusterIndex < removeForClustersUntilIndex) {
		Cluster* cluster = sample->clusters.getElement(firstUnwrittenClusterIndex)->cluster;

		if (!cluster) {
			FREEZE_WITH_ERROR("E363");
		}

		// Some bug-hunting
		if (!cluster->numReasonsHeldBySampleRecorder) {
			FREEZE_WITH_ERROR("E346");
		}
		cluster->numReasonsHeldBySampleRecorder--;

		audioFileManager.removeReasonFromCluster(*cluster, "E249");
		firstUnwrittenClusterIndex++;
	}

	sample->removeReason("E400");
}

// config stuff
Error SampleRecorder::setup(int32_t newNumChannels, AudioInputChannel newMode, bool newKeepingReasons,
                            bool shouldRecordExtraMargins, AudioRecordingFolder newFolderID, int32_t buttonPressLatency,
                            Output* outputRecordingFrom_, RecorderConfig config) {

	outputRecordingFrom = outputRecordingFrom_;
	keepingReasonsForFirstClusters = newKeepingReasons;
	recordingExtraMargins = shouldRecordExtraMargins;
	folderID = newFolderID;

	// Didn't seem to make a difference forcing this into local RAM
	void* sample_memory = GeneralMemoryAllocator::get().allocStealable<Sample>();
	if (sample_memory == nullptr) {
		return Error::INSUFFICIENT_RAM;
	}

	sample = new (sample_memory) Sample;
	sample->addReason(); // Must call this so it's protected from stealing, before we call initialize().
	Error error = sample->initialize(1);
	if (error != Error::NONE) {
gotError:
		sample->~Sample();
		delugeDealloc(sample_memory);
		sample = nullptr; // The caller destroys this recorder next, and ~SampleRecorder() detaches any sample
		return error;
	}

	currentRecordCluster =
	    sample->clusters.getElement(0)->getCluster(sample, 0, CLUSTER_DONT_LOAD); // Adds a "reason" to it, too
	if (!currentRecordCluster) {
		error = Error::INSUFFICIENT_RAM;
		goto gotError;
	}

	// Bug hunting - newly gotten Cluster
	if (currentRecordCluster->numReasonsHeldBySampleRecorder) {
		FREEZE_WITH_ERROR("E360");
	}
	currentRecordCluster->numReasonsHeldBySampleRecorder++;

	// Give the sample some stuff
	sample->audioDataStartPosBytes = recordingExtraMargins ? 112 : 44;
	// DeluQ patch 0121 begin: with how the take ended before the sound
	if (folderID == AudioRecordingFolder::CLIPS) {
		sample->audioDataStartPosBytes += hosted::TakeEnd::kChunkBytes;
	}
	// DeluQ patch 0121 end
	sample->byteDepth = 3;
	sample->numChannels = newNumChannels;
	sample->lengthInSamples = 0x8FFFFFFFFFFFFFFF;
	sample->audioDataLengthBytes =
	    0x8FFFFFFFFFFFFFFF; // If you ever change this value, update the check for it in SampleManager::loadCluster()
	sample->sampleRate = kSampleRate;
	sample->workOutBitMask();

	currentRecordCluster->loaded =
	    true; // I think this is ok - mark it as loaded even though we're yet to record into it

	pointerHeldElsewhere = true;
	mode = newMode;
	currentRecordClusterIndex = 0;

	numSamplesToRunBeforeBeginningCapturing = numSamplesExtraToCaptureAtEndSyncingWise =
	    (mode < AUDIO_INPUT_CHANNEL_FIRST_INTERNAL_OPTION) ? kAudioRecordLagCompensation : 0;

	// Apart from the MIX option, all other audio sources are fed to us during the "outputting" routine. Occasionally,
	// there'll be some more of that going to happen for the previous render, so we have to compensate for that
	// DeluQ patch 0030: only the inputs and the final output are. A track is fed as it renders, as MIX is
	if (mode < AUDIO_INPUT_CHANNEL_FIRST_INTERNAL_OPTION || mode == AudioInputChannel::OUTPUT) {
		numSamplesToRunBeforeBeginningCapturing += AudioEngine::getNumSamplesLeftToOutputFromPreviousRender();
	}

	// External sources
	if (mode < AUDIO_INPUT_CHANNEL_FIRST_INTERNAL_OPTION) {

		sourcePos = AudioEngine::getInputReadPos(mode);

		numSamplesToRunBeforeBeginningCapturing -=
		    buttonPressLatency; // Compensate for button press latency. We only do this for external sources

		// If doing extra margins...
		if (recordingExtraMargins) {

			// Everything will be fine, so long as the button press latency we compensated for isn't, like, as big as
			// the RX buffer
			sample->fileLoopStartSamples =
			    SSI_RX_BUFFER_NUM_SAMPLES - (SSI_TX_BUFFER_NUM_SAMPLES << 1) + numSamplesToRunBeforeBeginningCapturing;
			numSamplesToRunBeforeBeginningCapturing = 0;

			sourcePos += (SSI_TX_BUFFER_NUM_SAMPLES
			              << (NUM_MONO_INPUT_CHANNELS_MAGNITUDE + 1)); // I think the +1 was just because it needs to
			                                                           // move two tx buffers' length for some reason...
			if (sourcePos >= AudioEngine::getInputBufferEnd(mode)) {
				sourcePos -= SSI_RX_BUFFER_NUM_SAMPLES << NUM_MONO_INPUT_CHANNELS_MAGNITUDE;
			}
		}

		// Or if not doing extra margins...
		else {

			// If the button press latency we're compensating for is more than the audio latency, we have to adjust
			// stuff, to grab some audio from just back in time
			if (numSamplesToRunBeforeBeginningCapturing < 0) {

				sourcePos +=
				    numSamplesToRunBeforeBeginningCapturing * NUM_MONO_INPUT_CHANNELS; // This might be negative!
				if (sourcePos < AudioEngine::getInputBufferStart(mode)) {
					sourcePos += SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS;
				}

				numSamplesToRunBeforeBeginningCapturing = 0;
			}
		}
	}

	// Set some other stuff up

	recordPeakL = recordPeakR = recordPeakLMinusR = 0;
	recordingClippedRecently = false;

	recordSumL = 0;
	recordSumR = 0;
	recordSumLPlusR = 0;
	recordSumLMinusR = 0;

	recordMax = -2147483648;
	recordMin = 2147483647;

	writePos = currentRecordCluster->data;
	clusterEndPos = &currentRecordCluster->data[Cluster::size];

	numSamplesBeenRunning = 0;
	numSamplesCaptured = 0;

	capturedTooMuch = false;

	recordingNumChannels = newNumChannels;
	int32_t byteDepth = 3;
	int32_t lengthSec =
	    5; // Mark it as 5 seconds long initially. We'll update that later when we know how long it actually is
	int32_t lengthSamples = lengthSec * sample->sampleRate;
	audioDataLengthBytesAsWrittenToFile = lengthSamples * 3 * recordingNumChannels;

	setRecordingThreshold(config);

	// Riff chunk -------------------------------------------------------
	writeInt32(&writePos, 0x46464952);                                                               // "RIFF"
	writeInt32(&writePos, audioDataLengthBytesAsWrittenToFile + sample->audioDataStartPosBytes - 8); // Chunk size
	writeInt32(&writePos, 0x45564157);                                                               // "WAVE"

	// Format chunk --------------------------------------------------------
	writeInt32(&writePos, 0x20746d66);                                            // "fmt "
	writeInt32(&writePos, 16);                                                    // Chunk size
	writeInt16(&writePos, 0x0001);                                                // Format - PCM
	writeInt16(&writePos, recordingNumChannels);                                  // Num channels
	writeInt32(&writePos, sample->sampleRate);                                    // Sample rate
	writeInt32(&writePos, sample->sampleRate * recordingNumChannels * byteDepth); // Data rate
	writeInt16(&writePos, recordingNumChannels * byteDepth);                      // Data block size
	writeInt16(&writePos, byteDepth * 8);                                         // Bits per sample

	if (recordingExtraMargins) {

		loopEndSampleAsWrittenToFile = lengthSamples;

		// Sample chunk ------------------------------------------------------
		writeInt32(&writePos, 0x6c706d73); // "smpl"
		writeInt32(&writePos, 60);         // Chunk size
		writeInt32(&writePos, 0);          // Manufacturer - 0 means none
		writeInt32(&writePos, 0);          // Product - 0 means none
		writeInt32(&writePos, (1000000000 + (sample->sampleRate >> 1)) / sample->sampleRate); // Nanoseconds per sample
		writeInt32(&writePos, 0); // MIDI note - 0 conventionally seems to mean none
		writeInt32(&writePos, 0); // MIDI pitch fraction
		writeInt32(&writePos, 0); // SMPTE format - 0 means none / no offset
		writeInt32(&writePos, 0); // SMPTE offset
		writeInt32(&writePos, 1); // Number of loops
		writeInt32(&writePos, 0); // Number of additional sampler data bytes

		// Loop definition ----------------------------------------------------
		writeInt32(&writePos, 0);                            // Cue point ID
		writeInt32(&writePos, 0);                            // Type - 0 means loop forward
		writeInt32(&writePos, sample->fileLoopStartSamples); // Start point
		writeInt32(&writePos, loopEndSampleAsWrittenToFile); // End point
		writeInt32(&writePos, 0);                            // Loop point sample fraction
		writeInt32(&writePos, 0);                            // Play count - 0 means continuous
	}

	// DeluQ patch 0121 begin: how the take ended, which updateDataLengthInFirstCluster() writes
	if (folderID == AudioRecordingFolder::CLIPS) {
		writeInt32(&writePos, hosted::TakeEnd::kName);
		writeInt32(&writePos, hosted::TakeEnd::kBytes);
		takeEndWritten.write(writePos);
		writePos += hosted::TakeEnd::kBytes;
	}
	// DeluQ patch 0121 end

	// Data chunk ------------------------------------------------------
	writeInt32(&writePos, 0x61746164);                          // "data"
	writeInt32(&writePos, audioDataLengthBytesAsWrittenToFile); // Chunk size

	return Error::NONE;
}

StereoFloatSample SampleRecorder::getInputLevels() {
	// The audio routine only touches the pending levels between calls to this (it isn't run from an interrupt), so
	// there's no need to guard against it updating them part-way through
	if (pendingLevelNumSamples > 0) {
		approxRMSLevel =
		    envelopeFollower.calcApproxRMSFromMeans(pendingPeakMeanL, pendingPeakMeanR, pendingLevelNumSamples);
		pendingPeakMeanL = 0;
		pendingPeakMeanR = 0;
		pendingLevelNumSamples = 0;
	}
	return approxRMSLevel;
}

void SampleRecorder::setRecordingThreshold(RecorderConfig config) {
	// reset threshold recording RMS level for both channels
	approxRMSLevel = {0.0f, 0.0f};
	pendingPeakMeanL = 0;
	pendingPeakMeanR = 0;
	pendingLevelNumSamples = 0;

	if (config.neverUseThreshold) {
		D_PRINTLN("ignoring threshold");
	}
	else {
		D_PRINTLN("following settings");
	}
	// don't use threshold recording if we're resampling internal input
	if (config.neverUseThreshold || currentSong->thresholdRecordingMode == ThresholdRecordingMode::OFF
	    || mode >= AUDIO_INPUT_CHANNEL_FIRST_INTERNAL_OPTION) {
		startValueThreshold = 0;
		thresholdRecording = false;
		minThresholdMargin = 0;
	}
	else {
		// max possible sample value = 1 << kBitDepth = 16777216

		// these thresholds were determined through iterative testing to find
		// the right sample value to start recording audio input based on different input
		// levels

		switch (currentSong->thresholdRecordingMode) {
		// used for input sources with low input volume
		case ThresholdRecordingMode::LOW:
			startValueThreshold = 11.5;
			break;

		// used for input sources with medium-high input volume
		case ThresholdRecordingMode::MEDIUM:
			startValueThreshold = 14.5;
			break;

		// used for input sources with high input volume (good for microphones with gain)
		case ThresholdRecordingMode::HIGH:
			startValueThreshold = 17.5;
			break;

		default:
			break;
		}

		thresholdRecording = true;
		minThresholdMargin = std::max<uint32_t>(sample->fileLoopStartSamples, 256);
	}
}

// Beware! This could get called during card routine - e.g. if user stopped playback. So we'll just store a changed
// status, then do the descrutcion and file deletion when we know we're out of the card routine. Also, this gets called
// in audio routine! So don't do anything drastic.
void SampleRecorder::abort() {
	// DeluQ patch 0101: once a saved song has the take, whoever gives it up only lets go of it, and it is finished as any is.
	// It may be told so twice: by the track it records as that goes, then by its clip. What has yet to end ends here; what has
	// ended is written out; and what is written out is done with, once no clip holds it
	if (inASavedSong) {
		if (status < RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING) {
			endHere();
		}
		else if (status == RecorderStatus::COMPLETE && !pointerHeldElsewhere) {
			status = RecorderStatus::AWAITING_DELETION;
		}
		return;
	}
	status = RecorderStatus::ABORTED; // Note: it may already equal this!
}

// DeluQ patch 0101: only for a take a saved song has, which is still being captured. As abort(), called in the audio routine
void SampleRecorder::endHere() {
	// Nothing to keep
	// DeluQ patch 0134: one that the card has failed ends as any, though nothing can be added to what was last saved there: given up,
	// the clip had nothing, and the next save took the take out of the song
	if (numSamplesCaptured == 0) {
		status = RecorderStatus::ABORTED;
		return;
	}
	if (currentRecordCluster == nullptr) { // no memory for the next cluster, which the last frame may reach into
		if (writePos > clusterEndPos) {
			numSamplesCaptured--;
			writePos -= recordingNumChannels * 3;
			capturedTooMuch = true;
		}
		int32_t const unused = sample->clusters.getNumElements() - currentRecordClusterIndex;
		if (unused > 0) {
			sample->clusters.deleteAtIndex(currentRecordClusterIndex, unused, false);
		}
	}
	// One that waits for the margin behind it has its loop's end already
	uint32_t const loopEnd = status == RecorderStatus::CAPTURING_DATA_WAITING_TO_STOP
	                             ? std::min<uint32_t>(sample->fileLoopEndSamples, numSamplesCaptured)
	                             : numSamplesCaptured;
	totalSampleLengthNowKnown(numSamplesCaptured, loopEnd);
	status = RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING;
	if (outputRecordingFrom != nullptr) {
		outputRecordingFrom->removeRecorder();
	}
}

// DeluQ patch 0027: a file still being written is closed first, and opened again where it is then. Its directory entry
// has its size and first cluster only once it is closed: moved before, the entry was empty, and what was written, and all
// that followed, went to the old one, by then deleted or another file's.
// Not from inside the card routine.
FRESULT SampleRecorder::moveFileOf(Sample const& sample, char const* from, char const* to) {
	SampleRecorder* recorder = AudioEngine::firstRecorder;
	while (recorder != nullptr && recorder->sample != &sample) {
		recorder = recorder->next;
	}
	// One given up is still open too, until its recorder deletes it: by the name it has then
	if (recorder == nullptr || !recorder->file.has_value() || recorder->hadCardError
	    || recorder->file->inner().obj.fs == nullptr) {
		// DeluQ patch 0134 begin: its recorder has yet to write how the take ended, or finds that it can't: where it is then. And the
		// song has a take that the card has failed as it has any
		FRESULT const result = hosted::renameFile(from, to); // DeluQ patch 0120
		if (recorder != nullptr && !recorder->filePathCreated.isEmpty()) {
			recorder->inASavedSong = recorder->inASavedSong || recorder->status != RecorderStatus::ABORTED;
			if (result == FR_OK) {
				recorder->filePathCreated.set(to);
			}
		}
		return result;
		// DeluQ patch 0134 end
	}
	// DeluQ patch 0101: from here on, as the audio routine runs while the card is waited for, and may give the take up
	// DeluQ patch 0120: also if it can't be moved, as the song names it where it is then
	recorder->inASavedSong = recorder->status != RecorderStatus::ABORTED;
	FSIZE_t const written = f_tell(&recorder->file->inner());
	if (!recorder->file->close()) {
		recorder->hadCardError = true;
		return FR_DISK_ERR;
	}
	FRESULT const result = hosted::renameFile(from, to); // DeluQ patch 0120
	if (result == FR_OK) {
		recorder->filePathCreated.set(to);
	}
	auto opened = FatFS::File::open(recorder->filePathCreated.get(), FA_WRITE);
	if (!opened || !opened->lseek(written)) {
		recorder->hadCardError = true;
		return result; // DeluQ patch 0120: moved or not all the same. That its rest is lost isATakeMissing() says
	}
	recorder->file = opened.value();
	return result;
}

// DeluQ patch 0101
void SampleRecorder::giveFilesToAll() {
	for (SampleRecorder* recorder = AudioEngine::firstRecorder; recorder != nullptr; recorder = recorder->next) {
		if (recorder->folderID == AudioRecordingFolder::CLIPS && recorder->status < RecorderStatus::COMPLETE
		    && recorder->filePathCreated.isEmpty() && !recorder->hadCardError) {
			recorder->cardRoutine(); // an error is told by whoever finds the take without a file: isATakeMissing()
		}
	}
}

// DeluQ patch 0101
bool SampleRecorder::isATakeMissing() {
	for (SampleRecorder* recorder = AudioEngine::firstRecorder; recorder != nullptr; recorder = recorder->next) {
		if (recorder->folderID == AudioRecordingFolder::CLIPS && recorder->status != RecorderStatus::ABORTED
		    && recorder->sample != nullptr
		    && (recorder->hadCardError || recorder->sample->filePath.isEmpty()
		        || !recorder->sample->tempFilePathForRecording.isEmpty())) {
			return true;
		}
	}
	// DeluQ patch 0119: a clip plays such a take from memory
	for (AudioClip* clip : AudioClips::everywhere(currentSong)) {
		if (clip->sampleHolder.audioFile != nullptr && clip->sampleHolder.audioFile->filePath.isEmpty()) {
			return true;
		}
		// DeluQ patch 0128: or one that has its file, without its rest
		if (clip->sampleHolder.audioFile != nullptr && static_cast<Sample*>(clip->sampleHolder.audioFile)->cardLacksSome) {
			return true;
		}
	}
	return false;
}

// DeluQ patch 0128
bool SampleRecorder::finishWriting(Sample const& sample) {
	SampleRecorder* recorder = AudioEngine::firstRecorder;
	while (recorder != nullptr && recorder->sample != &sample) {
		recorder = recorder->next;
	}
	if (recorder == nullptr) {
		return true;
	}
	while (recorder->status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING) {
		recorder->cardRoutine(); // a cluster at a time. If the card fails, isATakeMissing() says so
	}
	return recorder->status >= RecorderStatus::COMPLETE;
}

// Returns error if one occurred just now - not if one was already noted before
Error SampleRecorder::cardRoutine() {

	// If aborted, delete the file.
	if (status == RecorderStatus::ABORTED) {

aborted:
		if (sample != nullptr) { // This might get called multiple times, so check we haven't already detached it.

			// Note: if this abort() is due to a song-swap (loading a different song),
			// then samples is about to be searched for temp ones to delete, and we'll need to have deleted it here
			// before that trips over us. Previously caused an E281. So, for that to happen,
			// SampleManager::deleteAnyTempRecordedSamplesFromMemory() (indirectly) calls us here first.

			detachSample(); // Does not set sample to NULL - we do that below

			// It should be impossible that anyone else still holds a "reason" to this Sample, as we can only be
			// "aborted" before AudioClip::finishLinearRecording() is called, and it's only then at the AudioClip
			// becomes a "reason".
			bool sampleStillInUse = (sample->numReasonsToBeLoaded != 0);
#if ALPHA_OR_BETA_VERSION
			if (sampleStillInUse) {
				FREEZE_WITH_ERROR("E282");
			}
#endif

			// If something does still hold a reason, don't delete the Sample out from under it - it'll get freed
			// through the normal stealable path once its last reason is removed.
			if (haveAddedSampleToArray && !sampleStillInUse) { // We only add it to the array when the file is created.
				audioFileManager.deleteUnusedAudioFileFromMemoryIndexUnknown(*sample);
			}

			sample = nullptr; // So we don't try to detach it again when we're destructed
		}

		// Delete the file if one was created
		if (!filePathCreated.isEmpty()) {

			file.reset(); // DeluQ patch 0027: closed first, or its directory entry has no clusters yet to free
			// DeluQ patch 0101: a saved song's stays, with what there is of it, and keeps its number
			FRESULT result = inASavedSong ? FR_DENIED : f_unlink(filePathCreated.get());

			// If this was the most recent recording in this category, tick the counter backwards - so long as
			// the delete was successful
			// DeluQ patch 0098: no longer for an AudioClip's whatever came of it: no file in TEMP is overwritten
			if (result == FR_OK) {
				if (audioFileManager.highestUsedAudioRecordingNumber[util::to_underlying(folderID)]
				    == audioFileNumber) {
					audioFileManager.highestUsedAudioRecordingNumber[util::to_underlying(folderID)]--;
					D_PRINTLN("ticked file counter backwards");
				}
			}
			filePathCreated.clear();
		}

		// Normally we now just await deletion - except if a pointer is still being held elsewhere - which I think can
		// only happen from AudioRecorder. Or if the abort comes from a failure within this class and the AudioClip
		// hasn't realised yet?
		if (!pointerHeldElsewhere) {
			status = RecorderStatus::AWAITING_DELETION;
		}
		return Error::NONE;
	}

	if (status >= RecorderStatus::COMPLETE) {
		// DeluQ patch 0121: its clip can end it once it is written, too
		return writeTakeEnd(); // DeluQ patch 0134
	}

	Error error = Error::NONE;

	if (!hadCardError) {

		// If file not created yet, do that
		if (filePathCreated.isEmpty()) {

			error = StorageManager::initSD();
			if (error != Error::NONE) {
				goto gotError;
			}

			// Check there's space on the card
			error = StorageManager::checkSpaceOnCard();
			if (error != Error::NONE) {
				goto gotError;
			}

			String filePath;
			String tempFilePathForRecording;

			// Note: we couldn't pass the actual Sample pointer into this function, cos the Sample might get destructed
			// during the card access! (Though probably not anymore right?)
			// Recording could finish or abort during this!
			if (stemExport.processStarted) {
				error = stemExport.getUnusedStemRecordingFilePath(&filePath, folderID);
			}
			else {
				const char* name;
				if (AudioEngine::isCodecInput(mode) && !AudioEngine::lineInPluggedIn) {
					if (AudioEngine::micPluggedIn) {
						name = "ExtMic";
					}
					else {
						name = "IntMic";
					}
				}
				else if (mode == AudioInputChannel::SPECIFIC_OUTPUT) {
					// The source output can already have let go of this recorder (outputRecordingFrom is then null)
					// if capture finished before the file got created
					name = outputRecordingFrom ? outputRecordingFrom->name.get() : inputChannelToString(mode);
				}
				else {
					name = inputChannelToString(mode);
				}
				error = audioFileManager.getUnusedAudioRecordingFilePath(filePath, &tempFilePathForRecording, folderID,
				                                                         &audioFileNumber, name, &currentSong->name);
			}
			if (status == RecorderStatus::ABORTED) {
				goto aborted; // In case aborted during
			}
			if (error != Error::NONE) {
				goto gotError;
			}

			// Now store our own copy of the actually (possibly temp) filename
			if (!tempFilePathForRecording.isEmpty()) {
				filePathCreated.set(&tempFilePathForRecording); // Can't fail!
			}
			else {
				filePathCreated.set(&filePath); // Can't fail!
			}

			// Recording could finish or abort during this!
			// DeluQ patch 0098: never over a file there is, in TEMP either: it may be a take that is nowhere else
			auto created = StorageManager::createFile(filePathCreated.get(), false);
			if (!created) {
				filePathCreated.clear();
				error = created.error(); // DeluQ patch 0119
				goto gotError;
			}
			else {
				this->file = created.value();
			}

			if (status == RecorderStatus::ABORTED) {
				goto aborted; // In case aborted during
			}

			// Ok, the Sample still exists.
			sample->filePath.set(&filePath);                                 // Can't fail!
			sample->tempFilePathForRecording.set(&tempFilePathForRecording); // Can't fail!

			error = audioFileManager.audioFiles.insertElement(sample);
			if (error != Error::NONE) {
				goto gotError;
			}

			haveAddedSampleToArray = true;
		}

		// Might want to write just one cluster
		if (firstUnwrittenClusterIndex < currentRecordClusterIndex) {
			error = writeOneCompletedCluster();

			// DeluQ patch 0044: and every few seconds, what is written so far made a file that plays
			if (error == Error::NONE) {
				error = saveWhatIsWritten();
			}

			if (error != Error::NONE) {
gotError:
				hadCardError = true;
			}

			else {
				// If more clusters still to write, come back later to do them
				if (true || firstUnwrittenClusterIndex < currentRecordClusterIndex) {
					goto allDoneForNow;
				}
			}
		}
	}

	// If we've actually finished recording...
	if (status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING) {
		if (!hadCardError) {
			error = finalizeRecordedFile();
			if (error != Error::NONE) {
				hadCardError = true;
				error = Error::SD_CARD;
			}
		}

		if (reachedMaxFileSize) {
			// DeluQ patch 0101: a saved song's stays, whole up to there
			if (autoDeleteWhenDone && !inASavedSong) {
				abort();
			}
			else {
				status = whenWritten();
			}
			error = Error::MAX_FILE_SIZE_REACHED;
		}
		else {
			status = whenWritten(); // DeluQ patch 0101
		}
		// DeluQ patch 0121: if the card failed, or the take ended meanwhile
		// DeluQ patch 0134
		if (Error const endError = writeTakeEnd(); error == Error::NONE) {
			error = endError;
		}
	}

allDoneForNow:
	return error;
}

// DeluQ patch 0101: abort() can have ended a saved song's take while its clip still holds it, which lets it go later
RecorderStatus SampleRecorder::whenWritten() const {
	return autoDeleteWhenDone && !(inASavedSong && pointerHeldElsewhere) ? RecorderStatus::AWAITING_DELETION
	                                                                     : RecorderStatus::COMPLETE;
}

Error SampleRecorder::writeAnyCompletedClusters() {
	while (firstUnwrittenClusterIndex < currentRecordClusterIndex) {

		Error error = writeOneCompletedCluster();

		// If there was an error, we can only return now after removing that reason, because we'd already incremented
		// firstUnwrittenClusterIndex, and we can't leave that incremented without removing the reason
		if (error != Error::NONE) {
			return error;
		}
	}

	return Error::NONE;
}

Error SampleRecorder::writeOneCompletedCluster() {
	int32_t writingClusterIndex = firstUnwrittenClusterIndex;

#if ALPHA_OR_BETA_VERSION
	// Trying to pin down E347 which Leo got, below
	Cluster* cluster = sample->clusters.getElement(writingClusterIndex)->cluster;
	if (!cluster->numReasonsHeldBySampleRecorder) {
		FREEZE_WITH_ERROR("E374");
	}
#endif

	firstUnwrittenClusterIndex++; // Have to increment this before writing, cos while writing, the audio routine will be
	                              // called, and we need to be counting this cluster as "written", as in too late for it
	                              // to be modified (by writing a final length to it)

	Error error = writeCluster(writingClusterIndex, Cluster::size);

	// We no longer have a reason to require this Cluster to be kept in memory
	if (!keepingReasonsForFirstClusters || writingClusterIndex >= kNumClustersLoadedAhead) {
		Cluster* cluster = sample->clusters.getElement(writingClusterIndex)->cluster;

		// Some bug-hunting
		if (!cluster->numReasonsHeldBySampleRecorder) {
			// Leo got!!! And Vinz, and keyman. May be solved now that fixed so detachSample() doesn't get called during
			// card routine.
			FREEZE_WITH_ERROR("E347");
		}
		cluster->numReasonsHeldBySampleRecorder--;

		audioFileManager.removeReasonFromCluster(*cluster, "E015");
	}

	// If there was an error, we can only return now after removing that reason, because we'd already incremented
	// firstUnwrittenClusterIndex, and we can't leave that incremented without removing the reason
	return error;
}

// DeluQ patch 0044: a file's folder entry has its size only once it is synced or closed, and its header said 5 seconds until
// the recording was over: the power gone before that, the whole take was. The size first, then the header: whenever the
// power goes, the header says no more than is there, and the file plays.
Error SampleRecorder::saveWhatIsWritten() {
	uint32_t const frameBytes = recordingNumChannels * sample->byteDepth;
	uint32_t const written = f_tell(&file->inner());
	if (written - bytesSaved < uint64_t{millisecondsBetweenSaves} * sample->sampleRate * frameBytes / 1000) {
		return Error::NONE;
	}
	if (!file->sync()) {
		return Error::SD_CARD;
	}
	bytesSaved = written;

	// The header is in the first cluster, with the first of the sound. If there is no memory to read it back into, the
	// next save does it
	Cluster* cluster = sample->clusters.getElement(0)->getCluster(sample, 0, CLUSTER_LOAD_IMMEDIATELY); // Adds a "reason"
	if (cluster == nullptr) {
		return Error::NONE;
	}
	uint32_t const frames = (written - sample->audioDataStartPosBytes) / frameBytes;
	audioDataLengthBytesAsWrittenToFile = frames * frameBytes;
	loopEndSampleAsWrittenToFile = frames;
	hosted::TakeEnd const takeEndInIt = updateDataLengthInFirstCluster(cluster); // DeluQ patch 0134
	DRESULT result = disk_write(0, (BYTE*)cluster->data, sample->clusters.getElement(0)->sdAddress, 1);
	if (result == RES_OK) {
		takeEndWritten = takeEndInIt; // DeluQ patch 0134
		result = disk_ioctl(0, CTRL_SYNC, nullptr);
	}
	audioFileManager.removeReasonFromCluster(*cluster, "DQ44");
	return result == RES_OK ? Error::NONE : Error::SD_CARD;
}

Error SampleRecorder::finalizeRecordedFile() {

	if (ALPHA_OR_BETA_VERSION && (status == RecorderStatus::ABORTED || hadCardError)) {
		FREEZE_WITH_ERROR("E273");
	}

	D_PRINTLN("finalizing");

	// In the very rare case where we've already got between 1 and 5 bytes overhanging the end of our current cluster,
	// we need to allocate a new one right now
	int32_t bytesTilClusterEnd = (uint32_t)clusterEndPos - (uint32_t)writePos;
	if (bytesTilClusterEnd < 0) {
		Error error = createNextCluster();

		if (error == Error::MAX_FILE_SIZE_REACHED) {
		} // So incredibly unlikely. But no real problem - we maybe just lose a byte or two

		else if (error != Error::NONE) {
			return error;
		}
		else { // No error
			// Having just created a new cluster, there'll be one more completed one to write
			error = writeAnyCompletedClusters();
			if (error != Error::NONE) {
				return error;
			}
		}
	}

	// And we probably need to write some of the final cluster(s) to file. (If it's NULL, it means that it couldn't be
	// created, cos or RAM or file size limit.)
	if (currentRecordCluster) {

		int32_t bytesToWrite = (uint32_t)writePos - (uint32_t)currentRecordCluster->data;
		if (bytesToWrite > 0) { // Will always be true
			Error error = writeCluster(currentRecordClusterIndex, bytesToWrite);
			if (error != Error::NONE) {
				return error;
			}
		}

		firstUnwrittenClusterIndex++;

		// Having incremented firstUnwrittenClusterIndex, we need to remove the "reason" for that final cluster.
		// Normally that happens in writeAnyCompletedClusters(), but well this cluster wasn't "complete" so we're doing
		// the whole thing here instead
		if (!keepingReasonsForFirstClusters || currentRecordClusterIndex >= kNumClustersLoadedAhead) {

			// Some bug-hunting
			if (!currentRecordCluster->numReasonsHeldBySampleRecorder) {
				FREEZE_WITH_ERROR("E348");
			}
			currentRecordCluster->numReasonsHeldBySampleRecorder--;

			audioFileManager.removeReasonFromCluster(*currentRecordCluster, "E047");
		}
		currentRecordClusterIndex++;    // We've finished with that cluster
		currentRecordCluster = nullptr; // But currentRecordClusterIndex now refers to a cluster that'll never exist
	}

	// DeluQ patch 0035: whatever worked its length out, a recording is no longer than what it captured
	if (sample->lengthInSamples > numSamplesCaptured) {
		totalSampleLengthNowKnown(numSamplesCaptured,
		                          std::min<uint32_t>(sample->fileLoopEndSamples, numSamplesCaptured));
	}

	uint32_t idealFileSizeBeforeAction = sample->audioDataStartPosBytes + sample->audioDataLengthBytes;
	uint32_t dataLengthBeforeAction = sample->audioDataLengthBytes;

	// Figure out what processing needs to happen on the recorded audio
	MonitoringAction action = MonitoringAction::NONE;
	int32_t lshiftAmount = 0;

	if (allowFileAlterationAfter
	    && idealFileSizeBeforeAction <= 67108864) { // Arbitrarily, don't alter files bigger than 64MB
		if (recordingNumChannels == 1) {
			action = MonitoringAction::NONE;
		}
		else {
			// If R is really quiet or is nearly identical to L, delete R
			if (inputHasNoRightChannel() || recordSumLMinusR < (recordSumL >> 6)) {
				D_PRINTLN("removing right channel");
				action = MonitoringAction::REMOVE_RIGHT_CHANNEL;
			}

			// Or, if R is the differential signal of L, do that
			else if (AudioEngine::isCodecInput(mode) && AudioEngine::lineInPluggedIn && inputLooksDifferential()) {
				D_PRINTLN("subtracting right channel");
				action = MonitoringAction::SUBTRACT_RIGHT_CHANNEL;
			}

			else {
				D_PRINTLN("keeping right channel");
				action = MonitoringAction::NONE;
			}
		}

		uint32_t maxPeak;
		if (action == MonitoringAction::SUBTRACT_RIGHT_CHANNEL) {
			maxPeak = -1 - recordPeakLMinusR;
		}
		else {
			maxPeak = -1 - std::min(recordPeakL, recordPeakR);
		}

		if (allowNormalization) {
			for (lshiftAmount = 0; ((uint32_t)2147483648 >> (lshiftAmount + 1)) > maxPeak; lshiftAmount++) {}
		}
	}
	// DeluQ patch 0100: first the recording as it was made is finished, whatever becomes of the altered one below: a power cut
	// or a full card in the middle of that left its header up to 5 seconds behind
	bool headerIsRight = true;
	Error truncated = Error::NONE; // DeluQ patch 0119
	// If we made the file too long, because we then compensated for button latency and are throwing away the last
	// little bit, then truncate it
	if (capturedTooMuch) {
		D_PRINTLN("truncating");
		uint32_t correctLength =
		    sample->audioDataStartPosBytes
		    + sample->audioDataLengthBytes; // These were written to in totalSampleLengthNowKnown().
		truncated = truncateFileDownToSize(correctLength); // DeluQ patch 0119
	}

	auto closed = this->file->close();
	if (!closed) {
		return Error::SD_CARD;
	}

	// If the actual audio data length we ended up with is not the same as was written in the headers in the first
	// cluster (very likely; various reasons)
	if (sample->audioDataLengthBytes != audioDataLengthBytesAsWrittenToFile
	    || (takeEndPos() != 0 && sample->takeEnd != takeEndWritten) // DeluQ patch 0121
	    || (recordingExtraMargins && sample->fileLoopEndSamples != loopEndSampleAsWrittenToFile)) {

		// Update data length as written in first cluster
		SampleCluster* firstSampleCluster = sample->clusters.getElement(0);
		Cluster* cluster =
		    firstSampleCluster->getCluster(sample, 0, CLUSTER_LOAD_IMMEDIATELY); // Remember, this adds a "reason"
		headerIsRight = cluster != nullptr; // DeluQ patch 0100
		if (cluster) {

			// Bug hunting - newly gotten Cluster
			cluster->numReasonsHeldBySampleRecorder++;

			// Do a last-ditch check that the SD address doesn't look invalid
			if (firstSampleCluster->sdAddress == 0) {
				FREEZE_WITH_ERROR("E268");
			}
			if ((firstSampleCluster->sdAddress - fileSystem.database) & (fileSystem.csize - 1)) {
				FREEZE_WITH_ERROR("E269");
			}

			audioDataLengthBytesAsWrittenToFile = sample->audioDataLengthBytes;
			loopEndSampleAsWrittenToFile = sample->fileLoopEndSamples;
			hosted::TakeEnd const takeEndInIt = updateDataLengthInFirstCluster(cluster); // DeluQ patch 0134

			// Write just that one first sector back to the card
			// DeluQ patch 0100: if that failed the recording isn't altered
			headerIsRight = disk_write(0, (BYTE*)cluster->data, firstSampleCluster->sdAddress, 1) == RES_OK;
			if (headerIsRight) { // DeluQ patch 0134: else writeTakeEnd() writes it
				takeEndWritten = takeEndInIt;
			}

			// Some bug-hunting
			if (!cluster->numReasonsHeldBySampleRecorder) {
				FREEZE_WITH_ERROR("E349");
			}
			cluster->numReasonsHeldBySampleRecorder--;

			audioFileManager.removeReasonFromCluster(*cluster, "E026");
		}
	}

	// TODO: in a perfect world, where we're not deleting a channel, we'd go backwards from the last Cluster, because
	// that's the most likely to still be in memory

	// If some processing of the recorded audio data needs to happen...
	// DeluQ patch 0100: it is written to a file of its own, put in the recording's place once it is whole. Written over the
	// recording itself, from its start on, a power cut left the two mixed. With no room for it the recording stays as it was made
	// DeluQ patch 0108: nor is it altered if somebody else has the Sample by now, as the sample browser's preview or a kit can:
	// they hold clusters that would go, or change as they are played
	bool const isHeld = sample->numReasonsToBeLoaded > 1; // the recorder's own is one
	bool altering = (lshiftAmount || action != MonitoringAction::NONE) && headerIsRight && !isHeld
	                && disk_ioctl(0, CTRL_SYNC, nullptr) == RES_OK;
	uint32_t dataLengthAfterAction =
	    action != MonitoringAction::NONE ? (dataLengthBeforeAction >> 1) : dataLengthBeforeAction;
	std::string const altered = hosted::savingPath(sample->filePath.get());
	if (altering) {
		altering = openWithRoomFor(altered.c_str(), sample->audioDataStartPosBytes + dataLengthAfterAction);
	}
	if (altering) {
		Error error = alterFile(action, lshiftAmount, idealFileSizeBeforeAction, dataLengthAfterAction);
		if (error == Error::NONE && hosted::replaceFile(altered.c_str(), sample->filePath.get()) != FR_OK) {
			error = Error::SD_CARD;
		}
		if (error != Error::NONE) {
			// The recording is on the card as it was, but the Sample no longer knows where
			static_cast<void>(this->file->close());
			f_unlink(altered.c_str());
			sample->markAsUnloadable();
			return error;
		}
	}
	else { // DeluQ patch 0100
		action = MonitoringAction::NONE;
		dataLengthAfterAction = dataLengthBeforeAction;
	}

	sample->numChannels = (action != MonitoringAction::NONE || recordingNumChannels == 1) ? 1 : 2;
	sample->lengthInSamples = dataLengthAfterAction / (sample->byteDepth * sample->numChannels);
	sample->audioDataLengthBytes =
	    sample->lengthInSamples
	    * (sample->byteDepth
	       * sample->numChannels); // Ensure whole number of samples (surely it already would be though?)

	if (sample->tempFilePathForRecording.isEmpty()) {
		sampleBrowser.lastFilePathLoaded.set(&sample->filePath);
	}

	// DeluQ patch 0044: the header, or the altered sound, was written past the file system, after the file was closed
	bool const flushed = disk_ioctl(0, CTRL_SYNC, nullptr) == RES_OK;

	// DeluQ patch 0119: a file whose header, end or flush the card failed is no good recording, though it may play
	return headerIsRight && flushed && truncated == Error::NONE ? Error::NONE : Error::SD_CARD;
}

// DeluQ patch 0100: a new file, open, with this many bytes of the card its own already; or none, and false. The card's count of
// free clusters won't do: FatFs has none (0xFFFFFFFF) for a FAT16 card until all of its FAT is read. The clusters are only
// looked for sooner than they would be as each is written, a sector of the FAT at a time, with the audio served in between.
bool SampleRecorder::openWithRoomFor(char const* path, uint32_t size) {
	auto created = StorageManager::createFile(path, true);
	if (!created) {
		return false;
	}
	this->file = created.value();
	if (this->file->lseek(size) && this->file->size() == size && this->file->lseek(0)) {
		return true;
	}
	static_cast<void>(this->file->close());
	f_unlink(path);
	return false;
}

// DeluQ patch 0134: returns the take's end that the cluster has now, which the file has only once that is written
hosted::TakeEnd SampleRecorder::updateDataLengthInFirstCluster(Cluster* cluster) {
	uint32_t data32;

	// Write top-level RIFF chunk size
	*(uint32_t*)&cluster->data[4] = audioDataLengthBytesAsWrittenToFile + sample->audioDataStartPosBytes - 8;

	// Write data chunk size
	*(uint32_t*)&cluster->data[sample->audioDataStartPosBytes - 4] = audioDataLengthBytesAsWrittenToFile;

	if (recordingExtraMargins) {
		// Write loop end point
		*(uint32_t*)&cluster->data[92] = loopEndSampleAsWrittenToFile;
	}

	// DeluQ patch 0121 begin
	hosted::TakeEnd const takeEnd = sample->takeEnd; // DeluQ patch 0134: the audio routine may end the take meanwhile
	if (uint32_t const at = takeEndPos()) {
		takeEnd.write(&cluster->data[at]);
	}
	// DeluQ patch 0121 end
	return takeEnd; // DeluQ patch 0134
}

// DeluQ patch 0121 begin
uint32_t SampleRecorder::takeEndPos() const {
	return folderID == AudioRecordingFolder::CLIPS ? sample->audioDataStartPosBytes - 8 - hosted::TakeEnd::kBytes : 0;
}

// By the file system, as the card may be another one since it failed. All of the header is in the file's first sector, which has
// the old one or the new one if the power goes
// DeluQ patch 0134: if the card fails it the recorder stays for some more tries, one each time the card routine comes round. After the
// last one it returns the error, once: the song saved amid the take works the clip's length out then, and any later save has it
Error SampleRecorder::writeTakeEnd() {
	if (sample == nullptr || status == RecorderStatus::ABORTED || filePathCreated.isEmpty() || takeEndPos() == 0) {
		return Error::NONE;
	}
	Error error = Error::NONE;
	// The audio routine runs meanwhile, and the clip can end its take then
	while (sample->takeEnd != takeEndWritten) {
		hosted::TakeEnd const takeEnd = sample->takeEnd;
		std::array<char, hosted::TakeEnd::kBytes> contents;
		takeEnd.write(contents.data());
		file.reset(); // closed, if the card failed it
		auto opened = FatFS::File::open(filePathCreated.get(), FA_WRITE);
		bool written = opened.has_value();
		// A file that the card cut off before there has nothing to play either
		if (written && opened->size() > takeEndPos() + contents.size()) {
			written = false;
			if (opened->lseek(takeEndPos())) {
				auto const bytes = opened->write(std::as_writable_bytes(std::span(contents)));
				bool const closed = opened->close().has_value();
				written = closed && bytes && bytes.value() == contents.size();
			}
		}
		if (!written) {
			takeEndTriesLeft--;
			if (takeEndTriesLeft > 0) {
				status = RecorderStatus::COMPLETE; // not deleted yet
				return Error::NONE;
			}
			error = hadCardError ? Error::NONE : Error::SD_CARD; // told of already, or now
		}
		takeEndWritten = takeEnd;
	}
	if (status == RecorderStatus::COMPLETE) {
		status = whenWritten();
	}
	return error;
}
// DeluQ patch 0121 end

extern int32_t pendingGlobalMIDICommandNumClustersWritten;

// You'll want to remove the "reason" after calling this
Error SampleRecorder::writeCluster(int32_t clusterIndex, size_t numBytes) {
	// D_PRINTLN("writeCluster");

	SampleCluster* sampleCluster = sample->clusters.getElement(clusterIndex);

	auto written = file->write({(std::byte*)sampleCluster->cluster->data, numBytes});
	if (!written || numBytes != written.value()) {
		return Error::SD_CARD;
	}

	// MUST re-get this - while writing above, the audio routine is being called, and that could
	// allocate new SampleClusters and move them around!
	sampleCluster = sample->clusters.getElement(clusterIndex);

	// Grab the SD address, for later
	sampleCluster->sdAddress = clst2sect(&fileSystem, file->inner().clust);
	return Error::NONE;
}

Error SampleRecorder::createNextCluster() {

	Cluster* oldRecordCluster = currentRecordCluster; // Cos we're gonna set that to NULL just below here, but still
	                                                  // want to be able to access the old one a bit further down

	currentRecordClusterIndex++; // Mark record-cluster we were on as finished

	currentRecordCluster = nullptr; // Note that we haven't yet created our next record-cluster - we'll do that below
	                                // if no error first; and if there is an error and we don't create one, this has to
	                                // remain NULL to indicate that we never created one

	// If this new cluster would actually put us past the 4GB limit...
	if (currentRecordClusterIndex >= (1 << (MAX_FILE_SIZE_MAGNITUDE - Cluster::size_magnitude))) {

		// See if we actually already had any bytes to write into that new cluster we can't have...
		int32_t bytesTilClusterEnd = (uint32_t)clusterEndPos - (uint32_t)writePos;
		if (bytesTilClusterEnd < 0) {
			numSamplesCaptured--;
			writePos -= (int32_t)recordingNumChannels * 3;
		}

		totalSampleLengthNowKnown(numSamplesCaptured, numSamplesCaptured);

		reachedMaxFileSize = true;
		return Error::MAX_FILE_SIZE_REACHED;
	}

	// We need to allocate our next Cluster
	Error error = sample->clusters.insertSampleClustersAtEnd(1);
	if (error != Error::NONE) {
		return error;
	}

	currentRecordCluster = sample->clusters.getElement(currentRecordClusterIndex)
	                           ->getCluster(sample, currentRecordClusterIndex, CLUSTER_DONT_LOAD);

	// If couldn't allocate cluster (would normally only happen if no SD card present so recording only to RAM)
	if (!currentRecordCluster) {
		D_PRINTLN("SampleRecorder::createNextCluster() fail");
		return Error::INSUFFICIENT_RAM;
	}

	// Bug hunting - newly gotten Cluster
	if (currentRecordCluster->numReasonsHeldBySampleRecorder) {
		FREEZE_WITH_ERROR("E362");
	}
	currentRecordCluster->numReasonsHeldBySampleRecorder++;

	// Copy those extra bytes from the end of the old record cluster to the start of the new cluster
	memcpy(currentRecordCluster->data, &oldRecordCluster->data[Cluster::size],
	       5); // 5 is the max number of bytes we could have overshot

	int32_t bytesOvershot = (uint32_t)writePos - (uint32_t)clusterEndPos;

	currentRecordCluster->loaded =
	    true; // I think this is ok - mark it as loaded even though we're yet to record into it

	writePos = (char*)&currentRecordCluster->data[bytesOvershot];
	clusterEndPos = (char*)&currentRecordCluster->data[Cluster::size];

	return Error::NONE;
}

// Gets called when we've captured all the samples of audio that we wanted - either as a direct result of user
// action, or after being fed a few more samples to make up for latency.
void SampleRecorder::finishCapturing() {
	status = RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING;
	if (getRootUI()) {
		getRootUI()->sampleNeedsReRendering(sample);
	}
	if (outputRecordingFrom) {
		outputRecordingFrom->removeRecorder();
	}
}

// DeluQ patch 0130 begin: called as feedAudio() is, below
void SampleRecorder::feedTrack(std::span<StereoSample> input, uint8_t gainToApply) {
	if (!trackWasFed) {
		trackWasFed = true;
		feedAudio(input, true, gainToApply);
	}
}

void SampleRecorder::songRendered(size_t numSamples) {
	if (!trackWasFed) {
		static std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> silence{}; // only read
		while (numSamples > 0 && status < RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING) {
			size_t const now = std::min(numSamples, silence.size());
			feedAudio(std::span{silence}.first(now));
			numSamples -= now;
		}
	}
	trackWasFed = false;
}
// DeluQ patch 0130 end

// Only call this after checking that status < RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING
// Watch out - this could be called during SD writing - including during cardRoutine() for this class!
void SampleRecorder::feedAudio(std::span<StereoSample> input, bool applyGain, uint8_t gainToApply) {
	int32_t numSamples = input.size();
	do {
		int32_t numSamplesThisCycle = input.size();

		// If haven't actually started recording yet cos we're compensating for lag...
		if (numSamplesBeenRunning < (uint32_t)numSamplesToRunBeforeBeginningCapturing) {
			int32_t numSamplesTilBeginRecording = numSamplesToRunBeforeBeginningCapturing - numSamplesBeenRunning;
			numSamplesThisCycle = std::min(numSamplesThisCycle, numSamplesTilBeginRecording);
		}

		// Or, if properly recording...
		else {
			int32_t samplesLeft;

			if (status == RecorderStatus::CAPTURING_DATA_WAITING_TO_STOP) {

				samplesLeft = sample->lengthInSamples - numSamplesCaptured;
				if (samplesLeft <= 0) {
doFinishCapturing:
					finishCapturing();
					return;
				}

				numSamplesThisCycle = std::min(numSamplesThisCycle, samplesLeft);
			}
			if (numSamplesThisCycle <= 0) {
				FREEZE_WITH_ERROR("bbbb");
				return; // Otherwise numSamples never decreases and we loop forever
			}

			int32_t bytesPerSample = recordingNumChannels * 3;
			int32_t bytesWeWantToWrite = numSamplesThisCycle * bytesPerSample;

			int32_t bytesTilClusterEnd = (uint32_t)clusterEndPos - (uint32_t)writePos;

			// If we need a new cluster right now...
			if (bytesTilClusterEnd <= 0) {
				Error error = createNextCluster();
				if (error == Error::MAX_FILE_SIZE_REACHED) {
					goto doFinishCapturing;
				}
				else if (error != Error::NONE) { // RAM error
					D_PRINTLN("couldn't allocate RAM");
					ranOutOfMemory = true; // DeluQ patch 0119
					abort();
					return;
				}

				bytesTilClusterEnd = (uint32_t)clusterEndPos - (uint32_t)writePos; // Recalculate it
			}

			if (bytesTilClusterEnd <= bytesWeWantToWrite - bytesPerSample) {
				int32_t samplesTilClusterEnd =
				    (static_cast<uint16_t>(bytesTilClusterEnd - 1) / static_cast<uint8_t>(bytesPerSample))
				    + 1; // Rounds up
				numSamplesThisCycle = std::min(numSamplesThisCycle, samplesTilClusterEnd);
			}

			if (numSamplesThisCycle <= 0) {
				FREEZE_WITH_ERROR("aaaa");
				return; // Otherwise numSamples never decreases and we loop forever
			}

			std::byte* __restrict__ writePosNow = reinterpret_cast<std::byte*>(writePos);

			// Audio clips only need levels while waiting; the standalone OLED meter also needs them after triggering.
			// The levels are summed in the loops below, rather than in a second pass over the input, since the input
			// is usually the codec's uncached RX buffer.
			const bool measureLevels = thresholdRecording || monitorInputLevels;
			uint64_t levelSumL = 0;
			uint64_t levelSumR = 0;

			// Balanced input. For this, we skip a bunch of stat-grabbing, cos we know this is just for AudioClips.
			// We also know that applyGain is false - that's just for the MIX option
			if (mode == AudioInputChannel::BALANCED) {
				for (StereoSample sample : input.first(numSamplesThisCycle)) {
					q31_t rxBalanced = (sample.l / 2) - (sample.r / 2);

					// Copy the last 24 bits (lower 3 bytes) to writePosNow
					writePosNow = std::copy_n(&reinterpret_cast<std::byte*>(&rxBalanced)[1], 3, writePosNow);

					if (measureLevels) [[unlikely]] {
						levelSumL += (sample.l >= 0) ? sample.l : -1 - sample.l;
						levelSumR += (sample.r >= 0) ? sample.r : -1 - sample.r;
					}
				}
			}

			// Or, all other, non-balanced input types
			else {
				// recordSumL / recordSumR already accumulate the absolute values, so take this cycle's levels from
				// them. They're post-gain, but gain is only applied to internal sources, which never use the threshold
				// or the level meter.
				const uint64_t recordSumLBefore = recordSumL;
				const uint64_t recordSumRBefore = recordSumR;

				for (auto [rxL, rxR] : input.first(numSamplesThisCycle)) {
					if (applyGain) {
						rxL = lshiftAndSaturateUnknown(rxL, gainToApply);
					}

					// Copy the last 24 bits (lower 3 bytes) to writePosNow
					writePosNow = std::copy_n(&reinterpret_cast<std::byte*>(&rxL)[1], 3, writePosNow);

					recordMax = std::max(rxL, recordMax);
					recordMin = std::min(rxL, recordMin);

					q31_t absL = (rxL >= 0) ? rxL : -1 - rxL;
					recordSumL += absL;

					if (rxL < recordPeakL) {
						recordPeakL = rxL;
					}
					else if (-rxL < recordPeakL) {
						recordPeakL = -rxL;
					}
					if (rxL == std::numeric_limits<q31_t>::max() || rxL == std::numeric_limits<q31_t>::min()) {
						recordingClippedRecently = true;
					}

					// recording stereo
					if (recordingNumChannels == 2) {
						if (applyGain) {
							rxR = lshiftAndSaturateUnknown(rxR, gainToApply);
						}

						// Copy the last 24 bits (lower 3 bytes) to writePosNow
						writePosNow = std::copy_n(&reinterpret_cast<std::byte*>(&rxR)[1], 3, writePosNow);

						recordMax = std::max(rxR, recordMax);
						recordMin = std::min(rxR, recordMin);

						recordSumR += (rxR >= 0) ? rxR : -1 - rxR;

						int32_t lPlusR = (rxL >> 1) + (rxR >> 1);
						recordSumLPlusR += (lPlusR >= 0) ? lPlusR : -1 - lPlusR;

						int32_t lMinusR = (rxL >> 1) - (rxR >> 1);
						recordSumLMinusR += (lMinusR >= 0) ? lMinusR : -1 - lMinusR;

						if (rxR < recordPeakR) {
							recordPeakR = rxR;
						}
						else if (-rxR < recordPeakR) {
							recordPeakR = -rxR;
						}
						if (rxR == std::numeric_limits<q31_t>::max() || rxR == std::numeric_limits<q31_t>::min()) {
							recordingClippedRecently = true;
						}

						if (lMinusR < recordPeakLMinusR) {
							recordPeakLMinusR = lMinusR;
						}
						else if (-lMinusR < recordPeakLMinusR) {
							recordPeakLMinusR = -lMinusR;
						}
					}
				}

				levelSumL = recordSumL - recordSumLBefore;
				// mono recordings only measure the channel being recorded
				levelSumR = (recordingNumChannels == 2) ? recordSumR - recordSumRBefore : levelSumL;
			}
			writePos = reinterpret_cast<char*>(writePosNow);
			numSamplesCaptured += numSamplesThisCycle;

			if (measureLevels) [[unlikely]] {
				const float numSamplesFloat = numSamplesThisCycle;
				const float meanL = levelSumL / numSamplesFloat;
				const float meanR = levelSumR / numSamplesFloat;
				if (thresholdRecording) {
					// needed right away, to decide whether to trigger
					approxRMSLevel = envelopeFollower.calcApproxRMSFromMeans(meanL, meanR, numSamplesThisCycle);
				}
				else {
					// only needed for display, so leave the envelope maths to getInputLevels()
					pendingPeakMeanL = std::max(pendingPeakMeanL, meanL);
					pendingPeakMeanR = std::max(pendingPeakMeanR, meanR);
					pendingLevelNumSamples += numSamplesThisCycle;
				}
			}

			// if we're threshold recording and didn't detect audio in previous cycles
			// check if there's any audio in this cycle
			if (thresholdRecording) [[unlikely]] {
				size_t samples_to_copy = minThresholdMargin;
				if (std::max(approxRMSLevel.l, approxRMSLevel.r) > startValueThreshold) {
					thresholdRecording = false;
					samples_to_copy += numSamplesThisCycle;
				}

				// is this overkill? yes, we could  let the cluster fill up before doing the copy
				// is there a downside? no - threshold recording only occurs when a single audio clip is being recorded
				// or the standalone sampler is being used so whatever this is simple
				if (numSamplesCaptured > minThresholdMargin) {
					auto* endpos = (char*)writePosNow;
					ptrdiff_t num_bytes = samples_to_copy * 3 * recordingNumChannels;
					char* audio_start_pos = endpos - num_bytes;
					char* cluster_start_pos = &currentRecordCluster->data[sample->audioDataStartPosBytes];
					if (audio_start_pos > cluster_start_pos) {
						memcpy(cluster_start_pos, audio_start_pos, num_bytes);
						writePos = cluster_start_pos + num_bytes;
						numSamplesCaptured = samples_to_copy;
					}
				}
			}

			// update our input view to exclude the chunk we just processed
			input = input.subspan(numSamplesThisCycle);
		}

		numSamplesBeenRunning += numSamplesThisCycle;

		numSamples -= numSamplesThisCycle;
	} while (numSamples > 0);
}

void SampleRecorder::endSyncedRecording(int32_t buttonLatencyForTempolessRecording) {
	// Already ending / ended (and once aborted, sample is null), so there's nothing for us to do
	if (status != RecorderStatus::CAPTURING_DATA) {
#if ALPHA_OR_BETA_VERSION
		if (status == RecorderStatus::CAPTURING_DATA_WAITING_TO_STOP) {
			FREEZE_WITH_ERROR("E272");
		}
		else if (status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING) {
			FREEZE_WITH_ERROR("E288");
		}
		else if (status == RecorderStatus::COMPLETE) {
			FREEZE_WITH_ERROR("E289");
		}
		else if (status == RecorderStatus::ABORTED) {
			FREEZE_WITH_ERROR("E290");
		}
		else if (status == RecorderStatus::AWAITING_DELETION) {
			FREEZE_WITH_ERROR("E291");
		}
#endif
		return;
	}

	if (numSamplesCaptured) {
		int32_t numMoreSamplesTilEndLoopPoint =
		    numSamplesExtraToCaptureAtEndSyncingWise - buttonLatencyForTempolessRecording;
		// DeluQ patch 0035: at least one sample is left: ended within the button's latency of its start, a recording's
		// length, or its loop's end, was below zero, and its file was made about 4 GB long, or as the card had room for
		numMoreSamplesTilEndLoopPoint =
		    std::max(numMoreSamplesTilEndLoopPoint, 1 - static_cast<int32_t>(numSamplesCaptured));
		int32_t numMoreSamplesToCapture = numMoreSamplesTilEndLoopPoint;

		D_PRINTLN("buttonLatencyForTempolessRecording:  %d", buttonLatencyForTempolessRecording);

		if (recordingExtraMargins) {
			numMoreSamplesToCapture += kAudioClipMarginSizePostEnd; // Means we also have an audioClip
		}

		uint32_t loopEndPointSamples = numSamplesCaptured + numMoreSamplesTilEndLoopPoint;

		totalSampleLengthNowKnown(numSamplesCaptured + numMoreSamplesToCapture, loopEndPointSamples);

		if (numMoreSamplesToCapture <= 0) {
			if (numMoreSamplesToCapture < 0) {
				capturedTooMuch = true;
				D_PRINTLN("captured too much.");
			}
			finishCapturing();
		}
		else {
			status = RecorderStatus::CAPTURING_DATA_WAITING_TO_STOP;
		}
	}
	else {
		// if we haven't captured any samples (which can happen with threshold recording), abort
		abort();
	}
}

void SampleRecorder::totalSampleLengthNowKnown(uint32_t totalLengthSamples, uint32_t loopEndPointSamples) {

	sample->lengthInSamples = totalLengthSamples;
	sample->audioDataLengthBytes = totalLengthSamples * sample->byteDepth * sample->numChannels;
	// when stem recording is done, we want to update the sample loop end position in the sample holder
	// so that that loop end marker is available right away if you want to load that sample into a kit
	if (stemExport.writeLoopEndPos()) {
		sample->fileLoopEndSamples = stemExport.loopEndPointInSamplesForAudioFile;
	}
	else {
		sample->fileLoopEndSamples = loopEndPointSamples;
	}

	// If we haven't written the first cluster yet, quick - update it with the actual length
	if (firstUnwrittenClusterIndex == 0) {
		SampleCluster* firstSampleCluster = sample->clusters.getElement(0);
		Cluster* cluster =
		    firstSampleCluster->cluster; // It should still be there, cos it hasn't been written to card yet
		if (!cluster) {
			FREEZE_WITH_ERROR("E274");
			return; // updateDataLengthInFirstCluster() would dereference it
		}

		audioDataLengthBytesAsWrittenToFile = sample->audioDataLengthBytes;
		loopEndSampleAsWrittenToFile = sample->fileLoopEndSamples; // Even if we're not actually writing loop points
		                                                           // to the file, this is harmless
		updateDataLengthInFirstCluster(cluster);
	}
}

bool SampleRecorder::inputLooksDifferential() {
	return (recordSumLPlusR < (recordSumL >> 4));
}

bool SampleRecorder::inputHasNoRightChannel() {
	return (recordSumR < (recordSumL >> 6));
}

// Only call this if currentRecordCluster points to a real cluster
void SampleRecorder::setExtraBytesOnPreviousCluster(Cluster* currentCluster, int32_t currentClusterIndex) {
	if (currentClusterIndex <= 0) {
		return;
	}

	Cluster* prevCluster = sample->clusters.getElement(currentClusterIndex - 1)->cluster;

	// It might have since been deallocated, which is just fine. But if not...
	if (prevCluster) {
		memcpy(&prevCluster->data[Cluster::size], currentCluster->data, 5);
	}
}

Error SampleRecorder::alterFile(MonitoringAction action, int32_t lshiftAmount, uint32_t idealFileSizeBeforeAction,
                                uint64_t dataLengthAfterAction) {

	D_PRINTLN("altering file");
	int32_t currentReadClusterIndex = 0;
	int32_t currentWriteClusterIndex = 0;

	Cluster* currentReadCluster = sample->clusters.getElement(0)->getCluster(
	    sample, 0, CLUSTER_LOAD_IMMEDIATELY); // Remember, this adds a "reason"
	if (!currentReadCluster) {
		return Error::SD_CARD;
	}

	// Bug hunting - newly gotten Cluster
	currentReadCluster->numReasonsHeldBySampleRecorder++;

	int32_t numClustersBeforeAction = ((idealFileSizeBeforeAction - 1) >> Cluster::size_magnitude) + 1; // Rounds up
	if (numClustersBeforeAction > sample->clusters.getNumElements()) {
#if ALPHA_OR_BETA_VERSION
		FREEZE_WITH_ERROR("E286");
#endif
		// We'd walk off the end of sample->clusters below, so give back the reason we just took and bail
		currentReadCluster->numReasonsHeldBySampleRecorder--;
		audioFileManager.removeReasonFromCluster(*currentReadCluster, "E017");
		return Error::BUG;
	}

	Cluster* nextReadCluster = nullptr;

	if (numClustersBeforeAction >= 2) {
		nextReadCluster = sample->clusters.getElement(1)->getCluster(
		    sample, 1, CLUSTER_LOAD_IMMEDIATELY); // Remember, this adds a "reason"
		if (!nextReadCluster) {

			// Some bug-hunting
			if (!currentReadCluster->numReasonsHeldBySampleRecorder) {
				FREEZE_WITH_ERROR("E350");
			}
			currentReadCluster->numReasonsHeldBySampleRecorder--;

			audioFileManager.removeReasonFromCluster(*currentReadCluster, "E017");
			return Error::SD_CARD;
		}

		// Bug hunting - newly gotten Cluster
		nextReadCluster->numReasonsHeldBySampleRecorder++;
	}

	Cluster* currentWriteCluster =
	    sample->clusters.getElement(0)->getCluster(sample, 0, CLUSTER_DONT_LOAD); // Remember, this adds a "reason"
	// That one can't fail, fortunately, cos we already grabbed Cluster 0 above, so it exists

	// Bug hunting - newly gotten Cluster
	currentWriteCluster->numReasonsHeldBySampleRecorder++;

	uint32_t data32;
	uint16_t data16;

	audioDataLengthBytesAsWrittenToFile = dataLengthAfterAction;
	loopEndSampleAsWrittenToFile = sample->fileLoopEndSamples;
	updateDataLengthInFirstCluster(currentWriteCluster);

	if (action != MonitoringAction::NONE) {
		// Write num channels
		data16 = 1;
		memcpy(&currentWriteCluster->data[22], &data16, 2);

		// Data rate
		data32 = kSampleRate * 1 * 3;
		memcpy(&currentWriteCluster->data[28], &data32, 4);

		// Data block size
		data16 = 1 * 3;
		memcpy(&currentWriteCluster->data[32], &data16, 2);
	}

	char* readPos = &currentReadCluster->data[sample->audioDataStartPosBytes];
	char* writePos = &currentWriteCluster->data[sample->audioDataStartPosBytes];

	uint32_t bytesFinalCluster = idealFileSizeBeforeAction & (Cluster::size - 1);
	if (bytesFinalCluster == 0) {
		bytesFinalCluster = Cluster::size;
	}

	uint32_t count = 0;

	// TODO: this is really inefficient - checks a bunch of stuff for every single audio sample. Should check in
	// advance how many samples we can process at a time

	while (true) {

		if (!(count & 0b11111111)) { // 10x 1's seems to work ok. So we go down to 8 to be sure
			AudioEngine::routineWithClusterLoading();

			uiTimerManager.routine();

			PIC::flush();
		}

		count++;

		int32_t* input = (int32_t*)(readPos - 1);
		readPos += 3;
		int32_t value = *input & 0xFFFFFF00;

		if (action == MonitoringAction::SUBTRACT_RIGHT_CHANNEL) {
			input = (int32_t*)(readPos - 1);
			readPos += 3;
			value = (value >> 1) - ((int32_t)(*input & 0xFFFFFF00) >> 1);
		}

		else if (action == MonitoringAction::REMOVE_RIGHT_CHANNEL) {
			readPos += 3;
		}
		int32_t processed = value << lshiftAmount;

		char* processedPos = (char*)&processed + 1;
		*(writePos++) = *(processedPos++);
		*(writePos++) = *(processedPos++);
		*(writePos++) = *(processedPos++);

		// If need to advance write-head past the end of a cluster, then we'll write that current cluster to disk
		// and carry on
		int32_t writeOvershot = (uint32_t)writePos - (uint32_t)&currentWriteCluster->data[Cluster::size];
		if (writeOvershot >= 0) {

			// If reached very end of file, break
			if (currentWriteClusterIndex == numClustersBeforeAction - 1) {
				break;
			}

			D_PRINTLN("write advance");

			currentWriteCluster->loaded = true; // I don't think this is necessary anymore

			// Write the Cluster we just finished processing to card
			// DeluQ patch 0100: to the new file, which the Sample's cluster is in from here on; it has been read
			Error const result = writeCluster(currentWriteClusterIndex, Cluster::size);

			// Grab any overshot / extra bytes from the end of the Cluster we just finished...
			uint8_t extraBytes[5]; // 5 is the max number of bytes we could have overshot
			if (writeOvershot) {
				memcpy(extraBytes, &currentWriteCluster->data[Cluster::size], writeOvershot);
			}

			// And from the Cluster we just finished, give the Cluster *before that* the extra bytes from its start
			setExtraBytesOnPreviousCluster(currentWriteCluster, currentWriteClusterIndex);

			// We don't need that old Cluster anymore

			// Some bug-hunting
			if (!currentWriteCluster->numReasonsHeldBySampleRecorder) {
				FREEZE_WITH_ERROR("E351");
			}
			currentWriteCluster->numReasonsHeldBySampleRecorder--;

			audioFileManager.removeReasonFromCluster(*currentWriteCluster, "E023");
			currentWriteCluster = nullptr;

			// If write operation failed, now's the time to get out
			if (result != Error::NONE) { // DeluQ patch 0100
writeFailed:
				// Before we get out, remove "reasons" from the clusters we've been reading from

				// Some bug-hunting
				if (!currentReadCluster->numReasonsHeldBySampleRecorder) {
					FREEZE_WITH_ERROR("E352");
				}
				currentReadCluster->numReasonsHeldBySampleRecorder--;

				audioFileManager.removeReasonFromCluster(*currentReadCluster, "E024");

				if (nextReadCluster) {
					// Some bug-hunting
					if (!nextReadCluster->numReasonsHeldBySampleRecorder) {
						FREEZE_WITH_ERROR("E353");
					}
					nextReadCluster->numReasonsHeldBySampleRecorder--;

					audioFileManager.removeReasonFromCluster(*nextReadCluster, "E025");
				}
				return Error::SD_CARD;
			}

			// Ok, move on and start thinking about the next Cluster now
			currentWriteClusterIndex++;

			// Get the new / next Cluster, but don't insist on actually reading from the card, cos we're gonna
			// overwrite it with new data anyway
			currentWriteCluster = sample->clusters.getElement(currentWriteClusterIndex)
			                          ->getCluster(sample, currentWriteClusterIndex,
			                                       CLUSTER_DONT_LOAD); // Remember, this adds a "reason"

			// That could only fail if no RAM, but juuuust in case...
			if (!currentWriteCluster) {
				goto writeFailed;
			}

			// Bug hunting - newly gotten Cluster
			currentWriteCluster->numReasonsHeldBySampleRecorder++;

			// Ok, and those extra bytes that we grabbed from the end of the previous Cluster - paste them into the
			// beginning of the new current Cluster
			if (writeOvershot) {
				memcpy(currentWriteCluster->data, extraBytes, writeOvershot);
			}

			// And get ready to write to the new current Cluster - from the next sample, which might not be
			// perfectly aligned to the Cluster start
			writePos = &currentWriteCluster->data[writeOvershot];
		}

		// If we're in the final read-Cluster and reached the end, then all that's left to do is flush out what we
		// have left to write (max 1 cluster), and get out.
		if (currentReadClusterIndex == numClustersBeforeAction - 1
		    && readPos >= &currentReadCluster->data[bytesFinalCluster]) {
			break;
		}

		// Advance read-head. We read one Cluster ahead, so we can access its "extra bytes"
		if (readPos >= &currentReadCluster->data[Cluster::size]) {

			D_PRINTLN("read advance");

			int32_t overshot = (uint32_t)readPos - (uint32_t)&currentReadCluster->data[Cluster::size];

			// Some bug-hunting
			if (!currentReadCluster->numReasonsHeldBySampleRecorder) {
				FREEZE_WITH_ERROR("E354");
			}
			currentReadCluster->numReasonsHeldBySampleRecorder--;

			audioFileManager.removeReasonFromCluster(*currentReadCluster, "E020");
			currentReadClusterIndex++;
			currentReadCluster = nextReadCluster;

			// If there are further read Clusters...
			if (currentReadClusterIndex < numClustersBeforeAction - 1) {
				nextReadCluster = sample->clusters.getElement(currentReadClusterIndex + 1)
				                      ->getCluster(sample, currentReadClusterIndex + 1,
				                                   CLUSTER_LOAD_IMMEDIATELY); // Remember, this adds a "reason"

				// If that failed, remove other reasons and get out
				if (!nextReadCluster) {

					// Some bug-hunting
					if (!currentReadCluster->numReasonsHeldBySampleRecorder) {
						FREEZE_WITH_ERROR("E355");
					}
					currentReadCluster->numReasonsHeldBySampleRecorder--;

					audioFileManager.removeReasonFromCluster(*currentReadCluster, "E021");

					// Some bug-hunting
					if (!currentWriteCluster->numReasonsHeldBySampleRecorder) {
						FREEZE_WITH_ERROR("E356");
					}
					currentWriteCluster->numReasonsHeldBySampleRecorder--;

					audioFileManager.removeReasonFromCluster(*currentWriteCluster, "E022");
					currentWriteCluster = nullptr;
					return Error::SD_CARD;
				}

				// Bug hunting - newly gotten Cluster
				nextReadCluster->numReasonsHeldBySampleRecorder++;
			}
			else { // Not sure these are strictly necessary...
				nextReadCluster = nullptr;
			}

			readPos = &currentReadCluster->data[overshot];
		}
	}

	// We got to the end, so wrap everything up

	// Some bug-hunting
	if (!currentReadCluster->numReasonsHeldBySampleRecorder) {
		FREEZE_WITH_ERROR("E357");
	}
	currentReadCluster->numReasonsHeldBySampleRecorder--;

	audioFileManager.removeReasonFromCluster(*currentReadCluster, "E018");
	// We know that finishedAlteringFile must be NULL

	currentWriteCluster->loaded = true;

	uint32_t bytesToWriteFinalCluster = (uint32_t)writePos - (uint32_t)currentWriteCluster->data;

	if (bytesToWriteFinalCluster) { // If there is in fact anything to flush out to the file / card...

		// And from this final Cluster, give the Cluster *before that* the extra bytes from its start
		setExtraBytesOnPreviousCluster(currentWriteCluster, currentWriteClusterIndex);

		uint32_t numSectorsToWrite = ((bytesToWriteFinalCluster - 1) >> 9) + 1;
		if (numSectorsToWrite > (Cluster::size >> 9)) {
			FREEZE_WITH_ERROR("E239");
		}

		Error const result = writeCluster(currentWriteClusterIndex, bytesToWriteFinalCluster); // DeluQ patch 0100

		// Some bug-hunting
		if (!currentWriteCluster->numReasonsHeldBySampleRecorder) {
			FREEZE_WITH_ERROR("E358");
		}
		currentWriteCluster->numReasonsHeldBySampleRecorder--;

		audioFileManager.removeReasonFromCluster(*currentWriteCluster, "E019");
		currentWriteCluster = nullptr;

		// If writing disk failed, above, we've now removed that "reason", so we can get out
		if (result != Error::NONE) { // DeluQ patch 0100
			return Error::SD_CARD;
		}
	}
	else { // Or if there was nothing further to write (very rare)...

		// Some bug-hunting
		if (!currentWriteCluster->numReasonsHeldBySampleRecorder) {
			FREEZE_WITH_ERROR("E359");
		}
		currentWriteCluster->numReasonsHeldBySampleRecorder--;

		audioFileManager.removeReasonFromCluster(*currentWriteCluster, "E238");
		currentWriteCluster = nullptr;
	}

	// DeluQ patch 0100: the new file is open, and as long as this already; the Sample lets go of the clusters it has no more
	Error error = truncateFileDownToSize(dataLengthAfterAction + sample->audioDataStartPosBytes);
	if (error != Error::NONE) {
		return error;
	}
	return this->file->close() ? Error::NONE : Error::SD_CARD;
}

// You must still have the file open when you call this
Error SampleRecorder::truncateFileDownToSize(uint32_t newFileSize) {

	// Update the Sample object to indicate the correct size. Do this before we risk errors below

	uint64_t numClustersAfterAction = ((newFileSize - 1) >> Cluster::size_magnitude) + 1;

	int32_t numToDelete = sample->clusters.getNumElements() - numClustersAfterAction;
	if (numToDelete > 0) {
		for (int32_t i = numClustersAfterAction; i < sample->clusters.getNumElements(); i++) {
			SampleCluster* sampleCluster = sample->clusters.getElement(i);
			// DeluQ patch 0077: give back the recorder's retained start reasons on clusters that won't reach detachSample().
			if (keepingReasonsForFirstClusters && i < kNumClustersLoadedAhead) {
				sampleCluster->cluster->numReasonsHeldBySampleRecorder--;
				audioFileManager.removeReasonFromCluster(*sampleCluster->cluster, "DQ77");
			}
			sampleCluster->~SampleCluster();
		}
		sample->clusters.deleteAtIndex(numClustersAfterAction, numToDelete);
	}

	// Truncate file size
	auto seeked = file->lseek(newFileSize);
	if (!seeked) {
		return Error::SD_CARD;
	}
	auto truncated = file->truncate();
	if (!truncated) {
		return Error::SD_CARD;
	}

	return Error::NONE;
}
