// The firmware's thread and a sample cluster that the card reader is in the middle of reading (AudioFileManager): one that is
// let go of, and one that is wanted at once. On the Deluge the DMA is done in a moment. Here the read takes as long as the
// disk does, so the audio routine has to run meanwhile, or the sound stops.
#include "sampled_song.h"
#include "host_card.h"
#include "host_main.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

namespace {
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}

/// The next read of a sample cluster, held on the card reader's thread until the audio routine has run 20 more times.
class HeldRead {
public:
	HeldRead() : were_(host_main::audioRoutineHooks()) {
		calls_ = 0;
		begun_ = false;
		over_ = false;
		ran_ = false;
		host_main::setAudioRoutineHooks([] { calls_++; }, were_.after);
		host_card::setBeforeClusterRead(&hold);
	}
	~HeldRead() {
		end();
		host_card::setBeforeClusterRead(nullptr);
		host_main::setAudioRoutineHooks(were_.before, were_.after);
	}
	HeldRead(HeldRead const&) = delete;
	HeldRead& operator=(HeldRead const&) = delete;

	/// Hands the clusters asked for to the card reader, and returns once it holds the first.
	static void begin() {
		audioFileManager.loadAnyEnqueuedClusters();
		for (int ms = 0; ms < 10000 && !begun_; ms++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		CHECK_TRUE_TEXT(begun_, "the card reader was given no read");
	}
	/// Runs the audio routine, as the main loop does, until the read is let go. Whether the routine could run 20 times.
	static bool end() {
		while (begun_ && !over_) {
			AudioEngine::runRoutine();
			std::this_thread::yield();
		}
		return ran_;
	}

private:
	static void hold() {
		if (begun_.exchange(true)) {
			return;
		}
		uint32_t const from = calls_;
		for (int ms = 0; ms < 10000 && calls_ < from + 20; ms++) { // the limit only ends a run that fails
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ran_ = calls_ >= from + 20;
		over_ = true;
	}
	static inline std::atomic<uint32_t> calls_;
	static inline std::atomic<bool> begun_;
	static inline std::atomic<bool> over_;
	static inline std::atomic<bool> ran_;
	host_main::AudioRoutineHooks were_;
};

Sample* sampleOfTheFirstClip() {
	offline_render::readWhatWasAskedFor();
	return static_cast<Sample*>(static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0))->sampleHolder.audioFile);
}
/// A cluster of the sample's that isn't in memory.
int clusterNotInMemory(Sample& sample) {
	for (int i = 0; i < sample.clusters.getNumElements() - 1; i++) {
		if (sample.clusters.getElement(i)->cluster == nullptr) {
			return i;
		}
	}
	FAIL("every cluster of the sample is in memory");
	return 0;
}
} // namespace

TEST_GROUP(ClusterWait) {
	void setup() override {
		if (!noCard()) {
			sampled_song::mountTheCard();
		}
	}
};

// A sample that no song uses any more is deleted from memory while a cluster of it, which nothing wants now either, is being
// read.
TEST(ClusterWait, TheAudioRoutineRunsWhileAClusterBeingReadIsLetGo) {
	if (noCard()) {
		return;
	}
	std::string const path = sampled_song::putWav("LETGO", 6, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	Sample* const sample = sampleOfTheFirstClip();
	sampled_song::loadSong(sampled_song::SongFile().synth("type=\"sine\"", "", ""));
	offline_render::readWhatWasAskedFor();
	CHECK_EQUAL(0, sample->numReasonsToBeLoaded);
	int const index = clusterNotInMemory(*sample);
	Cluster* const cluster = sample->clusters.getElement(index)->getCluster(sample, index, CLUSTER_ENQUEUE);
	CHECK(cluster != nullptr);

	HeldRead held;
	HeldRead::begin();
	audioFileManager.removeReasonFromCluster(*cluster, "test");
	bool const deleted = audioFileManager.tryToDeleteAudioFileFromMemoryIfItExists(path.c_str());
	bool const ran = HeldRead::end();

	CHECK(deleted);
	CHECK(offline_render::readWhatWasAskedFor());
	CHECK_TRUE_TEXT(ran, "the audio routine didn't run while the card read");
}

// A cluster that is being read is wanted at once, as when a clip's start is moved to it. Whoever wants it gets it loaded.
TEST(ClusterWait, TheAudioRoutineRunsWhileAClusterBeingReadIsWaitedFor) {
	if (noCard()) {
		return;
	}
	std::string const path = sampled_song::putWav("WAITED", 6, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	Sample* const sample = sampleOfTheFirstClip();
	int const index = clusterNotInMemory(*sample);
	Cluster* const asked = sample->clusters.getElement(index)->getCluster(sample, index, CLUSTER_ENQUEUE);
	CHECK(asked != nullptr);

	HeldRead held;
	HeldRead::begin();
	Cluster* const got = sample->clusters.getElement(index)->getCluster(sample, index, CLUSTER_LOAD_IMMEDIATELY);
	bool const loaded = got != nullptr && got->loaded;
	bool const ran = HeldRead::end();

	offline_render::readWhatWasAskedFor();
	if (got != nullptr) {
		audioFileManager.removeReasonFromCluster(*got, "test");
	}
	audioFileManager.removeReasonFromCluster(*asked, "test");
	POINTERS_EQUAL(asked, got);
	CHECK(loaded);
	CHECK_TRUE_TEXT(ran, "the audio routine didn't run while the card read");
}
