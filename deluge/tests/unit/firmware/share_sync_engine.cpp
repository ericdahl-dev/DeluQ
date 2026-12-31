#include "share_sync_engine.h"
#include "extern.h"
#include "gui/ui/ui.h"
#include "hid/display/display.h"
#include "host_card.h"
#include "host_main.h"
#include "model/sample/sample.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "share_sync_popup.h"
#include "share_sync_request.h"
#include "storage/audio/audio_file.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/audio/sample_folder_index.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

extern "C" {
#include "ff.h"
LBA_t clst2sect(FATFS* fs, DWORD clst); // ff.c's, in no header
}

extern Song* currentSong;

namespace share_sync_engine {
namespace {
Settings settings;
/// The sync running between slices, and what kind it is.
enum class Kind : uint8_t {
	asked,     ///< From the Push 2: both ways, "Syncing" while it runs, a popup at the end
	afterLoad, ///< The start-up sync's other half, the share's side, while the song plays
	exported,  ///< Saves: into the share only, a popup only if it fails
};
std::unique_ptr<share_sync::Sync> running;
Kind runningKind = Kind::exported;
share_sync::Result last;
share_sync::Result startResult; ///< The start-up sync's card side, until its share side is done too
bool afterLoadWaiting = false;   ///< The start-up sync's share side, to run from the first tick
/// Paths the engine wrote and closed, or renamed into place, not yet exported; and when the last came.
std::set<std::string> saved;
double lastSaveAt = 0;
/// The paths of the export under way, how many times in a row one was left for a next try, and when that is due.
std::vector<std::string> exporting;
unsigned retries = 0;
double retryAt = 0;
/// The sync's own card writes, which aren't saves to export.
bool syncWriting = false;
/// The files open for writing, by where their directory entry is (FatFs' dir_sect and dir_ptr: the same in every copy
/// of the FIL, which the firmware's FatFS::File moves around), and the path each was opened by.
std::map<std::pair<LBA_t, BYTE const*>, std::string> openForWriting;
/// How many times the engine has opened each synced card path (its key) for writing, closed it or renamed onto it: a
/// copy of it into the share, or over it, that sees the count change stops (Options::cardWrites).
std::map<std::string, uint64_t> writes;

double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void log(std::string const& line) {
	if (settings.log) {
		settings.log("share sync: " + line);
	}
}

/// The path from the card's root, without a leading slash; empty if it isn't in a synced folder, is in a TEMP folder or hidden.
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
	bool const hidden = p.find("/.") != std::string::npos; // what a save is written as at first (replace_file.h)
	return inFolder && !hidden && upper.find("/TEMP/") == std::string::npos ? p : std::string();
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
		add(file->loadedFromAlternatePath.get()); // where it is, if that is the song's own folder (Collect Media)
	}
	if (withSong && currentSong != nullptr) {
		add(currentSong->getSongFullPath().get());
	}
	return files;
}

/// Whether a loaded sample plays from this card file: it reads the clusters the file had as it was loaded, whatever path it
/// has by now. A song saved as usual after it was loaded with its collected samples has them by their paths in SAMPLES, and
/// one saved with them collected has its recordings by their new names.
bool streams(std::string const& path) {
	FIL file{};
	if (f_open(&file, path.c_str(), FA_READ) != FR_OK) {
		return false;
	}
	uint32_t const start = clst2sect(&fileSystem, file.obj.sclust); // 0: an empty file
	f_close(&file);
	for (int32_t i = 0; start != 0 && i < audioFileManager.audioFiles.getNumElements(); i++) {
		auto* const loaded = static_cast<AudioFile*>(audioFileManager.audioFiles.getElement(i));
		if (loaded->type != AudioFileType::SAMPLE) {
			continue;
		}
		auto& clusters = static_cast<Sample*>(loaded)->clusters;
		if (clusters.getNumElements() > 0 && clusters.getElement(0)->sdAddress == start) {
			return true;
		}
	}
	return false;
}

share_sync::Options options(bool songLoaded = true) {
	return {.shareRoot = settings.shareRoot,
	        .inUse = [songLoaded] { return inUse(songLoaded); },
	        .streams = &streams,
	        .cardPlaced = [] { sampleFolderIndex.clear(); }, // it remembers where the files of a folder start
	        .cardWrites =
	            [](std::string const& k) {
		            auto const at = writes.find(k);
		            return at == writes.end() ? uint64_t(0) : at->second;
	            },
	        .flushCard = &host_card::flush,
	        .flushCardHere = &host_card::flushHere,
	        .holdCardFlushes = &host_card::holdFlushes,
	        .chunkBytes = 16 * 1024,
	        .ownShareThread = true};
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

/// Runs the sync's next step, its own card writes not taken for saves, and the audio routine between its pieces: none of
/// them is in the middle of using the card or the share, so it is as between two steps.
bool stepRunning() {
	double const until = nowSeconds() + settings.stepSeconds;
	syncWriting = true;
	bool const done = running->step([until] {
		host_main::audioRoutineIfDue();
		return nowSeconds() >= until;
	});
	syncWriting = false;
	return done;
}

/// A recording the share brought onto the card takes a number the firmware's count of them doesn't know yet: it counts
/// again before its next recording.
void recountRecordings(share_sync::Result const& result) {
	if (result.copied > 0) {
		audioFileManager.highestUsedAudioRecordingNumberNeedsReChecking.set();
	}
}

/// The start-up sync's two halves as one.
share_sync::Result both(share_sync::Result first, share_sync::Result const& second) {
	first.noShare = first.noShare || second.noShare;
	first.failed = first.failed || second.failed;
	first.copied += second.copied;
	first.toCopy += second.toCopy;
	first.cardFull += second.cardFull;
	first.baks += second.baks;
	first.skippedInUse += second.skippedInUse;
	first.skippedBadName += second.skippedBadName;
	first.skippedBusy += second.skippedBusy;
	first.skippedCutOff += second.skippedCutOff;
	first.skippedDamaged += second.skippedDamaged;
	first.log.insert(first.log.end(), second.log.begin(), second.log.end());
	return first;
}

void beginExport() {
	exporting.assign(saved.begin(), saved.end());
	saved.clear();
	running = std::make_unique<share_sync::Sync>(options(), exporting);
	runningKind = Kind::exported;
}

/// What an export didn't copy because a computer is writing it, or just has, is tried again a few times. When the tries end
/// with a save not in the share, for whatever reason, the player hears of it: the next whole sync takes it, if it is still
/// on the card.
void finishExport() {
	bool const later = last.skippedBusy + last.skippedChanged > 0;
	bool const again = later && retries < kRetries;
	if (!again && (last.failed || last.noShare || last.skipped() + last.leftOnCard + last.gone > 0)) {
		popup(share_sync::kNotExported);
	}
	if (again) {
		saved.insert(exporting.begin(), exporting.end());
		retryAt = nowSeconds() + settings.retrySeconds * double(1u << retries);
	}
	retries = again ? retries + 1 : 0;
}

void finishRunning() {
	last = running->result();
	running.reset();
	// A line a file: with many of them, the audio routine between, as between a step's pieces.
	for (auto const& line : last.log) {
		host_main::audioRoutineIfDue();
		log(line);
	}
	switch (runningKind) {
	case Kind::asked:
		recountRecordings(last);
		if (display != nullptr) {
			display->removeLoadingAnimation();
		}
		popup(share_sync::popupText(last).c_str());
		log(share_sync::popupText(last));
		break;
	case Kind::afterLoad:
		// The start-up sync whole: a popup only if something happened (the display is up by now). Skips are counted
		// once: the second half plans them again.
		last.skippedInUse = last.skippedBadName = 0;
		last.skippedBusy -= std::min(last.skippedBusy, startResult.skippedBusy);
		last = both(startResult, last);
		log(last.noShare ? "no share folder at " + settings.shareRoot : share_sync::popupText(last));
		if (share_sync::popupAtStart(last)) {
			popup(share_sync::popupText(last).c_str());
		}
		break;
	case Kind::exported:
		finishExport();
		break;
	}
}
} // namespace

void configure(Settings s) {
	settings = std::move(s);
	running.reset();
	saved.clear();
	retries = 0;
	retryAt = 0;
	openForWriting.clear();
	afterLoadWaiting = false;
	share_sync_request::asked.store(false);
}

bool configured() {
	return !settings.shareRoot.empty();
}

share_sync::Result atStart() {
	if (!configured()) {
		return {};
	}
	// The card's side only, before the song loads; the share's (the card's files copied into it, which may be many
	// after a deploy) after it loads, in steps while it plays.
	syncWriting = true;
	share_sync::removeCardLeftovers();
	auto o = options(false);
	o.writeShare = false;
	o.ownShareThread = false; // the song waits for it anyway
	share_sync::Sync sync(o);
	// A line a second while it takes long (a big new share holds the start-up: the log says why).
	double next = nowSeconds() + 1;
	while (!sync.step([&next] { return nowSeconds() >= next; })) {
		log("start-up: " + std::to_string(sync.result().copied) + " of " + std::to_string(sync.result().toCopy)
		    + " copied onto the card so far");
		next = nowSeconds() + 1;
	}
	syncWriting = false;
	startResult = last = sync.result();
	logResult(last);
	recountRecordings(last);
	if (last.noShare) {
		log("no share folder at " + settings.shareRoot);
	}
	else {
		afterLoadWaiting = true;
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
	if (afterLoadWaiting && !running) {
		auto o = options();
		o.writeCard = false;
		running = std::make_unique<share_sync::Sync>(o);
		runningKind = Kind::afterLoad;
		afterLoadWaiting = false;
	}
	bool const askedRunning = running && runningKind == Kind::asked;
	if (share_sync_request::take() && !askedRunning) { // pressed again while it runs: nothing
		if (busyPlaying()) {
			popup(share_sync::kStopToSync);
			log("asked for while playing, recording or in a browser: not synced");
		}
		else if (StorageManager::initSD() != Error::NONE) {
			popup(share_sync::popupText({.done = true, .failed = true}).c_str());
			log("FAILED the card isn't there");
		}
		else {
			running.reset(); // an export or the start-up's share side under way: the whole sync does it all
			running = std::make_unique<share_sync::Sync>(options());
			runningKind = Kind::asked;
			if (display != nullptr) {
				display->displayLoadingAnimationText(share_sync::kSyncing);
			}
		}
	}
	if (!running && !saved.empty() && nowSeconds() - lastSaveAt >= settings.quietSeconds && nowSeconds() >= retryAt
	    && AudioEngine::firstRecorder == nullptr && !sdRoutineLock) {
		beginExport();
	}
	// A sync asked for writes the card: it waits while the song plays (Play pressed while it ran), and goes on after.
	bool const waits = running && runningKind == Kind::asked && busyPlaying();
	if (running && !waits && stepRunning()) {
		finishRunning();
	}
}

bool busy() {
	return running != nullptr || share_sync_request::asked.load(std::memory_order_relaxed);
}

bool savesWaiting() {
	return !saved.empty();
}

void finishWaiting() {
	if (!configured()) {
		return;
	}
	// An export under way is finished; a whole sync (asked for, or start-up's share side, which after a deploy may take
	// minutes) is dropped: its temporary files go (the card's at the next start), and the next sync does its work again.
	auto const ms = [](double seconds) { return std::chrono::milliseconds(int64_t(seconds * 1000)); };
	double const until = nowSeconds() + settings.stopSeconds;
	// Whether the share answered. If not, a save has its mark on the card still (FAT's archive attribute), and the next
	// start's sync copies it.
	auto const finish = [&] {
		syncWriting = true;
		bool const done = running->run(ms(settings.stopCallSeconds), ms(std::max(0.0, until - nowSeconds())));
		syncWriting = false;
		if (done) {
			finishRunning();
			return true;
		}
		running.reset();
		log("FAILED the share doesn't answer: what was saved last is copied at the next start");
		return false;
	};
	if (running && runningKind == Kind::exported && !finish()) {
		return;
	}
	running.reset();
	if (!saved.empty()) {
		beginExport();
		if (!finish()) {
			return;
		}
	}
	share_sync::Sync::waitForShare(ms(settings.stopCallSeconds)); // the temporary files of a dropped one
}

share_sync::Result const& lastResult() {
	return last;
}

// The firmware's own calls, noted on their way to FatFs (ld --wrap=f_open,--wrap=f_close,--wrap=f_rename).
namespace {
void noteSaved(std::string const& path) {
	saved.insert(path);
	writes[share_sync::key(path)]++;
	lastSaveAt = nowSeconds();
	retryAt = 0; // but one try fewer is left, or a save now and then would put off for ever what the player is told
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
FRESULT __real_f_mount(FATFS* fs, const TCHAR* path, BYTE opt);

FRESULT __wrap_f_open(FIL* fp, const TCHAR* path, BYTE mode) {
	FRESULT const result = __real_f_open(fp, path, mode);
	if (result == FR_OK && (mode & FA_WRITE) != 0 && configured() && !syncWriting) {
		if (std::string const p = syncedPath(path); !p.empty()) {
			openForWriting[{fp->dir_sect, fp->dir_ptr}] = p;
			writes[share_sync::key(p)]++;
		}
	}
	return result;
}

FRESULT __wrap_f_close(FIL* fp) {
	// Only a file open for writing: a read of the same file closed meanwhile, the sync's own among them, is no save.
	if ((fp->flag & FA_WRITE) == 0 || syncWriting) {
		return __real_f_close(fp);
	}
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

// A remount (StorageManager::initSD) leaves every file opened before it invalid: none is open for writing now.
FRESULT __wrap_f_mount(FATFS* fs, const TCHAR* path, BYTE opt) {
	openForWriting.clear();
	return __real_f_mount(fs, path, opt);
}

FRESULT __wrap_f_rename(const TCHAR* path_old, const TCHAR* path_new) {
	FRESULT const result = __real_f_rename(path_old, path_new);
	if (result == FR_OK && configured() && !syncWriting) {
		saved.erase(syncedPath(path_old));
		std::erase(exporting, syncedPath(path_old)); // not tried again by that name
		if (std::string const p = syncedPath(path_new); !p.empty()) {
			noteSaved(p);
		}
	}
	return result;
}
}
// NOLINTEND(readability-identifier-naming)
