#include "share_sync_engine.h"
#include "extern.h"
#include "gui/ui/ui.h"
#include "hid/display/display.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "share_sync_popup.h"
#include "share_sync_request.h"
#include "storage/audio/audio_file.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/storage_manager.h"
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>

extern "C" {
#include "ff.h"
}

extern Song* currentSong;

namespace share_sync_engine {
namespace {
Settings settings;
/// The sync running between slices, and whether it was asked for from the Push 2 (else it is an export).
std::unique_ptr<share_sync::Sync> running;
bool runningAsked = false;
share_sync::Result last;
std::optional<std::string> popupWaiting; ///< The start-up sync's, until the display is there
/// Paths the engine wrote and closed, or renamed into place, not yet exported; and when the last came.
std::set<std::string> saved;
double lastSaveAt = 0;
/// The sync's own card writes, which aren't saves to export.
bool syncWriting = false;
/// The files open for writing, by where their directory entry is (FatFs' dir_sect and dir_ptr: the same in every copy
/// of the FIL, which the firmware's FatFS::File moves around), and the path each was opened by.
std::map<std::pair<LBA_t, BYTE const*>, std::string> openForWriting;

double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void log(std::string const& line) {
	if (settings.log) {
		settings.log("share sync: " + line);
	}
}

/// The path from the card's root, without a leading slash; empty if it isn't in a synced folder, or is in a TEMP folder.
std::string syncedPath(char const* path) {
	std::string p = path != nullptr ? path : "";
	while (p.starts_with('/')) {
		p.erase(0, 1);
	}
	std::string const upper = share_sync::key(p);
	bool inFolder = false;
	for (char const* folder : share_sync::kFolders) {
		inFolder = inFolder || upper.starts_with(std::string(folder) + "/");
	}
	return inFolder && upper.find("/TEMP/") == std::string::npos ? p : std::string();
}

/// The files the engine has loaded: the audio file manager's samples, and the song open (none before the card's song
/// loads: at start the song is the blank one start-up made, or in the tests one loaded before, and not the card's).
std::set<std::string> inUse(bool withSong) {
	std::set<std::string> files;
	auto add = [&files](char const* path) {
		std::string p = path != nullptr ? path : "";
		while (p.starts_with('/')) {
			p.erase(0, 1);
		}
		if (!p.empty()) {
			files.insert(share_sync::key(p));
		}
	};
	for (int32_t i = 0; i < audioFileManager.audioFiles.getNumElements(); i++) {
		auto* file = static_cast<AudioFile*>(audioFileManager.audioFiles.getElement(i));
		add(file->filePath.get());
	}
	if (withSong && currentSong != nullptr) {
		add(currentSong->getSongFullPath().get());
	}
	return files;
}

share_sync::Options options(bool songLoaded = true) {
	return {.shareRoot = settings.shareRoot,
	        .inUse = [songLoaded] { return inUse(songLoaded); },
	        .chunkBytes = 16 * 1024};
}

void logResult(share_sync::Result const& result) {
	for (auto const& line : result.log) {
		log(line);
	}
}

/// Whether the engine is doing something a sync onto the card mustn't run under.
bool busyPlaying() {
	return playbackHandler.isEitherClockActive() || playbackHandler.recording != RecordingMode::OFF
	       || AudioEngine::firstRecorder != nullptr || isAnyBrowserOpen() || sdRoutineLock;
}

void popup(char const* text) {
	if (display != nullptr) {
		display->displayPopup(text);
	}
}

/// Runs the sync's next step, its own card writes not taken for saves.
bool stepRunning() {
	double const until = nowSeconds() + settings.stepSeconds;
	syncWriting = true;
	bool const done = running->step([until] { return nowSeconds() >= until; });
	syncWriting = false;
	return done;
}

void finishRunning() {
	last = running->result();
	running.reset();
	logResult(last);
	if (runningAsked) {
		if (display != nullptr) {
			display->removeLoadingAnimation();
		}
		popup(share_sync::popupText(last).c_str());
		log(share_sync::popupText(last));
	}
	else if (last.failed || last.cardFull > 0) {
		popup(share_sync::kNotExported);
	}
}
} // namespace

void configure(Settings s) {
	settings = std::move(s);
	running.reset();
	saved.clear();
	openForWriting.clear();
	popupWaiting.reset();
	share_sync_request::asked.store(false);
}

bool configured() {
	return !settings.shareRoot.empty();
}

share_sync::Result atStart() {
	if (!configured()) {
		return {};
	}
	syncWriting = true;
	share_sync::removeCardLeftovers();
	share_sync::Sync sync(options(false));
	sync.run();
	syncWriting = false;
	last = sync.result();
	logResult(last);
	log(last.noShare ? "no share folder at " + settings.shareRoot : share_sync::popupText(last));
	if (share_sync::popupAtStart(last)) {
		popupWaiting = share_sync::popupText(last);
	}
	saved.clear(); // what the sync itself wrote
	return last;
}

void tick() {
	if (share_sync_request::takeHint()) { // Setup tapped alone
		popup(share_sync::kComboHint);
	}
	if (!configured()) {
		share_sync_request::take(); // nothing to do it with
		return;
	}
	if (popupWaiting && display != nullptr) {
		popup(popupWaiting->c_str());
		popupWaiting.reset();
	}
	if (share_sync_request::take() && !(running && runningAsked)) { // pressed again while it runs: nothing
		if (busyPlaying()) {
			popup(share_sync::kStopToSync);
			log("asked for while playing, recording or in a browser: not synced");
		}
		else if (StorageManager::initSD() != Error::NONE) {
			popup(share_sync::popupText({.done = true, .failed = true}).c_str());
			log("FAILED the card isn't there");
		}
		else {
			running.reset(); // an export under way starts again as part of the whole sync
			running = std::make_unique<share_sync::Sync>(options());
			runningAsked = true;
			if (display != nullptr) {
				display->displayLoadingAnimationText(share_sync::kSyncing);
			}
		}
	}
	if (!running && !saved.empty() && nowSeconds() - lastSaveAt >= settings.quietSeconds
	    && AudioEngine::firstRecorder == nullptr && !sdRoutineLock) {
		running = std::make_unique<share_sync::Sync>(options(), std::vector<std::string>(saved.begin(), saved.end()));
		runningAsked = false;
		saved.clear();
	}
	if (running && stepRunning()) {
		finishRunning();
	}
}

bool busy() {
	return running != nullptr || !saved.empty() || share_sync_request::asked.load(std::memory_order_relaxed);
}

share_sync::Result const& lastResult() {
	return last;
}

// The firmware's own calls, noted on their way to FatFs (ld --wrap=f_open,--wrap=f_close,--wrap=f_rename).
namespace {
void noteSaved(std::string const& path) {
	saved.insert(path);
	lastSaveAt = nowSeconds();
}
} // namespace
} // namespace share_sync_engine

using namespace share_sync_engine;

// The names are FatFs' and the linker's.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
FRESULT __real_f_open(FIL* fp, const TCHAR* path, BYTE mode);
FRESULT __real_f_close(FIL* fp);
FRESULT __real_f_rename(const TCHAR* path_old, const TCHAR* path_new);

FRESULT __wrap_f_open(FIL* fp, const TCHAR* path, BYTE mode) {
	FRESULT const result = __real_f_open(fp, path, mode);
	if (result == FR_OK && (mode & FA_WRITE) != 0 && configured() && !syncWriting) {
		if (std::string const p = syncedPath(path); !p.empty()) {
			openForWriting[{fp->dir_sect, fp->dir_ptr}] = p;
		}
	}
	return result;
}

FRESULT __wrap_f_close(FIL* fp) {
	auto const found = openForWriting.find({fp->dir_sect, fp->dir_ptr});
	FRESULT const result = __real_f_close(fp);
	if (found != openForWriting.end()) {
		if (result == FR_OK) {
			noteSaved(found->second);
		}
		openForWriting.erase(found);
	}
	return result;
}

FRESULT __wrap_f_rename(const TCHAR* path_old, const TCHAR* path_new) {
	FRESULT const result = __real_f_rename(path_old, path_new);
	if (result == FR_OK && configured() && !syncWriting) {
		saved.erase(syncedPath(path_old));
		if (std::string const p = syncedPath(path_new); !p.empty()) {
			noteSaved(p);
		}
	}
	return result;
}
}
// NOLINTEND(readability-identifier-naming)
