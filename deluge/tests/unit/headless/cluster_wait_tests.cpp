// A sample cluster wanted at once while the card reader is in the middle of reading it (AudioFileManager's
// loadEnqueuedClusterNow()). On the Deluge the DMA is done in a moment. Here the read takes as long as the disk does, so the
// audio routine has to run meanwhile (engine patch 0178), and nothing it does may take the cluster away.
#include "sampled_song.h"
#include "extern.h"
#include "held_cluster_read.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
Sample* sampleOfClip(int clip) {
	return static_cast<Sample*>(static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(clip))->sampleHolder.audioFile);
}
/// The first cluster of the sample's, from this one on, that isn't in memory.
int clusterNotInMemory(Sample& sample, int from = 1) {
	for (int i = from; i < sample.clusters.getNumElements() - 1; i++) {
		if (sample.clusters.getElement(i)->cluster == nullptr) {
			return i;
		}
	}
	FAIL("every cluster of the sample is in memory");
	return 0;
}
Cluster* get(Sample* sample, int index, int instruction) {
	return sample->clusters.getElement(index)->getCluster(sample, index, instruction);
}
void letGo(Cluster* cluster) {
	if (cluster != nullptr) {
		audioFileManager.removeReasonFromCluster(*cluster, "test");
	}
}
/// A WAV of 32-bit floats, which the firmware converts once it has read them, running the audio routine as it does.
std::string putFloats(std::string const& name, double seconds) {
	std::vector<uint8_t> wav = sampled_song::wavFile(seconds, sampled_song::sine(441), {.bits = 32});
	wav[20] = 3; // the format: floats
	for (size_t at = 44; at + 4 <= wav.size(); at += 4) {
		float const value = 0.5f * std::sin(float(at) * 0.01f);
		std::memcpy(&wav[at], &value, 4);
	}
	sampled_song::mountTheCard();
	std::string const path = std::string(sampled_song::kSamples) + "/" + name + ".WAV";
	sampled_song::writeCardFile(path, wav.data(), wav.size());
	return path;
}

// What the audio routine may do in the wait, in TheWaitedClusterIsRightWhateverTheAudioRoutineAsksFor
struct {
	Sample* sample = nullptr;
	int waited = 0;
	std::vector<Cluster*> asked;
	Blocks* blocks = nullptr;
	bool nestedLoad = true; ///< One asked for at once in there was loaded: that read would be inside the other's wait
	bool cached = true;     ///< A cluster nothing held, cached before, is still there
	int cachedIndex = 0;
} inTheWait;
} // namespace

TEST_GROUP(ClusterWait) {
	void setup() override {
		if (!noCard()) {
			sampled_song::mountTheCard();
		}
	}
};

// As when a clip's view opens, and its waveform is drawn from a cluster that is being read. Whoever wants it gets it loaded.
TEST(ClusterWait, TheAudioRoutineRunsWhileAClusterBeingReadIsWaitedFor) {
	if (noCard()) {
		return;
	}
	std::string const path = sampled_song::putWav("WAITED", 6, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	Sample* const sample = sampleOfClip(0);
	int const index = clusterNotInMemory(*sample);
	Cluster* const asked = get(sample, index, CLUSTER_ENQUEUE);
	CHECK(asked != nullptr);

	HeldRead held;
	HeldRead::begin();
	Cluster* const got = get(sample, index, CLUSTER_LOAD_IMMEDIATELY);
	bool const loaded = got != nullptr && got->loaded;
	bool const ran = HeldRead::end();

	offline_render::readWhatWasAskedFor();
	int const reasons = asked->numReasonsToBeLoaded;
	letGo(got);
	letGo(asked);
	POINTERS_EQUAL(asked, got);
	CHECK(loaded);
	CHECK_EQUAL(2, reasons); // ours, and none of the wait's left
	CHECK_FALSE(sdRoutineLock);
	CHECK_TRUE_TEXT(ran, "the audio routine didn't run while the card read");
}

// In the wait, what runs beside it asks for more clusters, for one at once, and for all the memory there is, so that every
// cluster nothing holds is stolen. The one waited for has what it has when it is loaded with nothing going on.
TEST(ClusterWait, TheWaitedClusterIsRightWhateverTheAudioRoutineAsksFor) {
	if (sampled_song::noRealCard()) { // a cluster of 512 bytes is smaller than the blocks that take the memory
		return;
	}
	std::string const path = putFloats("FLOATS", 6);
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	Sample* const sample = sampleOfClip(0);
	int const index = clusterNotInMemory(*sample, 5);
	Cluster* const first = get(sample, index, CLUSTER_LOAD_IMMEDIATELY);
	CHECK(first != nullptr);
	std::vector<char> const expected(first->data, first->data + Cluster::size);
	letGo(first);
	{
		Blocks all;
		sampled_song::takeAllMemory(all);
	}
	CHECK(sample->clusters.getElement(index)->cluster == nullptr); // stolen, so it is read again
	int const cached = clusterNotInMemory(*sample, index + 4);
	letGo(get(sample, cached, CLUSTER_LOAD_IMMEDIATELY));
	CHECK(sample->clusters.getElement(cached)->cluster != nullptr);

	Blocks blocks;
	inTheWait = {.sample = sample, .waited = index, .asked = {}, .blocks = &blocks, .cachedIndex = cached};
	Cluster* const asked = get(sample, index, CLUSTER_ENQUEUE);
	CHECK(asked != nullptr);
	HeldRead held([] {
		auto& here = inTheWait;
		for (int i = 1; i <= 2; i++) {
			here.asked.push_back(get(here.sample, here.waited + i, CLUSTER_ENQUEUE));
		}
		Cluster* const nested = get(here.sample, here.waited + 3, CLUSTER_LOAD_IMMEDIATELY);
		here.nestedLoad = nested != nullptr;
		letGo(nested);
		sampled_song::takeAllMemory(*here.blocks);
		here.cached = here.sample->clusters.getElement(here.cachedIndex)->cluster != nullptr;
	});
	HeldRead::begin();
	Cluster* const got = get(sample, index, CLUSTER_LOAD_IMMEDIATELY);
	bool const right = got != nullptr && got->loaded && std::equal(expected.begin(), expected.end(), got->data);
	bool const ran = HeldRead::end();
	blocks.release();
	offline_render::readWhatWasAskedFor();
	bool othersLoaded = inTheWait.asked.size() == 2;
	for (Cluster* const other : inTheWait.asked) {
		othersLoaded = othersLoaded && other != nullptr && other->loaded;
		letGo(other);
	}
	letGo(got);
	letGo(asked);
	bool const nestedLoad = inTheWait.nestedLoad;
	bool const cachedThere = inTheWait.cached;
	inTheWait = {};

	POINTERS_EQUAL(asked, got);
	CHECK(right);
	CHECK_FALSE(nestedLoad);
	CHECK_FALSE(cachedThere); // stolen in the wait
	CHECK(othersLoaded);
	CHECK(ran);
}

// The card fails the read. Whoever wanted it at once gets nothing, as ever, and it is read again for who else wants it. And
// a cluster can be loaded at once again.
TEST(ClusterWait, AWaitedReadThatFailsIsAskedForAgain) {
	if (noCard()) {
		return;
	}
	std::string const path = sampled_song::putWav("FAILED", 6, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	Sample* const sample = sampleOfClip(0);
	int const index = clusterNotInMemory(*sample);
	Cluster* const asked = get(sample, index, CLUSTER_ENQUEUE);
	CHECK(asked != nullptr);

	HeldRead held(nullptr, true);
	HeldRead::begin();
	Cluster* const got = get(sample, index, CLUSTER_LOAD_IMMEDIATELY);
	HeldRead::end();
	bool const loadedThen = asked->loaded;
	Cluster* const another = get(sample, clusterNotInMemory(*sample, index + 1), CLUSTER_LOAD_IMMEDIATELY);
	bool const anotherLoaded = another != nullptr && another->loaded;
	letGo(another);
	CHECK(offline_render::readWhatWasAskedFor());
	bool const loadedAfter = asked->loaded;
	letGo(asked);

	POINTERS_EQUAL(nullptr, got);
	CHECK_FALSE(loadedThen);
	CHECK(anotherLoaded);
	CHECK(loadedAfter);
}
