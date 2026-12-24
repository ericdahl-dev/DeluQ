// The firmware's own reads of the card, a song's or a preset's, beside what plays (../firmware/host_card.cpp): as on the
// Deluge (RZA1/diskio.c), they let the sample clusters asked for be read first and the audio routine run while they
// wait, and give up on a card that doesn't answer.
#include "sampled_song.h"
#include "host_card.h"
#include "host_main.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include <atomic>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {
std::atomic<uint32_t> audioRoutineCalls{0};
std::atomic<bool> answer{true};
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
/// Counts the audio routine's calls while it lives.
class CountingAudio {
public:
	CountingAudio() : were_(host_main::audioRoutineHooks()) {
		audioRoutineCalls = 0;
		host_main::setAudioRoutineHooks([] { audioRoutineCalls++; }, were_.after);
	}
	~CountingAudio() { host_main::setAudioRoutineHooks(were_.before, were_.after); }

private:
	host_main::AudioRoutineHooks were_;
};
/// A file of this many bytes, each its place in the file (its low 8 bits), put on the card and opened.
struct OpenFile {
	FIL file{};
	OpenFile(char const* path, size_t size) {
		std::vector<uint8_t> bytes(size);
		for (size_t i = 0; i < size; i++) {
			bytes[i] = uint8_t(i);
		}
		sampled_song::writeCardFile(path, bytes.data(), bytes.size());
		CHECK_EQUAL(FR_OK, f_open(&file, path, FA_READ));
	}
	~OpenFile() { f_close(&file); }
	FRESULT read(std::vector<uint8_t>& into) {
		UINT got = 0;
		return f_read(&file, into.data(), into.size(), &got);
	}
};
} // namespace

TEST_GROUP(OwnCardReads) {
	void setup() override {
		if (!noCard()) {
			sampled_song::mountTheCard();
		}
	}
	void teardown() override {
		answer = true;
		host_card::setBeforeOwnTransfer(nullptr);
	}
};

// Reading a file a sector at a time, as the firmware reads a song: the audio routine is run for each, so a song that
// plays goes on while another loads.
TEST(OwnCardReads, TheAudioRoutineRunsForEachRead) {
	if (noCard()) {
		return;
	}
	OpenFile file("PIECES.BIN", 64 * 512);
	CountingAudio counting;
	std::vector<uint8_t> sector(512);
	for (int i = 0; i < 64; i++) {
		CHECK_EQUAL(FR_OK, file.read(sector));
		CHECK_EQUAL(1, sector[1]);
	}
	CHECK(audioRoutineCalls >= 64);
}

// A card that takes its time: here, until the audio routine has run 20 more times.
TEST(OwnCardReads, TheAudioRoutineRunsWhileAReadWaitsForTheCard) {
	if (noCard()) {
		return;
	}
	OpenFile file("SLOW.BIN", 512);
	CountingAudio counting;
	host_card::setBeforeOwnTransfer([] {
		uint32_t const from = audioRoutineCalls;
		while (audioRoutineCalls < from + 20 && answer) {
			std::this_thread::yield();
		}
	});
	std::vector<uint8_t> sector(512);
	CHECK_EQUAL(FR_OK, file.read(sector));
	CHECK_EQUAL(1, sector[1]);
	CHECK(audioRoutineCalls >= 20);
}

// A card that never answers: the read fails after 2 s, as on the Deluge. What it was to fill is left alone when the card
// answers after all, and the next read is fine.
TEST(OwnCardReads, ACardThatDoesNotAnswerIsAnError) {
	if (noCard()) {
		return;
	}
	OpenFile file("STUCK.BIN", 512);
	answer = false;
	host_card::setBeforeOwnTransfer([] {
		while (!answer) {
			std::this_thread::yield();
		}
	});
	std::vector<uint8_t> sector(512, 0xEE);
	CHECK_EQUAL(FR_DISK_ERR, file.read(sector));
	host_card::setBeforeOwnTransfer(nullptr);
	answer = true;
	OpenFile next("AFTER.BIN", 512);
	std::vector<uint8_t> after(512);
	CHECK_EQUAL(FR_OK, next.read(after));
	CHECK_EQUAL(1, after[1]);
	CHECK_EQUAL(0xEE, sector[1]);
}

// Sample clusters asked for go first: when the firmware's own read is done so are they, but for the finishing off, which
// waits for the read to end.
TEST(OwnCardReads, TheSampleClustersAskedForAreReadFirst) {
	if (noCard()) {
		return;
	}
	auto const path = sampled_song::putWav("FIRST", 1, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	auto* const clip = static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0));
	auto* const sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	OpenFile file("OWN.BIN", 512);
	std::vector<Cluster*> asked;
	for (int i = 2; i < 10 && i < sample->clusters.getNumElements() - 1; i++) {
		asked.push_back(sample->clusters.getElement(i)->getCluster(sample, i, CLUSTER_ENQUEUE));
		CHECK(asked.back() != nullptr);
	}
	std::vector<uint8_t> sector(512);
	FRESULT const result = file.read(sector);
	audioFileManager.loadAnyEnqueuedClusters();
	bool const pending = audioFileManager.hasClusterLoadsPending();
	offline_render::readWhatWasAskedFor();
	for (Cluster* const cluster : asked) {
		audioFileManager.removeReasonFromCluster(*cluster, "test");
	}
	CHECK_EQUAL(FR_OK, result);
	CHECK_FALSE(asked.empty());
	CHECK_FALSE(pending);
}
