/*
 * Copyright © 2014-2023 Synthstrom Audible Limited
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
#include "gui/ui/save/save_song_ui.h"
#include "definitions_cxx.hpp"
#include "gui/context_menu/overwrite_file.h"
#include "gui/l10n/l10n.h"
#include "gui/ui/audio_recorder.h"
#include "hid/display/display.h"
#include "hid/led/indicator_leds.h"
#include "hid/led/pad_leds.h"
#include "io/debug/log.h"
#include "model/clip/audio_clip.h" // DeluQ patch 0120
#include "model/sample/sample.h"
#include "model/sample/sample_recorder.h" // DeluQ patch 0027
#include "replace_file.h" // DeluQ patch 0068: deluge/hosted
#include "song_file_hooks.h" // DeluQ patch 0055: deluge/hosted
#include "model/settings/runtime_feature_settings.h"
#include "model/song/clip_iterators.h" // DeluQ patch 0120
#include "model/song/song.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/flash_storage.h"
#include "storage/storage_manager.h"
#include "storage/wave_table/wave_table.h"
#include "util/functions.h"
#include "util/try.h"
#include <cstring>

extern "C" {
#include "fatfs/ff.h"
}

using namespace deluge;
using namespace gui;

extern uint8_t currentlyAccessingCard;

namespace deluge::gui {

SaveSongUI saveSongUI{};

SaveSongUI::SaveSongUI() {
	filePrefix = "SONG";
	title = "Save song";
}

bool SaveSongUI::opened() {
	outputTypeToLoad = OutputType::NONE;

	// Grab screenshot of song, for saving, before qwerty drawn
	memcpy(PadLEDs::imageStore, PadLEDs::image, sizeof(PadLEDs::image));

	bool success = SaveUI::opened(); // Clears enteredText
	if (!success) {                  // In this case, an error will have already displayed.
doReturnFalse:
		renderingNeededRegardlessOfUI(); // Because unlike many UIs we've already gone and drawn the QWERTY interface on
		                                 // the pads.
		return false;
	}

	Error error;

	String searchFilename;
	searchFilename.set(&currentSong->name);
	if (!searchFilename.isEmpty()) {
		if (writeJsonFlag) {
			error = searchFilename.concatenate(".Json");
		}
		else {
			error = searchFilename.concatenate(".XML");
		}
		if (error != Error::NONE) {
gotError:
			display->displayError(error);
			goto doReturnFalse;
		}
	}
	currentFolderIsEmpty = false;

	currentDir.set(&currentSong->dirPath);

	error = arrivedInNewFolder(0, searchFilename.get(), "SONGS");
	if (error != Error::NONE) {
		goto gotError;
	}

	// TODO: create folder if doesn't exist.

	indicator_leds::setLedState(IndicatorLED::SYNTH, false);
	indicator_leds::setLedState(IndicatorLED::KIT, false);
	indicator_leds::setLedState(IndicatorLED::MIDI, false);

	indicator_leds::setLedState(IndicatorLED::CROSS_SCREEN_EDIT, false);
	indicator_leds::setLedState(IndicatorLED::CLIP_VIEW, false);
	indicator_leds::setLedState(IndicatorLED::SCALE_MODE, false);

	indicator_leds::blinkLed(IndicatorLED::SESSION_VIEW);

	focusRegained();
	// do this after focus regained, otherwise the first scroll starts
	// from the beginning instead of showing the incremented number
	enteredTextEditPos = 0; // enteredText.getLength();
	return true;
}

void SaveSongUI::focusRegained() {
	collectingSamples = false;
	return SaveUI::focusRegained();
}

bool SaveSongUI::performSave(bool mayOverwrite) {

	if (currentlyAccessingCard) {
		if (ALPHA_OR_BETA_VERSION) {
			FREEZE_WITH_ERROR("E316");
		}
		return false; // Card is mid-transfer - starting a save now would nest SD access
	}

	if (currentSong->hasAnyPendingNextOverdubs()) {
		display->displayPopup(deluge::l10n::get(deluge::l10n::String::STRING_FOR_OVERDUBS_PENDING));
		return false;
	}

	display->displayLoadingAnimationText("Saving");

	String filePath;
	Error error = getCurrentFilePath(&filePath);
	if (error != Error::NONE) {
gotError:
		display->removeLoadingAnimation();
		display->displayError(error);
		return false;
	}

	// DeluQ patch 0133 begin
	bool const fileAlreadyExisted = D_TRY_CATCH(StorageManager::fileExists(filePath.get()), failure, {
		error = failure;
		goto gotError;
	});
	// DeluQ patch 0133 end

	if (!mayOverwrite && fileAlreadyExisted) {
		context_menu::overwriteFile.currentSaveUI = this;

		bool available = context_menu::overwriteFile.setupAndCheckAvailability();

		if (available) { // Always true.
			display->removeWorkingAnimation();
			display->setNextTransitionDirection(1);
			openUI(&context_menu::overwriteFile);
			return true;
		}
		else {
			error = Error::UNSPECIFIED;
			goto gotError;
		}
	}

	// We might want to copy some samples around - either because we're "collecting" them to a folder, or because they
	// were loaded in from a collected folder and we now need to put them in the main samples folder.

	// Create sample dir
	String newSongAlternatePath;

	error = audioFileManager.setupAlternateAudioFileDir(newSongAlternatePath, currentDir.get(), enteredText.get());
	if (error != Error::NONE) {
		goto gotError;
	}

	error = newSongAlternatePath.concatenate("/");
	if (error != Error::NONE) {
		goto gotError;
	}
	int32_t dirPathLengthNew = newSongAlternatePath.getLength();

	bool anyErrorMovingTempFiles = false;
	bool aTakeGoesOn = false; // DeluQ patch 0128: so it isn't collected
	String filePathBefore, alternatePathBefore; // DeluQ patch 0120: from the loop below, for the lambda
	SampleRecorder::giveFilesToAll(); // DeluQ patch 0101: a take that has only just begun is moved, and named, as any

	// Go through each AudioFile we have a record of in RAM.
	auto saveAudioFile = [&](AudioFile* audioFile) {
		// If this AudioFile is used in this Song...
		if (audioFile->numReasonsToBeLoaded) {

			if (audioFile->type == AudioFileType::SAMPLE) {
				Sample& sample = *static_cast<Sample*>(audioFile);
				// If this is a recording which still exists at its temporary location, move the file
				if (!sample.tempFilePathForRecording.isEmpty()) {
					StorageManager::buildPathToFile(audioFile->filePath.get());
					// DeluQ patch 0027: it may still be recorded
					FRESULT result = SampleRecorder::moveFileOf(sample, sample.tempFilePathForRecording.get(),
					                                            audioFile->filePath.get());
					if (result == FR_OK) {
						sample.tempFilePathForRecording.clear();
					}
					else {
						// We at least need to warn the user that although the main file save was (hopefully soon to be)
						// successful, something's gone wrong
						anyErrorMovingTempFiles = true;
						D_PRINTLN("rename failed.  %d %s %s", result, sample.tempFilePathForRecording.get(),
						          audioFile->filePath.get());
						// DeluQ patch 0120: it stays in TEMP, and that is its place from now on: the song names it there, and
						// no other is written over it
						sample.filePath.set(&sample.tempFilePathForRecording);
						sample.tempFilePathForRecording.clear();
						filePathBefore.set(&sample.filePath);
						for (AudioClip* clip : AudioClips::everywhere(currentSong)) {
							if (clip->sampleHolder.audioFile == audioFile) {
								clip->sampleHolder.filePath.set(&sample.filePath);
							}
						}
					}
				}
			}

			// Or if file needs copying either to or from an "alt" location - either because we're doing a "collect
			// media" or importing from such a folder. Crucial obscure combination - we could be doing a "collect media"
			// *AND ALSO* have moved (or even failed to move!) a recorded file from its "temp" location above
			if (collectingSamples || !audioFile->loadedFromAlternatePath.isEmpty()) {
				// DeluQ patch 0101: a take still being recorded isn't whole yet: the song has it where it is, and the next
				// collecting copies it
				// DeluQ patch 0128: one that is over is, once its rest is written
				if (collectingSamples && audioFile->type == AudioFileType::SAMPLE
				    && !SampleRecorder::finishWriting(*static_cast<Sample*>(audioFile))) {
					aTakeGoesOn = true; // DeluQ patch 0128
					return true;
				}

				// If saving as *same* song name/slot, collecting samples, and it already came from alt location, no
				// need to do it again
				// DeluQ patch 0099: if that is this song's: a save that failed can have collected it for another
				if (collectingSamples && !audioFile->loadedFromAlternatePath.isEmpty()
				    && !strncasecmp(audioFile->loadedFromAlternatePath.get(), newSongAlternatePath.get(),
				                    dirPathLengthNew)) {
					if (currentDir.equalsCaseIrrespective(&currentSong->dirPath)) {
						if (enteredText.equalsCaseIrrespective(&currentSong->name)) {
							return true;
						}
					}
				}

				char const* sourceFilePath;

				// Sort out source file path
				if (!audioFile->loadedFromAlternatePath.isEmpty()) {
					// If we loaded the file from an alternate path originally, well we saved that exact path just so we
					// can recall it here!
					sourceFilePath = audioFile->loadedFromAlternatePath.get();
				}
				else {
					sourceFilePath =
					    (audioFile->type != AudioFileType::SAMPLE
					     || ((Sample*)audioFile)->tempFilePathForRecording.isEmpty())
					        ? audioFile->filePath.get()
					        : ((Sample*)audioFile)
					              ->tempFilePathForRecording.get(); // It may still have a temp path if for some reason
					                                                // we failed to move it, above
				}

				// Note: we can't just use the clusters to write back to the card, cos these might contain data that we
				// converted

				// Open file to read
				FRESULT result = FRESULT::FR_OK;
				// this is just blind copying to move samples to/from the song folder. The serializer is being used for
				// the song file write so use the deserializer
				result = f_open(&activeDeserializer->readFIL, sourceFilePath, FA_READ);

				if (result != FR_OK) {
					D_PRINTLN("open fail %s", sourceFilePath);
					error = Error::UNSPECIFIED;
					display->removeLoadingAnimation();
					display->displayError(error);
					return false;
				}

				char const* destFilePath;
				char const* normalFilePath; // Just briefly stores a thing below

				bool needToPretendLoadedAlternate = false;

				// Sort out destination file path
				if (collectingSamples) {

					// If this sample is a "recording", we need to append a random string on the end
					// NOTE: I guess this would do this multiple times if we kept re-saving... probably not the end of
					// the world?
					normalFilePath = audioFile->filePath.get();
					if (!memcasecmp(normalFilePath, "SAMPLES/RECORD/REC", 18)
					    || !memcasecmp(normalFilePath, "SAMPLES/RESAMPLE/REC", 20)
					    || !memcasecmp(normalFilePath, "SAMPLES/CLIPS/REC", 17)) {
						char const* slashAddr = strrchr(normalFilePath, '/');
						int32_t slashPos = (uintptr_t)slashAddr - (uintptr_t)normalFilePath;

						int32_t fileNamePos = slashPos + 1;

						if (audioFile->filePath.getLength() - fileNamePos == 12
						    && !strcasecmp(normalFilePath + fileNamePos + 8, ".WAV")) {

							// Generate random string, with _ at start and .WAV at end
							char buffer[11];
							buffer[0] = '_';
							buffer[6] = '.';
							buffer[7] = 'W';
							buffer[8] = 'A';
							buffer[9] = 'V';
							buffer[10] = 0;

							seedRandom();

							for (int32_t i = 1; i < 6; i++) {
								int32_t rand = random(35);
								if (rand < 10) {
									buffer[i] = '0' + rand;
								}
								else {
									buffer[i] = 'A' + (rand - 10);
								}
							}

							// Append that random string
							audioFile->filePath.concatenateAtPos(buffer, fileNamePos + 8);

							// And because the AudioFile in memory is now associated with a file name which only exists
							// in the "alternative location", we need to mark it as if it was loaded from there, so any
							// future copying of that file will treat it correctly
							// - particularly if the user does another collect-media save over this one, meaning the
							// file should not be copied again.
							needToPretendLoadedAlternate =
							    true; // We don't have that alternate path yet, so just make a note to do it below.
						}
					}

					// Normally, the filePath will be in the SAMPLES folder, which our name-condensing system was
					// designed for...
					if (!memcasecmp(audioFile->filePath.get(), "SAMPLES/", 8)) {
						error = audioFileManager.setupAlternateAudioFilePath(newSongAlternatePath, dirPathLengthNew,
						                                                     audioFile->filePath);
						if (error != Error::NONE) {
							activeDeserializer->closeWriter();
							display->removeLoadingAnimation();
							display->displayError(error);
							return false;
						}
					}

					// Or, if it wasn't in the SAMPLES folder, e.g. if it was in a dedicated SYNTH folder, then we have
					// to just use the original filename, and hope it doesn't clash with anything.
					else {
						char const* fileName = getFileNameFromEndOfPath(audioFile->filePath.get());
						error = newSongAlternatePath.concatenateAtPos(fileName, dirPathLengthNew);
						if (error != Error::NONE) {
							activeDeserializer->closeWriter();
							display->removeLoadingAnimation();
							display->displayError(error);
							return false;
						}
					}

					if (needToPretendLoadedAlternate) {
						audioFile->loadedFromAlternatePath.set(&newSongAlternatePath);
					}

					destFilePath = newSongAlternatePath.get();
				}
				else {
					destFilePath = audioFile->filePath.get();
				}

				// Create file to write
				// DeluQ patch 0069: written beside its place, and in it only once it is whole: a piece left there by a full
				// card was taken for the sample at the next try
				std::string const saving = hosted::savingPath(destFilePath);
				// DeluQ patch 0133 begin
				auto created = [&]() -> std::expected<FatFS::File, Error> {
					if (D_TRY(StorageManager::fileExists(destFilePath))) {
						return std::unexpected(Error::FILE_ALREADY_EXISTS);
					}
					return StorageManager::createFile(saving.c_str(), true);
				}();
				// DeluQ patch 0133 end
				if (!created) {
					if (created.error() == Error::FILE_ALREADY_EXISTS) {
						// No problem - the audio file was already there from
						// before, so we don't need to copy it again now.
					}
					else {
						error = created.error();
						activeDeserializer->closeWriter();
						display->removeLoadingAnimation();
						display->displayError(error);
						return false;
					}
				}

				// Or if everything's fine and we're ready to write / copy...
				else {

					// Copy
					while (true) {
						UINT bytesRead;
						result = f_read(&activeDeserializer->readFIL, activeDeserializer->fileClusterBuffer,
						                Cluster::size, &bytesRead);
						if (result) {
							D_PRINTLN("read fail");
							static_cast<void>(created.value().close()); // DeluQ patch 0069
							f_unlink(saving.c_str());
							error = Error::UNSPECIFIED;
							activeDeserializer->closeWriter();
							display->removeLoadingAnimation();
							display->displayError(error);
							return false;
						}
						if (!bytesRead) {
							break; // Stop, on rare case where file ended right at end of last cluster
						}

						auto written =
						    created.value().write({(std::byte*)activeDeserializer->fileClusterBuffer, bytesRead});
						if (!written || written.value() != bytesRead) {
							D_PRINTLN("write fail %d", result);
							static_cast<void>(created.value().close()); // DeluQ patch 0069
							f_unlink(saving.c_str());
							error = Error::UNSPECIFIED;
							activeDeserializer->closeWriter();
							display->removeLoadingAnimation();
							display->displayError(error);
							return false;
						}

						if (bytesRead < Cluster::size) {
							break; // Stop - file clearly ended part-way through cluster
						}
					}
					// DeluQ patch 0069
					if (!created.value().close() || hosted::replaceFile(saving.c_str(), destFilePath) != FR_OK) {
						f_unlink(saving.c_str());
						activeDeserializer->closeWriter();
						display->removeLoadingAnimation();
						display->displayError(Error::WRITE_FAIL);
						return false;
					}
				}

				activeDeserializer->closeWriter(); // Close source file

				// Write has succeeded. We can mark it as existing in its normal main location (e.g. in the SAMPLES
				// folder). Unless we were collection media, in which case it won't be there - it'll be in the new
				// alternate location we put it in.
				if (!collectingSamples) {
					audioFile->loadedFromAlternatePath.clear();
				}
			}
		}
		return true;
	};

	// saveAudioFile() can rename a recording's filePath (collect media appends a random suffix). audioFiles is sorted
	// and searched by a separate copy of that name, so re-key renamed files after the loop - doing it inside would
	// reorder the array under the index. Until then, a renamed file can't be found by name, including by
	// AudioFile::steal(), which would then free it while leaving it in audioFiles.
	bool savedAllAudioFiles = true;
	for (int32_t i = 0; i < audioFileManager.audioFiles.getNumElements(); i++) {
		AudioFile* audioFile = (AudioFile*)audioFileManager.audioFiles.getElement(i);
		// DeluQ patch 0099: a recording gets its collected name before it is copied. If the copy fails it has the one it had
		// back, or the next try takes it for collected, and the song names a file that isn't there
		// DeluQ patch 0120: declared above
		filePathBefore.set(&audioFile->filePath);
		alternatePathBefore.set(&audioFile->loadedFromAlternatePath);
		if (!saveAudioFile(audioFile)) {
			audioFile->filePath.set(&filePathBefore);
			audioFile->loadedFromAlternatePath.set(&alternatePathBefore);
			savedAllAudioFiles = false;
			break;
		}
	}
	audioFileManager.audioFiles.renameChangedMembers();
	if (!savedAllAudioFiles) {
		return false;
	}

	String filePathDuringWrite;

	// If we're overwriting an existing file, we'll write to a temp file first. Find one that doesn't already exist
	if (fileAlreadyExisted) {

		int32_t tempFileNumber = 0;

		while (true) {
			error = filePathDuringWrite.set("SONGS/TEMP");
			if (error != Error::NONE) {
				goto gotError;
			}
			error = filePathDuringWrite.concatenateInt(tempFileNumber, 4);
			if (error != Error::NONE) {
				goto gotError;
			}
			if (writeJsonFlag) {
				error = filePathDuringWrite.concatenate(".Json");
			}
			else {
				error = filePathDuringWrite.concatenate(".XML");
			}
			if (error != Error::NONE) {
				goto gotError;
			}

			// DeluQ patch 0133 begin
			auto const taken = StorageManager::fileExists(filePathDuringWrite.get());
			if (!taken) {
				error = taken.error();
				goto gotError;
			}
			if (!*taken) {
				break;
			}
			// DeluQ patch 0133 end

			tempFileNumber++;
		}
	}
	else {
		filePathDuringWrite.set(&filePath);
	}

	D_PRINTLN("creating:  %s", filePathDuringWrite.get());

	if (writeJsonFlag) {
		// Write the actual song file
		error = StorageManager::createJsonFile(filePathDuringWrite.get(), smJsonSerializer, false, false);
		if (error != Error::NONE) {
			goto gotError;
		}
	}
	else {
		error = StorageManager::createXMLFile(filePathDuringWrite.get(), smSerializer, false, false);
		if (error != Error::NONE) {
			goto gotError;
		}
	}

	// (Sept 2019) - it seems a crash sometimes occurs sometime after this point. A 0-byte file gets created. Could be
	// for either overwriting or not.

	currentSong->writeToFile();

	error = GetSerializer().closeFileAfterWriting(
	    filePathDuringWrite.get(),
	    writeJsonFlag ? "{\"song\": {\n" : "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n");
	if (error != Error::NONE) {
		// DeluQ patch 0133 begin
		// Created with FA_CREATE_NEW above. A failed write may have left it open.
		if (fileAlreadyExisted || error == Error::INSUFFICIENT_RAM) {
			FIL& file = writeJsonFlag ? smJsonSerializer.writeFIL : smSerializer.writeFIL;
			if (file.obj.fs) {
				f_close(&file);
			}
			f_unlink(filePathDuringWrite.get());
		}
		// DeluQ patch 0133 end
		goto gotError;
	}

	// If "overwriting an existing file"...
	if (fileAlreadyExisted) {

		// DeluQ patch 0068: put in the old one's place in one step, not deleted and renamed: a cut leaves one of the two
		error = fresultToDelugeErrorCode(hosted::replaceFile(filePathDuringWrite.get(), filePath.get()));
		if (error != Error::NONE) {
			f_unlink(filePathDuringWrite.get()); // DeluQ patch 0133
			goto gotError;
		}
	}

	display->removeWorkingAnimation();
	// DeluQ patch 0101: nor with a take that couldn't get a file, or began as the song was being written
	anyErrorMovingTempFiles = anyErrorMovingTempFiles || SampleRecorder::isATakeMissing();
	// DeluQ patch 0070: said, and below the song isn't called saved
	if (anyErrorMovingTempFiles) {
		display->displayPopup(deluge::l10n::get(deluge::l10n::String::STRING_FOR_ERROR_MOVING_TEMP_FILES));
	}
	// DeluQ patch 0128 begin
	else if (aTakeGoesOn) {
		display->displayPopup("Recording goes on: collect again after it");
	}
	// DeluQ patch 0128 end
	// Update all of these
	currentSong->name.set(&enteredText);
	currentSong->dirPath.set(&currentDir);

	if (FlashStorage::defaultStartupSongMode == StartupSongMode::LASTSAVED) {
		runtimeFeatureSettings.writeSettingsToFile();
	}
	// While we're at it, save MIDI devices if there's anything new to save.
	MIDIDeviceManager::writeDevicesToFile();

	// DeluQ patch 0055: the song is as its file now. DeluQ patch 0070: unless that names a recording that isn't there
	// DeluQ patch 0120: which one left in TEMP is
	if (hosted::song_file::saved != nullptr && !SampleRecorder::isATakeMissing()) {
		hosted::song_file::saved();
	}
	close();
	return true;
}

} // namespace deluge::gui
