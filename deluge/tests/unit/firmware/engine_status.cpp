#include "engine_status.h"
#include "OSLikeStuff/scheduler_api.h"
#include "model/clip/clip.h"
#include "model/instrument/non_audio_instrument.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/mode/arrangement.h"
#include "playback/playback_handler.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace engine_status {
namespace {
/// After every priority registerTasks() gives out, so it runs only with time to spare, and ten times a second.
constexpr uint8_t kPriority = 99;
constexpr double kInterval = 0.1;
// Its longest interval (below) is 1 s: past that the scheduler runs it even ahead of the audio routine.

// The published state, under a sequence lock as the HDMI mirror's is (surface/hdmi_shared.h): odd while being written,
// 0 before anything is.
std::atomic<uint32_t> sequence{0};
Status published{};
Status collected{}; ///< The task's own, so the lock is odd only for a copy
TaskID task = -1;

Kind kindOf(OutputType type) {
	switch (type) {
	case OutputType::SYNTH: return Kind::synth;
	case OutputType::KIT: return Kind::kit;
	case OutputType::MIDI_OUT: return Kind::midi;
	case OutputType::CV: return Kind::cv;
	case OutputType::AUDIO: return Kind::audio;
	default: return Kind::none;
	}
}

void describe(Output const& output, Track& track) {
	track.kind = kindOf(output.type);
	char const* const name = output.name.get();
	if (name[0] == '\0' && (track.kind == Kind::midi || track.kind == Kind::cv)) {
		// Past the 16 MIDI channels are the MPE zones and the like, and past the CV outputs both at once: the kind alone.
		int const channel = static_cast<NonAudioInstrument const&>(output).getChannel();
		if (channel < (track.kind == Kind::midi ? 16 : 2)) {
			std::snprintf(track.name, sizeof track.name, "%s %d", kindName(track.kind), channel + 1);
		}
		else {
			std::snprintf(track.name, sizeof track.name, "%s", kindName(track.kind));
		}
	}
	else if (name[std::strspn(name, "0123456789")] == '\0') { // a number, or nothing
		std::snprintf(track.name, sizeof track.name, "%s%s%s", kindName(track.kind), name[0] ? " " : "", name);
	}
	else {
		std::snprintf(track.name, sizeof track.name, "%s", name);
	}
}

void publish() {
	collect(collected);
	uint32_t const at = sequence.load(std::memory_order_relaxed);
	sequence.store(at + 1, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release);
	std::memcpy(&published, &collected, sizeof published);
	sequence.store(at + 2, std::memory_order_release);
}
} // namespace

void collect(Status& status) {
	std::memset(&status, 0, sizeof status);
	// Null while the old song is torn down to make room for the next (deleteOldSongBeforeLoadingNew(), deluge.cpp);
	// otherwise a whole song: one being loaded is preLoadedSong until it is complete (PlaybackHandler::doSongSwap()).
	Song* const song = currentSong;
	if (song == nullptr) {
		return;
	}
	status.song = true;
	std::snprintf(status.songName, sizeof status.songName, "%s", song->name.get());
	status.bpm = song->calculateBPM(playbackHandler.getTimePerInternalTickFloat()); // follows a clock from outside
	status.playing = playbackHandler.isEitherClockActive();
	status.recording = playbackHandler.isCurrentlyRecording();
	status.externalClock = playbackHandler.isExternalClockActive();
	if (status.playing) {
		int64_t const position = currentPlaybackMode == &arrangement ? arrangement.getLivePos()
		                                                             : playbackHandler.getActualSwungTickCount();
		int64_t const barLength = std::max<int64_t>(song->getBarLength(), 1);
		int64_t const beatLength = std::max<int64_t>(song->getQuarterNoteLength(), 1);
		int64_t const ticks = std::max<int64_t>(position, 0);
		status.bar = int32_t(ticks / barLength) + 1;
		status.beat = int32_t(ticks % barLength / beatLength) + 1;
	}
	if (Clip const* const clip = song->getCurrentClip(); clip != nullptr && clip->output != nullptr) {
		describe(*clip->output, status.current);
	}
	for (Output const* output = song->firstOutput; output != nullptr; output = output->next) {
		if (status.trackCount < kMaxTracks) {
			describe(*output, status.tracks[status.trackCount]);
		}
		status.trackCount++;
	}
}

bool install() {
	if (task >= 0) {
		return true;
	}
	// Not while the card is being read from inside another task (RESOURCE_SD_ROUTINE): that task may be halfway
	// through changing the song. The state then stays as it was for that long.
	task = addRepeatingTask(publish, kPriority, kInterval / 2, kInterval, 1.0, "engine status",
	                        RESOURCE_SD_ROUTINE);
	if (task < 0) {
		std::fputs("engine status: the scheduler's task list is full: the HDMI dashboard has no song or tracks\n", stderr);
		return false;
	}
	publish();
	return true;
}

void uninstall() {
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	sequence.store(0, std::memory_order_release);
}

bool read(Status& status) {
	for (int tries = 0; tries < 4; tries++) {
		uint32_t const before = sequence.load(std::memory_order_acquire);
		if (before == 0) {
			return false;
		}
		if (before & 1) {
			continue;
		}
		Status copy;
		std::memcpy(&copy, &published, sizeof copy);
		std::atomic_thread_fence(std::memory_order_acquire);
		if (sequence.load(std::memory_order_relaxed) == before) {
			status = copy;
			return true;
		}
	}
	return false;
}

} // namespace engine_status
