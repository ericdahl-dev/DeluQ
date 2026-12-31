#include "engine_status.h"
#include "command_path.h"
#include "drum_command_engine.h"
#include "haze_command_engine.h"
#include "hosted_command_engine.h"
#include "OSLikeStuff/scheduler_api.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "master_command_engine.h"
#include "mix_command_engine.h"
#include "model/clip/clip.h"
#include "model/instrument/non_audio_instrument.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/mode/arrangement.h"
#include "playback/playback_handler.h"
#include "song_compressor_engine.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <tuple>
#include <type_traits>

namespace engine_status {
namespace {
/// After every priority registerTasks() gives out, so it runs only with time to spare, and ten times a second.
constexpr uint8_t kPriority = 99;
constexpr double kInterval = 0.1;
// Its longest interval (below) is 1 s: past that the scheduler runs it even ahead of the audio routine.

// The published state, under a sequence lock as the HDMI mirror's is (surface/hdmi_shared.h): odd while being written,
// 0 before anything is. In words, each a relaxed atomic, so a read that meets a write is no data race, only thrown
// away.
static_assert(std::is_trivially_copyable_v<Status> && sizeof(Status) % sizeof(uint32_t) == 0);
using Words = std::array<uint32_t, sizeof(Status) / sizeof(uint32_t)>;
std::atomic<uint32_t> sequence{0};
std::array<std::atomic<uint32_t>, std::tuple_size_v<Words>> published{};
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
		// Past the 16 MIDI channels are the MPE zones and the like, and past the CV outputs both at once: the kind
		// alone.
		int const channel = static_cast<NonAudioInstrument const&>(output).getChannel();
		if (channel < (track.kind == Kind::midi ? 16 : 2)) {
			snprintf(track.name, sizeof track.name, "%s %d", kindName(track.kind), channel + 1);
		}
		else {
			snprintf(track.name, sizeof track.name, "%s", kindName(track.kind));
		}
	}
	else if (name[std::strspn(name, "0123456789")] == '\0') { // a number, or nothing
		snprintf(track.name, sizeof track.name, "%s%s%s", kindName(track.kind), name[0] ? " " : "", name);
	}
	else {
		snprintf(track.name, sizeof track.name, "%s", name);
	}
}

void publish() {
	collect(collected);
	Words const words = std::bit_cast<Words>(collected);
	uint32_t const at = sequence.load(std::memory_order_relaxed);
	sequence.store(at + 1, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release);
	for (size_t i = 0; i < words.size(); i++) {
		published[i].store(words[i], std::memory_order_relaxed);
	}
	sequence.store(at + 2, std::memory_order_release);
}
} // namespace

void collect(Status& status) {
	std::memset(&status, 0, sizeof status);
	// A UI over the view: getRootUI() is null while songs are swapped.
	RootUI* const root = getRootUI();
	status.menu = root != nullptr && getCurrentUI() != static_cast<UI*>(root);
	status.rootView = root == nullptr                                              ? RootView::other
	                  : root == &sessionView                                       ? RootView::song
	                  : root == &arrangerView                                      ? RootView::arranger
	                  : root == &automationView                                    ? RootView::automation
	                  : root == &instrumentClipView || root == &audioClipView      ? RootView::clip
	                                                                               : RootView::other;
	// Null while the old song is torn down to make room for the next (deleteOldSongBeforeLoadingNew(), deluge.cpp);
	// otherwise a whole song: one being loaded is preLoadedSong until it is complete (PlaybackHandler::doSongSwap()).
	Song* const song = currentSong;
	if (song == nullptr) {
		return;
	}
	status.song = true;
	snprintf(status.songName, sizeof status.songName, "%s", song->name.get());
	status.bpm = song->calculateBPM(playbackHandler.getTimePerInternalTickFloat()); // follows a clock from outside
	status.playing = playbackHandler.isEitherClockActive();
	status.recording = playbackHandler.isCurrentlyRecording();
	// Its ticks stay behind if playing stops during one. After it, the clock starts again from 0 with the song.
	status.countIn = status.playing && playbackHandler.ticksLeftInCountIn != 0;
	status.externalClock = playbackHandler.isExternalClockActive();
	if (status.playing && !status.countIn) {
		int64_t const position = currentPlaybackMode == &arrangement ? arrangement.getLivePos()
		                                                             : playbackHandler.getActualSwungTickCount();
		int64_t const barLength = std::max<int64_t>(song->getBarLength(), 1);
		int64_t const beatLength = std::max<int64_t>(song->getQuarterNoteLength(), 1);
		int64_t const ticks = std::max<int64_t>(position, 0);
		status.bar = int32_t(ticks / barLength) + 1;
		status.beat = int32_t(ticks % barLength / beatLength) + 1;
	}
	Output const* currentOutput = nullptr;
	if (Clip const* const clip = song->getCurrentClip(); clip != nullptr && clip->output != nullptr) {
		currentOutput = clip->output;
		describe(*currentOutput, status.current);
	}
	status.arranger = currentPlaybackMode == &arrangement;
	status.anySolo = status.arranger ? song->getAnyOutputsSoloingInArrangement() : song->getAnyClipsSoloing();
	status.currentTrack = -1;
	for (Output const* output = song->firstOutput; output != nullptr; output = output->next) {
		if (status.trackCount < kMaxTracks) {
			Track& track = status.tracks[status.trackCount];
			describe(*output, track);
			track.hue = output->colour;
			if (status.arranger) {
				track.muted = output->mutedInArrangementMode;
				track.soloed = output->soloingInArrangementMode;
			}
			else if (Clip const* const active = output->getActiveClip(); active != nullptr) {
				track.soloed = active->soloingInSessionMode;
				track.off = !active->activeIfNoSolo;
			}
			using command_path::Param;
			auto const position = [](int32_t knob) { return static_cast<uint8_t>(std::clamp<int32_t>(knob + 64, 0, 128)); };
			if (std::optional<int32_t> const volume = mix_command::knobPosition(Param::volume, output)) {
				track.hasVolume = true;
				track.volume = position(*volume);
				track.pan = position(mix_command::knobPosition(Param::pan, output).value_or(0));
			}
			if (trackOutputOf != nullptr) {
				status.trackOutput[status.trackCount] = trackOutputOf(status.trackCount);
			}
			if (output == currentOutput) {
				status.currentTrack = status.trackCount;
			}
		}
		if (output->getActiveClip() != nullptr) {
			status.gridCount++;
		}
		status.trackCount++;
	}
	hosted_command::describe(status.device);
	drum_command::describe(status.drums);
	song_compressor::describe(status.songPage, status.device);
	master_command::collect(status.master);
	haze_command::describe(status.haze);
	status.haze.songNumber = static_cast<uint8_t>(command_path::queue().song());
	// The grid's columns, as SessionView::gridTrackFromIndex() counts them: the song's last output with an active clip
	// is column 0.
	status.gridScroll = song->songGridScrollX;
	int32_t index = 0;
	int32_t column = status.gridCount;
	for (Output const* output = song->firstOutput; output != nullptr; output = output->next, index++) {
		if (output->getActiveClip() != nullptr && --column < kMaxTracks) {
			status.grid[column] = index < kMaxTracks ? static_cast<uint8_t>(index) : kNotListed;
		}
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

void publishNow() {
	if (task >= 0) {
		publish();
	}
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
		Words words;
		for (size_t i = 0; i < words.size(); i++) {
			words[i] = published[i].load(std::memory_order_relaxed);
		}
		std::atomic_thread_fence(std::memory_order_acquire);
		if (sequence.load(std::memory_order_relaxed) == before) {
			std::memcpy(&status, words.data(), sizeof status);
			return true;
		}
	}
	return false;
}

} // namespace engine_status
