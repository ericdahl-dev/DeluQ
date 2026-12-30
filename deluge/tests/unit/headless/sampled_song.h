// Songs with samples in them (song_content.h), as a user's card has them: written to the card, loaded as one chosen in the
// load-song UI is, and what they play rendered offline (offline_render.h). For the tests of sampled synths
// (sampled_synth_tests.cpp), of audio clips (audio_clip_tests.cpp) and of the song at start (start_song_tests.cpp).
#pragma once
#include "CppUTest/TestHarness.h"
#include "allocator_blocks.h"
#include "boot_once.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/ui.h"
#include "host_main.h"
#include "model/song/song.h"
#include "offline_render.h"
#include "playback/playback_handler.h"
#include "song_content.h"
#include "storage/cluster/cluster.h"
#include "storage/storage_manager.h"
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

extern Song* currentSong;
extern uint32_t jcong; // util/waves.cpp

namespace sampled_song {
constexpr char const* kSamples = "SAMPLES/DELUQTST";

inline void mountTheCard() {
	bootOnce();
	host_main::run(0); // The scheduler's tasks, one of which reads what a song being loaded waits for
	CHECK(StorageManager::initSD() == Error::NONE);
	for (char const* folder : {"SONGS", "SAMPLES", kSamples}) {
		FRESULT const made = f_mkdir(folder);
		CHECK(made == FR_OK || made == FR_EXIST);
	}
}

/// Writes a WAV to the card's folder for the tests' samples (wavFile()). Its path. A path is given one content only in a
/// run: the firmware keeps the files it has read.
inline std::string putWav(std::string const& name, double seconds, std::function<double(double, int)> const& value,
                          SampleFormat format = {}) {
	mountTheCard();
	std::vector<uint8_t> const wav = wavFile(seconds, value, format);
	std::string const path = std::string(kSamples) + "/" + name + ".WAV";
	writeCardFile(path, wav.data(), wav.size());
	return path;
}

/// Loads the song at this path on the card, as a song chosen in the load-song UI is.
inline void loadSong(std::string const& path) {
	currentSong->setSongFullPath(path.c_str());
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
}
/// Writes the song to the card and loads it.
inline void loadSong(SongFile const& song) {
	mountTheCard();
	std::string const text = song.text();
	writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
	loadSong("SONGS/DELUQTST.XML");
}
/// Saves the song now loaded, as the save-song UI writes it. The file saved, SONGS/DELUQTS2.XML.
inline std::string saveOnly() {
	char const* const path = "SONGS/DELUQTS2.XML";
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
	      == Error::NONE);
	return readCardFile(path);
}
/// The same, and loads that.
inline std::string saveAndLoadAgain() {
	std::string const saved = saveOnly();
	loadSong(std::string("SONGS/DELUQTS2.XML"));
	return saved;
}

/// The loaded song, playing, rendered offline. While one exists nothing else renders.
class Playing {
public:
	explicit Playing(bool arrangement = false) {
		AudioEngine::audioRoutineLocked = true;
		currentSong->lastClipInstanceEnteredStartPos = arrangement ? 0 : -1;
		jcong = 380116160; // The firmware's random numbers (time-stretch's hops use them) from their start-up value
		playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	}
	~Playing() {
		stop();
		render(0.1);
		AudioEngine::audioRoutineLocked = false;
	}
	Playing(Playing const&) = delete;
	Playing& operator=(Playing const&) = delete;

	void stop() {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
	/// This many more seconds of it, added to what was heard.
	Playing& render(double seconds) {
		size_t const until = heard.left.size() + Heard::at(seconds);
		while (rendered_ < until) {
			if (!offline_render::readWhatWasAskedFor()) {
				FAIL("the card's reads never ended");
			}
			for (StereoSample const& sample : offline_render::window()) {
				ahead_.push_back(offline_render::toCodec(sample.l, AudioEngine::masterVolumeAdjustmentL) / 2147483648.0);
				ahead_.push_back(offline_render::toCodec(sample.r, AudioEngine::masterVolumeAdjustmentR) / 2147483648.0);
				rendered_++;
			}
		}
		for (size_t i = heard.left.size(); i < until; i++) {
			heard.left.push_back(ahead_[2 * i]);
			heard.right.push_back(ahead_[2 * i + 1]);
		}
		return *this;
	}
	Heard heard;

private:
	size_t rendered_ = 0;
	std::vector<double> ahead_; ///< Every frame rendered, the last window's past the time asked for too
};

/// Takes the memory the firmware's allocator has left, down to blocks of 1 KiB: the sample clusters nothing holds are
/// stolen for it, as on a Deluge whose memory is full.
inline void takeAllMemory(Blocks& blocks) {
	for (uint32_t size : {64 << 10, 16 << 10, 4 << 10, 1 << 10}) {
		while (void* const block = GeneralMemoryAllocator::get().allocLowSpeed(size)) {
			blocks.push_back(block);
		}
	}
}

/// Takes the memory that is left, the fast one too, but for this many KiB, in blocks of 64 KiB or less.
inline void takeAllMemoryBut(size_t spare, Blocks& taken) {
	takeAllMemory(taken);
	for (uint32_t const size : {4 << 10, 1 << 10, 256, 64}) {
		while (void* const block = GeneralMemoryAllocator::get().allocMaxSpeed(size)) {
			taken.push_back(block);
		}
	}
	for (size_t given = 0; given < spare << 10 && !taken.empty(); taken.pop_back()) {
		given += GeneralMemoryAllocator::get().getAllocatedSize(taken.back());
		GeneralMemoryAllocator::get().dealloc(taken.back());
	}
}

/// Whether there is no card like a Deluge's to play from: none at all, or one of small clusters. A playing sample holds
/// the cluster it is in and the next, and time-stretch reads around both, so from clusters of 512 bytes (the headless
/// tests' usual card's: less than a render of wide samples) samples cut out and stretched ones dip, however fast they are
/// read. scripts/pc-suites.sh runs these tests on a card of 32 KiB clusters, as a Deluge's own (Streaming32K).
inline bool noRealCard() {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return true;
	}
	mountTheCard();
	return Cluster::size < 4096;
}
} // namespace sampled_song
