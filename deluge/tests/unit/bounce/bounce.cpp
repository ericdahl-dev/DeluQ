// The offline bounce (bounce.h).
#include "bounce.h"
#include "bounce_wav.h"
#include "host_audio_offline.h"
#include "host_main.h"
#include "host_stop.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "storage/storage_manager.h"
#include "task_scheduler/task_scheduler.h"
extern "C" {
#include "ff.h"
}
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

extern Song* currentSong;
extern TaskManager taskManager;

namespace bounce {
namespace {
constexpr int kSnapshotTries = 5;
// No frame taken for this long (wall time) while frames are asked for: the engine has stopped rendering.
constexpr double kStallSeconds = 20;

std::string snapshotOf; // the card the process's snapshot is of, once made

double now() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Copies the file, opened read-only, to `to`; the FNV-1a hash of what was read, or false if it couldn't.
bool copyHashing(std::string const& from, std::string const& to, uint64_t& hash, std::string& why) {
	int const in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
	if (in < 0) {
		why = from + ": " + std::strerror(errno);
		return false;
	}
	int const out = to.empty() ? -1 : open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (!to.empty() && out < 0) {
		why = to + ": " + std::strerror(errno);
		close(in);
		return false;
	}
	hash = 1469598103934665603ULL;
	std::vector<uint8_t> buffer(1 << 16);
	bool ok = true;
	while (true) {
		ssize_t const n = read(in, buffer.data(), buffer.size());
		if (n < 0) {
			why = from + ": " + std::strerror(errno);
			ok = false;
			break;
		}
		if (n == 0) {
			break;
		}
		for (ssize_t i = 0; i < n; i++) {
			hash = (hash ^ buffer[i]) * 1099511628211ULL;
		}
		if (out >= 0 && write(out, buffer.data(), n) != n) {
			why = to + ": " + std::strerror(errno);
			ok = false;
			break;
		}
	}
	close(in);
	if (out >= 0 && close(out) != 0 && ok) {
		why = to + ": " + std::strerror(errno);
		ok = false;
	}
	return ok;
}

// The card copied to a file of the bounce's own. The live engine may save to the card while it's copied, so the card
// is read again after: the copy stands if both reads were the same, else it's made again.
bool snapshot(std::string const& card, std::string const& tempDir, std::string& path, std::string& why) {
	path = tempDir + "/deluq-bounce-card-" + std::to_string(getpid()) + ".img";
	for (int i = 0; i < kSnapshotTries; i++) {
		uint64_t copied = 0;
		uint64_t again = 0;
		if (!copyHashing(card, path, copied, why) || !copyHashing(card, "", again, why)) {
			std::remove(path.c_str());
			return false;
		}
		if (copied == again) {
			return true;
		}
	}
	std::remove(path.c_str());
	why = card + " kept changing while it was copied (" + std::to_string(kSnapshotTries) + " tries)";
	return false;
}

// The firmware started on the snapshot, once in the process; the snapshot's file is unlinked once the engine has it
// open, so nothing is left behind however the process ends.
bool startOn(std::string const& card, std::string const& tempDir, std::string& why) {
	if (!snapshotOf.empty()) {
		if (card != snapshotOf) {
			why = "one card per process: this one bounces from " + snapshotOf;
			return false;
		}
		return true;
	}
	std::string path;
	if (!snapshot(card, tempDir, path, why)) {
		return false;
	}
	setenv("HEADLESS_CARD", path.c_str(), 1);
	setenv("HEADLESS_REALTIME", "0", 1); // never a real-time thread: the live engine's are
	host_main::boot();
	Error const error = StorageManager::initSD();
	std::remove(path.c_str());
	if (error != Error::NONE) {
		why = "the card snapshot didn't mount";
		return false;
	}
	// The scheduler's tasks registered, then the offline codec's idle hook in place of host_main.cpp's: while frames
	// are taken the clock follows them, and moves on to the next task's time when nothing is due, where a sleep would
	// wait for ever (host_audio_offline.h).
	host_main::run(0);
	taskManager.idleHook = &host_audio_offline::idle;
	snapshotOf = card;
	return true;
}

// The host's song file written into the snapshot's SONGS folder; its path on the card.
bool putSong(std::string const& file, std::string& songPath, std::string& why) {
	std::FILE* in = std::fopen(file.c_str(), "rb");
	if (in == nullptr) {
		why = file + ": " + std::strerror(errno);
		return false;
	}
	std::vector<char> bytes;
	char buffer[4096];
	for (size_t n; (n = std::fread(buffer, 1, sizeof buffer, in)) > 0;) {
		bytes.insert(bytes.end(), buffer, buffer + n);
	}
	std::fclose(in);
	std::string name = file.substr(file.find_last_of('/') + 1);
	songPath = "SONGS/" + name;
	f_mkdir("SONGS"); // there already, usually
	FIL out;
	UINT written = 0;
	bool const ok = f_open(&out, songPath.c_str(), FA_WRITE | FA_CREATE_ALWAYS) == FR_OK
	                && f_write(&out, bytes.data(), (UINT)bytes.size(), &written) == FR_OK && written == bytes.size();
	if (f_close(&out) != FR_OK || !ok) {
		why = "couldn't write " + songPath + " into the card snapshot";
		return false;
	}
	return true;
}

bool loadSong(std::string const& path, std::string& why) {
	FILINFO info;
	if (f_stat(path.c_str(), &info) != FR_OK) {
		why = path + " isn't on the card";
		return false;
	}
	currentSong->setSongFullPath(path.c_str());
	if (!openUI(&loadSongUI)) {
		why = "the load-song UI didn't open";
		return false;
	}
	loadSongUI.performLoad();
	return true;
}

// Ticks to frames at the song's tempo (32.32 fixed-point samples a tick).
uint64_t framesOf(uint64_t ticks) {
	return (ticks * currentSong->timePerTimerTickBig) >> 32;
}

int32_t arrangementEnd() {
	int32_t end = 0;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		for (int32_t i = 0; i < output->clipInstances.getNumElements(); i++) {
			ClipInstance const* instance = output->clipInstances.getElement(i);
			end = std::max(end, instance->pos + instance->length);
		}
	}
	return end;
}

int32_t longestClip() {
	int32_t longest = 0;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		longest = std::max(longest, currentSong->sessionClips.getClipAtIndex(i)->loopLength);
	}
	return longest;
}

// Takes this many frames, running the firmware's main loop until they're taken. False if it stopped first.
bool takeFrames(uint64_t frames, host_audio_offline::Sink const& sink, std::string& why) {
	host_audio_offline::take(frames, sink);
	uint64_t lastTaken = host_audio_offline::taken();
	double lastMoved = now();
	while (!host_audio_offline::holding()) {
		host_main::run(0.002);
		if (host_stop::requested()) {
			why = "stopped";
			return false;
		}
		if (host_audio_offline::taken() != lastTaken) {
			lastTaken = host_audio_offline::taken();
			lastMoved = now();
		}
		else if (now() - lastMoved > kStallSeconds) {
			why = "the engine stopped rendering";
			return false;
		}
	}
	return true;
}
} // namespace

Result run(Options const& options) {
	Result result;
	if (!startOn(options.card, options.tempDir, result.error)) {
		return result;
	}
	std::string songPath = options.song;
	if (!options.songFile.empty() && !putSong(options.songFile, songPath, result.error)) {
		return result;
	}
	if (!loadSong(songPath, result.error)) {
		return result;
	}

	int32_t ticks = 0;
	bool arrangement = false;
	if (options.bars > 0) {
		result.lengthRule = "bars given";
		ticks = (int32_t)(options.bars * currentSong->timeSignature.barLength(currentSong->getBarLength()) + 0.5);
	}
	else if (int32_t const end = arrangementEnd(); end > 0) {
		result.lengthRule = "arrangement end";
		ticks = end;
		arrangement = true;
	}
	else {
		result.lengthRule = "clip loop";
		ticks = longestClip();
	}
	result.songFrames = framesOf(ticks);
	if (result.songFrames == 0) {
		result.error = "the song has no length (no clips, and no bars given)";
		return result;
	}

	WavWriter wav;
	if (!wav.open(options.out, result.error)) {
		return result;
	}
	bool writeFailed = false;
	auto const sink = [&](int32_t const* frames, size_t count) {
		for (size_t i = 0; i < count * 2; i++) {
			int32_t const magnitude = frames[i] == INT32_MIN ? INT32_MAX : std::abs(frames[i]);
			result.peak = std::max(result.peak, magnitude);
		}
		writeFailed = !wav.write(frames, count) || writeFailed;
	};

	// From the top: the arrangement, or the session as the song starts at boot. No count-in.
	currentSong->lastClipInstanceEnteredStartPos = arrangement ? 0 : -1;
	double const started = now();
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	bool ok = takeFrames(result.songFrames, sink, result.error);
	if (playbackHandler.isEitherClockActive()) {
		playbackHandler.endPlayback();
	}
	uint64_t const tailFrames = (uint64_t)(options.tailSeconds * 44100 + 0.5);
	if (ok && tailFrames > 0) {
		ok = takeFrames(tailFrames, sink, result.error);
	}
	host_audio_offline::take(0, nullptr);
	result.wallSeconds = now() - started;
	result.frames = wav.frames();
	if (!wav.close() || writeFailed) {
		ok = false;
		result.error = options.out + ": a write failed (disk full?)";
	}
	if (!ok) {
		std::remove(options.out.c_str());
		return result;
	}
	result.ok = true;
	return result;
}

} // namespace bounce
