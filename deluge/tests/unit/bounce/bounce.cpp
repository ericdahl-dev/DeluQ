// The offline bounce (bounce.h).
#include "bounce.h"
#include "clip_rounds.h"
#include "export_files.h"
#include "export_folder.h"
#include "export_progress.h"
#include "live_set.h"
#include "master_record.h"
#include "host_audio_offline.h"
#include "host_main.h"
#include "host_stop.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/output.h"
#include "model/song/song.h"
#include "model/model_stack.h"
#include "model/voice/voice.h"
#include "modulation/params/param_set.h"
#include "playback/mode/arrangement.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/storage_manager.h"
#include "task_scheduler/task_scheduler.h"
#include "unplayable_samples.h"
extern "C" {
#include "ff.h"
}
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <numeric>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

extern Song* currentSong;
extern bool sdRoutineLock;
extern "C" uint8_t currentlyAccessingCard;
extern TaskManager taskManager;

namespace bounce {
namespace {
constexpr int kSnapshotTries = 5;
// No frame taken for this long (wall time) while frames are asked for: the engine has stopped rendering.
constexpr double kStallSeconds = 20;
// The tracks have died away once nothing was louder than -72 dBFS for this long: longer than an echo of a bar takes to come.
constexpr uint64_t kQuietSeconds = 5;

constexpr char const* kTooLong = "longer than the WAV format's 4 GB limit (about 4 h 30 min)";

std::string snapshotOf; // the card the process's snapshot is of, once made

double now() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Copies the file, opened read-only, into out (from its start; -1: only read it); the FNV-1a hash of what was read, or
// false if it couldn't.
bool copyHashing(std::string const& from, int out, std::string const& to, uint64_t& hash, std::string& why) {
	int const in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
	if (in < 0) {
		why = from + ": " + std::strerror(errno);
		return false;
	}
	if (out >= 0 && (lseek(out, 0, SEEK_SET) != 0 || ftruncate(out, 0) != 0)) {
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
		progress::copied(uint64_t(n));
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
	return ok;
}

// The card copied to a file of the bounce's own. The live engine may save to the card while it's copied, so the card
// is read again after: the copy stands if both reads were the same, else it's made again.
// The file is the bounce's own: made new (mkstemp: O_EXCL, a name nobody else has), and removed on every way out but
// success.
bool snapshot(std::string const& card, std::string const& tempDir, std::string& path, std::string& why) {
	std::vector<char> name(tempDir.begin(), tempDir.end());
	for (char const c : "/" + std::string(export_files::kCopy) + "XXXXXX") {
		name.push_back(c);
	}
	name.push_back('\0');
	int const out = mkstemp(name.data());
	if (out < 0) {
		why = tempDir + ": can't make the card's snapshot there: " + std::strerror(errno);
		return false;
	}
	path = name.data();
	for (int i = 0; i < kSnapshotTries; i++) {
		uint64_t copied = 0;
		uint64_t again = 0;
		if (!copyHashing(card, out, path, copied, why) || !copyHashing(card, -1, path, again, why)) {
			close(out);
			std::remove(path.c_str());
			return false;
		}
		if (copied == again) {
			if (close(out) != 0) {
				why = path + ": " + std::strerror(errno);
				std::remove(path.c_str());
				return false;
			}
			return true;
		}
	}
	close(out);
	std::remove(path.c_str());
	why = card + " kept changing while it was copied (" + std::to_string(kSnapshotTries) + " tries)";
	return false;
}

// The render waits for the card (its reads done before each call of the audio routine, which renders at most two of the
// offline codec's rooms, 32 frames each): it runs ahead of real time, and a sample's next cluster read too late would
// end its voice. As the firmware's own offline stem export waits (audio_engine.cpp, routine()).
bool readsStuck = false; // reads not done after kStallSeconds: the render goes on without them, and the bounce fails
void waitForTheCard() {
	// Called from inside a card access or a render (an allocation there can reach the audio routine), nothing would
	// finish the reads.
	if (sdRoutineLock || currentlyAccessingCard != 0 || AudioEngine::audioRoutineLocked) {
		return;
	}
	double const started = now();
	while (!readsStuck && audioFileManager.hasClusterLoadsPending() && audioFileManager.canLoadClusters()) {
		audioFileManager.loadAnyEnqueuedClusters();
		readsStuck = now() - started > kStallSeconds;
	}
}

// The firmware started on the snapshot, once in the process; the snapshot's file is unlinked once the engine has it
// open, so nothing is left behind however the process ends.
bool startOn(std::string const& card, std::string const& tempDir, std::string& why) {
	// As the engine plays them live (deluq_instance.h, notesSoundAtOnce), and with the same setting to have them upstream's way.
	char const* const atOnce = std::getenv("DELUQ_NOTES_AT_ONCE");
	Voice::soundsAtOnce = atOnce == nullptr || std::strcmp(atOnce, "0") != 0;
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
	host_main::setAudioRoutineHooks(&waitForTheCard, nullptr);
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

// The files that the song's load couldn't get (the wrap at the end of this file).
std::vector<std::string> lostSamples;

bool loadSong(std::string const& path, std::string& why) {
	lostSamples.clear();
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
	if (getCurrentUI() == &loadSongUI) { // refused, and the blank song is still there (engine patches 0063 and 0080)
		loadSongUI.close();
		why = path + " can't be loaded: it isn't a song, or it was cut off";
		return false;
	}
	return true;
}

// Ticks to frames at the song's tempo (32.32 fixed-point samples a tick), in two halves so no product overflows 64 bits
// (ticks under 2^31, whole samples a tick under 2^32).
uint64_t framesOf(uint64_t ticks) {
	uint64_t const perTick = currentSong->timePerTimerTickBig;
	return ticks * (perTick >> 32) + ((ticks * (perTick & 0xFFFFFFFFull)) >> 32);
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

int64_t mostTicksToMeet() {
	return int64_t(kMostBarsToMeet) * currentSong->timeSignature.barLength(currentSong->getBarLength());
}

// The longest clip's loop. One that is on plays until all its notes have had their turn (clip_rounds.h), within kMostBarsToMeet bars.
int32_t longestClip() {
	int64_t longest = 0;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const clip = currentSong->sessionClips.getClipAtIndex(i);
		int64_t ticks = clip->loopLength;
		if (currentSong->isClipActive(clip)) {
			for (int64_t const loop : loopsOfNotes(*clip)) {
				int64_t const together = std::lcm(ticks, std::max<int64_t>(loop, 1));
				ticks = together <= mostTicksToMeet() ? together : ticks;
			}
		}
		longest = std::max(longest, ticks);
	}
	return int32_t(longest);
}

// How long the clips that are on in the song view play until all their loops start together again, kMostBarsToMeet bars at
// most; meet: whether they did. 0: nothing is on.
int32_t untilTheLoopsMeet(bool& meet) {
	std::vector<int64_t> loops;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const clip = currentSong->sessionClips.getClipAtIndex(i);
		if (currentSong->isClipActive(clip)) {
			std::vector<int64_t> const its = loopsOfNotes(*clip);
			loops.insert(loops.end(), its.begin(), its.end());
		}
	}
	int64_t const most = mostTicksToMeet();
	int64_t together = loops.empty() ? 0 : 1;
	for (int64_t const loop : loops) {
		together = std::lcm(together, std::max<int64_t>(loop, 1));
		if (together > most) {
			meet = false;
			return int32_t(most);
		}
	}
	return int32_t(together);
}

// Takes this many frames, running the firmware's main loop until they're taken. False if it stopped first.
bool takeFrames(uint64_t frames, host_audio_offline::Sink const& sink, std::string& why) {
	host_audio_offline::take(frames, sink);
	uint64_t lastTaken = host_audio_offline::taken();
	double lastMoved = now();
	while (!host_audio_offline::holding()) {
		host_main::run(0.002);
		progress::rendered();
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

// The arrangement, or the session as the song starts at boot. No count-in, and not round the arranger's loop: a bounce goes to the end
// (loopingAllowed() says so of the firmware's own export).
void playFromTheTop(bool arrangement) {
	currentSong->arrangerLoop.on = false; // In the bounce's own copy of the song, which is never saved
	currentSong->lastClipInstanceEnteredStartPos = arrangement ? 0 : -1;
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
}

// Plays the song for this many frames, which its ticks take at its tempo. Where the arrangement changes the tempo only playing it tells: then
// until it is there, a few hundredths of a second late at most, and frames is what that took: most at most, or it is an error (why). take: the next
// frames; false if it stopped first.
bool takeSong(int32_t ticks, uint64_t& frames, uint64_t most, std::string& why, std::function<bool(uint64_t frames)> const& take) {
	if (currentPlaybackMode != &arrangement
	    || !currentSong->paramManager.getUnpatchedParamSet()->params[deluge::modulation::params::UNPATCHED_TEMPO].isAutomated()) {
		return take(frames);
	}
	frames = 0;
	while (playbackHandler.isEitherClockActive()) {
		int64_t const left = ticks - playbackHandler.getCurrentInternalTickCount();
		if (left <= 0) {
			break;
		}
		if (frames >= most) {
			why = std::string("its tempo slows down, which makes it ") + kTooLong;
			return false;
		}
		// Part of what is left at the tempo there is now, as it may get faster.
		uint64_t const now = std::min(std::clamp<uint64_t>(framesOf(uint64_t(left)) / 8, 256, 441000), most - frames);
		if (!take(now)) {
			return false;
		}
		frames += now;
	}
	return true;
}

// The tracks' files are without the song's volume, and the reverb's has it taken off again (track_tap.h). That goes wrong where an automation moves it:
// what rings is from notes that were sent at another volume than there is now. So then it stands still, in the middle.
void holdTheSongsVolume() {
	constexpr int32_t kVolume = deluge::modulation::params::UNPATCHED_VOLUME;
	UnpatchedParamSet& params = *currentSong->paramManager.getUnpatchedParamSet();
	if (!params.params[kVolume].isAutomated()) {
		return;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithThreeMainThings* const song = currentSong->setupModelStackWithSongAsTimelineCounter(memory);
	params.deleteAutomationForParamBasicForSetup(song->addParamCollectionSummary(currentSong->paramManager.getUnpatchedParamSetSummary()), kVolume);
	params.params[kVolume].setCurrentValueBasicForSetup(0);
}

// The song's tracks into files (track_files.h): its length, then the tail with the song stopped, tailFrames of it or, with
// untilQuiet, until nothing has sounded for kQuietSeconds. What went wrong for all of them, or "".
std::string renderTracks(ExportFolder& folder, bool arrangement, int32_t ticks, uint64_t tailFrames, bool untilQuiet, uint64_t mostFrames, Result& result) {
	TrackFiles tracks(folder);
	std::string error;
	readsStuck = false;
	int64_t const bar = currentSong->timeSignature.barLength(currentSong->getBarLength());
	progress::begin(export_lines::Step::tracks, uint32_t((ticks + bar - 1) / bar), result.songFrames + tailFrames, result.songFrames);
	holdTheSongsVolume();
	auto const render = [&](uint64_t frames, uint64_t ahead = 0) {
		tracks.take(ahead, frames);
		return takeFrames(ahead + frames, nullptr, error);
	};
	// The rest of the render before the song goes out first: the files begin with the song's own first frame.
	uint64_t const ahead = AudioEngine::getNumSamplesLeftToOutputFromPreviousRender();
	playFromTheTop(arrangement);
	bool ok = takeSong(ticks, result.songFrames, mostFrames - tailFrames, error, [&, first = ahead](uint64_t frames) mutable { return render(frames, std::exchange(first, 0)); });
	if (playbackHandler.isEitherClockActive()) {
		playbackHandler.endPlayback();
	}
	uint64_t rendered = result.songFrames;
	uint64_t const most = result.songFrames + tailFrames;
	auto const diedAway = [&] {
		return untilQuiet && rendered >= std::max(tracks.soundsUntil(), result.songFrames) + kQuietSeconds * 44100;
	};
	while (ok && rendered < most && !diedAway()) {
		uint64_t const more = untilQuiet ? std::min<uint64_t>(most - rendered, 44100) : most - rendered;
		ok = render(more);
		rendered += more;
	}
	host_audio_offline::take(0, nullptr);
	if (ok && readsStuck) {
		ok = false;
		error = "the card's reads never ended";
	}
	if (ok) {
		// Died away: the files end with the last sound.
		bool const quiet = diedAway();
		result.frames = quiet ? std::max(tracks.soundsUntil(), result.songFrames) : rendered;
		error = tracks.finish(result.frames, quiet);
		result.tracks = tracks.tracks();
	}
	return error;
}

// The clips of the song view as loops (clip_loops.h). What went wrong for all of them, or "".
std::string renderLoops(ExportFolder& folder, std::string const& songPath, bool withNotes, Result& result) {
	readsStuck = false;
	Player const player{
	    .loadSong = [&](std::string& why) { return loadSong(songPath, why); },
	    .play = [] { playFromTheTop(false); },
	    .render = [](uint64_t frames, std::string& why) {
		    if (!takeFrames(frames, nullptr, why)) {
			    return false;
		    }
		    why = readsStuck ? "the card's reads never ended" : "";
		    return !readsStuck;
	    },
	    .stop = [] {
		    if (playbackHandler.isEitherClockActive()) {
			    playbackHandler.endPlayback();
		    }
	    },
	    .ahead = [] { return uint64_t(AudioEngine::getNumSamplesLeftToOutputFromPreviousRender()); }};
	std::string const file = songPath.substr(songPath.find_last_of('/') + 1);
	result.loops.emplace().withNotes = withNotes;
	std::string const error = renderClipLoops(folder, player, file.substr(0, file.find_last_of('.')), *result.loops);
	host_audio_offline::take(0, nullptr);
	return error;
}

// What an export with loops has beside its WAVs and lacks, for the message; "": it has all.
std::string whatIsntIn(ExportFolder const& folder, ClipLoops const& loops, bool anyLoop) {
	std::vector<std::string> names{"Clips", "CLIPS.JSON", "CLIPS.TXT"};
	if (anyLoop || !folder.has("Clips")) {
		names.push_back(inAFileName(loops.song) + ".als");
	}
	names.emplace_back("REPORT.TXT");
	std::string lacks;
	for (std::string const& name : names) {
		lacks += folder.has(name) ? "" : (lacks.empty() ? "" : ", ") + name;
	}
	return lacks;
}

// The song's export: its tracks, unless there is no length for them, and its clips if they are wanted. The folder is there if anything
// of it is.
void renderExport(Options const& options, std::string const& songPath, bool arrangement, int32_t ticks, uint64_t tailFrames, bool untilQuiet, Result& result) {
	double const started = now();
	using export_lines::Why;
	result.failed = Why::share;
	ExportFolder folder(options.files != nullptr ? *options.files : master_record::posixFiles());
	if (result.error = folder.open(options.tracks); !result.error.empty()) {
		return;
	}
	result.failed = Why::ended;
	if (result.songFrames > 0) {
		std::string const error = renderTracks(folder, arrangement, ticks, tailFrames, untilQuiet, options.mostFrames, result);
		if (!error.empty() && !(options.clips && error == TrackFiles::kSilent)) {
			result.error = error;
			result.failed = result.tracks.empty() || error == TrackFiles::kSilent ? Why::ended : Why::share; // of all it played, nothing could be written
			return;
		}
		result.noTracks = error;
	}
	std::string lacks;
	if (options.clips) {
		// Once the WAVs are there, a disk that is full doesn't cost them: the lists and the set are what isn't there.
		std::string const error = renderLoops(folder, songPath, options.withNotes, result);
		if (!error.empty() && !folder.failed()) {
			result.error = error;
			return;
		}
		bool const anyLoop = std::any_of(result.loops->clips.begin(), result.loops->clips.end(), [](ClipLoop const& loop) { return !loop.file.empty(); });
		if (!anyLoop && !result.noTracks.empty()) {
			result.error = folder.has("Clips") ? "no track and no clip makes a sound" : error;
			return;
		}
		std::vector<std::string> fullLength;
		for (TrackFile const& track : result.tracks) {
			if (!track.file.empty()) {
				fullLength.push_back(track.file + (track.wholeKit ? " (the whole kit with its effects, in place of its drums)" : ""));
			}
		}
		progress::begin(export_lines::Step::set);
		if (folder.has("Clips")) {
			auto& samples = result.loops->samples;
			for (auto& sample : samples) {
				for (TrackFile const& track : result.tracks) {
					if (!track.file.empty() && track.column == sample.column && track.drum == sample.drum && track.samples.contains(sample.file)) {
						sample.played = true;
					}
				}
			}
			for (auto const& file : result.lostSamples) {
				if (std::none_of(samples.begin(), samples.end(), [&](auto const& sample) { return sample.file == file && sample.missing; })) {
					samples.push_back({file, 0, 0, "", true});
				}
			}
			writeLiveSet(folder, *result.loops, fullLength);
		}
		if (folder.failed()) {
			lacks = whatIsntIn(folder, *result.loops, anyLoop);
		}
		if (!folder.has("Clips")) {
			result.loops.reset(); // None was rendered
		}
	}
	if (host_stop::requested()) {
		result.error = "stopped";
		return;
	}
	result.lacks = lacks;
	result.failed = Why::share;
	if (result.error = lacks.empty() ? folder.publish() : folder.publishIncomplete(); !result.error.empty()) {
		return;
	}
	result.failed.reset();
	std::string missing;
	if (!lacks.empty()) {
		missing = "INCOMPLETE: no " + lacks + " (the disk is full, or a write failed). The rest is in " + folder.path();
	}
	for (std::string const& sample : result.lostSamples) {
		missing += (&sample == &result.lostSamples.front() ? (missing.empty() ? "" : "; ") + std::string("samples that aren't on the card, or can't be played: ") : ", ") + sample;
	}
	bool alreadyMissing = false;
	for (TrackFile const& track : result.tracks) {
		result.peak = std::max(result.peak, track.peak);
		if (!track.missing.empty()) {
			missing += (alreadyMissing ? ", " : missing.empty() ? "missing: " : "; missing: ") + track.name + " (" + track.missing + ")";
			alreadyMissing = true;
		}
	}
	std::vector<ClipLoop> loops = result.loops ? result.loops->clips : std::vector<ClipLoop>{};
	if (result.loops) {
		loops.insert(loops.end(), result.loops->returns.begin(), result.loops->returns.end());
	}
	for (ClipLoop const& loop : loops) {
		if (!loop.missing.empty()) {
			missing += (alreadyMissing ? ", " : missing.empty() ? "missing: " : "; missing: ") + nameOf(loop) + " section " + std::to_string(loop.section) + " (" + loop.missing + ")";
			alreadyMissing = true;
		}
	}
	result.error = missing;
	result.wallSeconds = now() - started;
	result.ok = missing.empty();
}
} // namespace

std::string badNumbers(Options const& options) {
	if (!std::isfinite(options.bars) || options.bars < 0 || options.bars > kMaxBars) {
		return "bars: 0 (the song's own length) to " + std::to_string((int)kMaxBars);
	}
	if (double const tail = options.tailSeconds.value_or(0); !std::isfinite(tail) || tail < 0 || tail > kMaxTailSeconds) {
		return "tail: 0 to " + std::to_string((int)kMaxTailSeconds) + " seconds";
	}
	return "";
}

Result run(Options const& options) {
	Result result;
	if (result.error = badNumbers(options); !result.error.empty()) {
		return result;
	}
	if (options.tracks.empty() == options.out.empty()) {
		result.error = "either a WAV for the mix or a folder for the tracks";
		return result;
	}
	if (options.clips && options.tracks.empty()) {
		result.error = "the clips' loops go in the tracks' folder";
		return result;
	}
	if (options.tracksOf != Of::theSong && (options.tracks.empty() || options.bars > 0 || (options.tracksOf == Of::nothing && !options.clips))) {
		result.error = "what the tracks are of goes with a folder for them, without bars; none of them, with the clips' loops";
		return result;
	}
	result.failed = export_lines::Why::card;
	progress::begin(export_lines::Step::song);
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
	result.lostSamples = lostSamples;
	result.failed = export_lines::Why::ended;

	int32_t ticks = 0;
	bool arrangement = false;
	if (options.bars > 0) {
		result.lengthRule = "bars given";
		double const wanted = options.bars * currentSong->timeSignature.barLength(currentSong->getBarLength()) + 0.5;
		if (wanted >= (double)INT32_MAX) {
			result.error = "too many bars for the song's position (2^31 ticks)";
			return result;
		}
		ticks = (int32_t)wanted;
	}
	else if (options.tracksOf == Of::nothing) {
		result.noTracks = "only the clips' loops were asked for";
	}
	else if (int32_t const end = arrangementEnd(); end > 0 && options.tracksOf != Of::songView) {
		result.lengthRule = "arrangement end";
		ticks = end;
		arrangement = true;
	}
	else if (options.tracksOf == Of::arrangement) {
		result.error = "the song has no arrangement";
		return result;
	}
	else if (!options.tracks.empty()) {
		ticks = untilTheLoopsMeet(result.loopsMeet);
		if (ticks == 0 && options.clips) {
			result.noTracks = options.tracksOf == Of::songView ? "nothing is on in the song view" : "nothing is on in the song view, and the song has no arrangement";
		}
		else if (ticks == 0) {
			result.error = "the song has no arrangement, and no clip is on in the song view";
			return result;
		}
		result.lengthRule = ticks == 0 ? "" : result.loopsMeet ? "loops meet" : "64 bars, the loops don't meet";
	}
	else {
		result.lengthRule = "clip loop";
		ticks = longestClip();
	}
	result.songFrames = framesOf(ticks);
	if (result.songFrames == 0 && result.noTracks.empty()) {
		result.error = "the song has no length (no clips, and no bars given)";
		return result;
	}
	bool const untilQuiet = !options.tracks.empty() && !options.tailSeconds; // the tail ends by itself
	uint64_t const tailFrames = untilQuiet ? (uint64_t)(kMaxTracksTail * 44100) : (uint64_t)(options.tailSeconds.value_or(0) * 44100 + 0.5);
	if (result.songFrames + tailFrames > options.mostFrames) {
		result.error = kTooLong;
		return result;
	}

	if (!options.tracks.empty()) {
		renderExport(options, songPath, arrangement, ticks, tailFrames, untilQuiet, result);
		return result;
	}

	size_t const slash = options.out.find_last_of('/');
	std::string const folder = slash == std::string::npos ? "." : slash == 0 ? "" : options.out.substr(0, slash);
	std::string const name = slash == std::string::npos ? options.out : options.out.substr(slash + 1);
	master_record::WavFile wav(options.files != nullptr ? *options.files : master_record::posixFiles(), {});
	if (name.empty() || !wav.create(folder, name)) {
		result.error = options.out + ": can't make the file";
		return result;
	}
	bool writeFailed = false;
	readsStuck = false;
	auto const sink = [&](int32_t const* frames, size_t count) {
		for (size_t i = 0; i < count * 2; i++) {
			int32_t const magnitude = frames[i] == INT32_MIN ? INT32_MAX : std::abs(frames[i]);
			result.peak = std::max(result.peak, magnitude);
		}
		writeFailed = !wav.write(frames, count, 2) || writeFailed;
	};

	double const started = now();
	playFromTheTop(arrangement);
	bool ok = takeSong(ticks, result.songFrames, options.mostFrames - tailFrames, result.error, [&](uint64_t frames) { return takeFrames(frames, sink, result.error); });
	if (playbackHandler.isEitherClockActive()) {
		playbackHandler.endPlayback();
	}
	if (ok && tailFrames > 0) {
		ok = takeFrames(tailFrames, sink, result.error);
	}
	host_audio_offline::take(0, nullptr);
	result.wallSeconds = now() - started;
	result.frames = wav.frames();
	if (readsStuck) {
		ok = false;
		result.error = "the card's reads never ended";
	}
	if (writeFailed) {
		ok = false;
		result.error = options.out + ": a write failed (disk full?)";
	}
	if (!ok) {
		wav.discard();
		return result;
	}
	wav.finish();
	if (wav.stopped() == master_record::Stop::cantFinish) {
		wav.discard();
		result.error = options.out + ": couldn't finish the WAV";
		return result;
	}
	result.ok = true;
	return result;
}

} // namespace bounce

// A sample that the loader fails on (engine patch 0050): the engine says so in a popup, which nobody sees here (firmware/CMakeLists.txt, --wrap).
// NOLINTBEGIN(readability-identifier-naming,bugprone-reserved-identifier): the linker's names
extern "C" {
void __real__ZN6hosted10unplayable4noteEPKcNS0_3WhyE(char const* path, hosted::unplayable::Why why);
void __wrap__ZN6hosted10unplayable4noteEPKcNS0_3WhyE(char const* path, hosted::unplayable::Why why) {
	std::vector<std::string>& lost = bounce::lostSamples;
	if (path != nullptr && *path != 0 && std::find(lost.begin(), lost.end(), path) == lost.end()) {
		lost.emplace_back(path);
	}
	__real__ZN6hosted10unplayable4noteEPKcNS0_3WhyE(path, why);
}
}
// NOLINTEND(readability-identifier-naming,bugprone-reserved-identifier)
