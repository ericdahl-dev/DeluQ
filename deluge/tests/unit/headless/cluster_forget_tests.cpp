// A sample cluster that nobody wants any more while the card reader is in the middle of reading it (engine patch 0179): its
// sample is deleted, its clip's voice is gone for good, or the allocator looks for memory beside it. The engine waited for the
// end of the read, without the audio routine, and in the render too. Now it goes on, and the cluster's memory stays the
// read's until that has ended. In each test the read is held until the audio routine has run 20 times.
#include "sampled_song.h"
#include "held_cluster_read.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include "RZA1/sdhi/inc/sd_async.h"
}

namespace {
constexpr uint8_t kMine = 0x5A;

bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
Cluster* get(Sample* sample, int index, int instruction = CLUSTER_ENQUEUE) {
	return sample->clusters.getElement(index)->getCluster(sample, index, instruction);
}
Cluster* inMemory(Sample* sample, int index) {
	return sample->clusters.getElement(index)->cluster;
}
void letGo(Cluster* cluster) {
	if (cluster != nullptr) {
		audioFileManager.removeReasonFromCluster(*cluster, "test");
	}
}
/// A sample of 6 s in memory that no song uses, and where it is on the card. Each name once in a run.
Sample* unusedSample(std::string const& name, std::string& path) {
	path = sampled_song::putWav(name, 6, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	auto* const sample = static_cast<Sample*>(
	    static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0))->sampleHolder.audioFile);
	sampled_song::loadSong(sampled_song::SongFile().synth("type=\"sine\"", "", ""));
	offline_render::readWhatWasAskedFor();
	CHECK_EQUAL(0, sample->numReasonsToBeLoaded);
	return sample;
}
bool isThere(Sample const* sample) {
	for (int i = 0; i < audioFileManager.audioFiles.getNumElements(); i++) {
		if (audioFileManager.audioFiles.getElement(i) == sample) {
			return true;
		}
	}
	return false;
}
/// What of the sample's file this cluster holds.
std::string onTheCard(std::string const& path, int index) {
	return sampled_song::readCardFile(path).substr(index * Cluster::size, Cluster::size);
}
bool holds(Cluster const* cluster, std::string const& bytes) {
	return cluster != nullptr && cluster->loaded && std::memcmp(cluster->data, bytes.data(), bytes.size()) == 0;
}

/// Gives back five of these blocks that lie in a row, of 64 KiB each: room for eight or nine clusters of 32 KiB.
void giveBackARow(Blocks& taken) {
	GeneralMemoryAllocator& memory = GeneralMemoryAllocator::get();
	std::sort(taken.begin(), taken.end());
	auto const next = [&](size_t i) {
		return memory.getRegion(taken[i]) == MEMORY_REGION_STEALABLE && memory.getAllocatedSize(taken[i]) >= 64 << 10
		       && static_cast<char*>(taken[i + 1]) - static_cast<char*>(taken[i]) <= int(memory.getAllocatedSize(taken[i])) + 64;
	};
	for (size_t i = 0; i + 5 < taken.size(); i++) {
		if (next(i) && next(i + 1) && next(i + 2) && next(i + 3) && next(i + 4)) {
			for (int given = 0; given < 5; given++) {
				memory.dealloc(taken[i]);
				taken.erase(taken.begin() + i);
			}
			return;
		}
	}
	FAIL("no five blocks in a row");
}

/// Every block there is, each byte ours: a read into memory that was given away shows.
struct AllMemory {
	Blocks blocks;
	void take() {
		sampled_song::takeAllMemory(blocks);
		for (uint32_t const size : {512, 256}) { // down to what a Sample itself takes
			while (void* const block = GeneralMemoryAllocator::get().allocLowSpeed(size)) {
				blocks.push_back(block);
			}
		}
		for (void* const block : blocks) {
			std::memset(block, kMine, GeneralMemoryAllocator::get().getAllocatedSize(block));
		}
	}
	[[nodiscard]] bool untouched() const {
		return std::ranges::all_of(blocks, [](void* block) {
			auto const* const bytes = static_cast<uint8_t const*>(block);
			return std::all_of(bytes, bytes + GeneralMemoryAllocator::get().getAllocatedSize(block),
			                   [](uint8_t byte) { return byte == kMine; });
		});
	}
};
} // namespace

TEST_GROUP(ClusterForget) {
	void setup() override {
		if (!noCard()) {
			sampled_song::mountTheCard();
		}
	}
};

// The sample is deleted from memory, as when its file is, or when a song is loaded that has no room for it.
TEST(ClusterForget, TheAudioRoutineRunsWhileAClusterBeingReadIsLetGo) {
	if (noCard()) {
		return;
	}
	std::string path;
	Sample* const sample = unusedSample("LETGO", path);
	Cluster* const cluster = get(sample, 5);
	CHECK(cluster != nullptr);

	HeldRead held;
	HeldRead::begin();
	letGo(cluster);
	bool const deleted = audioFileManager.tryToDeleteAudioFileFromMemoryIfItExists(path.c_str());
	AllMemory all;
	all.take();
	bool const ran = HeldRead::end();
	bool const ended = offline_render::readWhatWasAskedFor();
	bool const untouched = all.untouched();

	CHECK(deleted);
	CHECK(ended);
	CHECK(untouched);
	CHECK_TRUE_TEXT(ran, "the audio routine didn't run while the card read");
}

// The allocator steals the whole sample for the memory the render asks for, as it starts reading a clip's next cluster ahead.
// The audio routine can't run inside itself, so nothing may be waited for there.
TEST(ClusterForget, TheRenderDoesNotWaitForAClusterOfASampleItSteals) {
	if (sampled_song::noRealCard()) {
		return;
	}
	std::string path;
	Sample* const sample = unusedSample("STOLEN", path);
	Cluster* const cluster = get(sample, 5);
	CHECK(cluster != nullptr);

	AllMemory all;
	HeldRead held;
	HeldRead::begin();
	letGo(cluster);
	AudioEngine::audioRoutineLocked = true; // as in the render
	all.take();
	AudioEngine::audioRoutineLocked = false;
	bool const stolen = !isThere(sample);
	bool const ran = HeldRead::end();
	bool const ended = offline_render::readWhatWasAskedFor();

	CHECK(stolen);
	CHECK(ended);
	CHECK(all.untouched());
	CHECK_TRUE_TEXT(ran, "the render waited for the card");
}

// A block larger than a cluster is asked for, and only clusters side by side can make room for it. The one between them
// that is being read isn't taken, though nothing wants it, and the allocator says so when no other is left.
TEST(ClusterForget, TheAllocatorLeavesAClusterBeingReadAlone) {
	if (sampled_song::noRealCard()) {
		return;
	}
	std::string path;
	Sample* const sample = unusedSample("BESIDE", path);
	sample->addReason(); // it stays; its clusters needn't
	Blocks taken;
	sampled_song::takeAllMemoryBut(0, taken);
	GeneralMemoryAllocator& memory = GeneralMemoryAllocator::get();
	giveBackARow(taken);
	std::vector<Cluster*> clusters;
	int index = 3;
	while (Cluster* const cluster = get(sample, index)) {
		clusters.push_back(cluster);
		index++;
	}
	offline_render::readWhatWasAskedFor();
	CHECK(clusters.size() >= 6);
	std::ranges::sort(clusters);
	size_t const middle = clusters.size() / 2;
	audioFileManager.removeReasonFromCluster(*clusters[middle], "test", true); // a hole, and the next one goes there
	Cluster* const between = get(sample, index);
	POINTERS_EQUAL(clusters[middle], between);

	HeldRead held;
	HeldRead::begin();
	for (Cluster* const cluster : clusters) { // between is among them
		letGo(cluster);
	}
	Blocks large;
	while (void* const block = memory.allocLowSpeed(80 << 10)) {
		std::memset(block, kMine, memory.getAllocatedSize(block));
		large.push_back(block);
	}
	bool const stillThere = inMemory(sample, index) == between;
	bool const ran = HeldRead::end();
	bool const ended = offline_render::readWhatWasAskedFor();
	bool const right = holds(inMemory(sample, index), onTheCard(path, index));
	size_t const found = large.size();
	large.release();
	taken.release();
	sample->removeReason("test");

	CHECK(found >= 1);
	CHECK(stillThere);
	CHECK(ended);
	CHECK(right);
	CHECK_TRUE_TEXT(ran, "the allocator waited for the card");
}

// A clip's voice is gone for good, and with it the cluster it waited for. The same part of the sample is wanted again before
// the read has ended: it is read anew, elsewhere, and is right.
TEST(ClusterForget, TheSamePlaceAskedForAgainIsReadAnew) {
	if (noCard()) {
		return;
	}
	std::string path;
	Sample* const sample = unusedSample("AGAIN", path);
	Cluster* const first = get(sample, 5);
	CHECK(first != nullptr);

	HeldRead held;
	HeldRead::begin();
	audioFileManager.removeReasonFromCluster(*first, "test", true);
	bool const gone = inMemory(sample, 5) == nullptr;
	Cluster* const second = get(sample, 5);
	bool const elsewhere = second != first;
	bool const ran = HeldRead::end();
	bool const ended = offline_render::readWhatWasAskedFor();
	bool const right = holds(second, onTheCard(path, 5));
	letGo(second);

	CHECK(gone);
	CHECK(elsewhere);
	CHECK(ended);
	CHECK(right);
	CHECK_TRUE_TEXT(ran, "the audio routine didn't run while the card read");
}

// The read has ended, but the firmware hasn't finished the cluster off. One let go of then goes at once. One let go of
// before, by the allocator's search for memory too, goes when it is finished off.
TEST(ClusterForget, AClusterReadButNotFinishedOffIsLetGo) {
	if (noCard()) {
		return;
	}
	std::string path;
	Sample* const sample = unusedSample("ENDED", path);
	Cluster* const before = get(sample, 5);
	Cluster* const after = get(sample, 6);
	CHECK(before != nullptr && after != nullptr);
	{
		HeldRead held;
		HeldRead::begin();
		audioFileManager.removeReasonFromCluster(*before, "test", true);
		HeldRead::end();
	}
	while (sd_async_busy()) { // both are read, and neither is finished off
		std::this_thread::yield();
	}
	audioFileManager.removeReasonFromCluster(*after, "test", true);
	CHECK(audioFileManager.hasClusterLoadsPending());
	AllMemory all;
	all.take();
	CHECK(offline_render::readWhatWasAskedFor());
	CHECK_FALSE(audioFileManager.hasClusterLoadsPending());
	CHECK(all.untouched());
}

// The memory of each comes back: there is room for eight or nine only, and many are let go of, with songs loaded meanwhile.
TEST(ClusterForget, TheMemoryComesBack) {
	if (sampled_song::noRealCard()) {
		return;
	}
	std::string path;
	Sample* const sample = unusedSample("MANY", path);
	sample->addReason();
	sampled_song::SongFile const song = sampled_song::SongFile().synth("type=\"sine\"", "", "");
	Blocks taken;
	sampled_song::takeAllMemoryBut(1000, taken); // in small blocks, for the songs
	giveBackARow(taken);
	host_card::setBeforeClusterRead([] {
		std::this_thread::sleep_for(std::chrono::milliseconds(3));
		return true;
	});
	int dropped = 0;
	for (int i = 0; i < 120; i++) {
		Cluster* const cluster = get(sample, 2 + i % 10);
		if (cluster == nullptr) {
			break;
		}
		if (!cluster->loaded) {
			audioFileManager.loadAnyEnqueuedClusters();
			audioFileManager.removeReasonFromCluster(*cluster, "test", true);
			dropped++;
		}
		else {
			letGo(cluster);
		}
		if (i % 40 == 20) {
			sampled_song::loadSong(song);
		}
		offline_render::readWhatWasAskedFor(); // so that the next one's read begins at once, and it is let go of in it
	}
	host_card::setBeforeClusterRead(nullptr);
	bool const ended = offline_render::readWhatWasAskedFor();
	taken.release();
	sample->removeReason("test");
	CHECK_EQUAL(120, dropped);
	CHECK(ended);
}
