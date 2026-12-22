// Samples, delay and reverb on the firmware's own allocator (host_memory.cpp): a kit's drum plays a sample from the
// card, which the firmware loads into its stealable memory and plays from; and that memory is stolen back under
// pressure, as on the Deluge. The tests write their own samples to the card (a sine, made here), so they need it
// (HEADLESS_CARD). Their instruments render while the booted song is set aside, as output_meters_song_tests.cpp's do.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "instruments.h"
#include "memory/general_memory_allocator.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "processing/engines/audio_engine.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include "storage/multi_range/multisample_range.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
#include "ff.h"
}

namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace {
constexpr char const* kSineFolder = "SAMPLES/DELUQTST";
constexpr char const* kSinePath = "SAMPLES/DELUQTST/SINE.WAV";

void put16(std::vector<uint8_t>& out, uint32_t value) {
	out.push_back(value & 0xFF);
	out.push_back((value >> 8) & 0xFF);
}
void put32(std::vector<uint8_t>& out, uint32_t value) {
	put16(out, value & 0xFFFF);
	put16(out, value >> 16);
}
/// A 16-bit mono WAV at 44.1 kHz: a 441 Hz sine at half scale, `frames` long.
std::vector<uint8_t> sineWav(uint32_t frames) {
	std::vector<uint8_t> wav;
	auto const tag = [&wav](char const* four) { wav.insert(wav.end(), four, four + 4); };
	tag("RIFF");
	put32(wav, 36 + frames * 2);
	tag("WAVE");
	tag("fmt ");
	put32(wav, 16);
	put16(wav, 1); // PCM
	put16(wav, 1); // mono
	put32(wav, 44100);
	put32(wav, 44100 * 2);
	put16(wav, 2);
	put16(wav, 16);
	tag("data");
	put32(wav, frames * 2);
	for (uint32_t i = 0; i < frames; i++) {
		auto const value = static_cast<int16_t>(16384 * std::sin(2 * M_PI * 441 * i / 44100.0));
		put16(wav, static_cast<uint16_t>(value));
	}
	return wav;
}
/// Writes a file to the card, through the firmware's own file system.
void writeToCard(char const* path, std::vector<uint8_t> const& bytes) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, bytes.data(), bytes.size(), &written));
	CHECK_EQUAL(bytes.size(), written);
	CHECK_EQUAL(FR_OK, f_close(&file));
}
/// The card mounted, with the tests' sine on it.
void putTheSineOnTheCard(uint32_t frames) {
	CHECK(StorageManager::initSD() == Error::NONE);
	FRESULT const made = f_mkdir("SAMPLES");
	CHECK(made == FR_OK || made == FR_EXIST);
	FRESULT const folder = f_mkdir(kSineFolder);
	CHECK(folder == FR_OK || folder == FR_EXIST);
	writeToCard(kSinePath, sineWav(frames));
}

/// The booted song set aside while the test's own instruments render, and put back after (output_meters_song_tests).
struct BootedSongAside {
	Song* booted;
	BootedSongAside() : booted((bootOnce(), currentSong)) { AudioEngine::audioRoutineLocked = true; }
	~BootedSongAside() {
		currentSong = booted;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
	}
};

/// The instrument tests' kit (instruments.h), its sound drum playing the card's sine.
struct KitPlayingTheSine {
	BootedSongAside aside;
	Instruments world;
	MultisampleRange* range = nullptr;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb{};
	bool sounding = false;

	KitPlayingTheSine() {
		AudioEngine::audioRoutineLocked = false;
		range = static_cast<MultisampleRange*>(world.drum->sources[0].getOrCreateFirstRange());
		CHECK(range != nullptr);
		range->sampleHolder.filePath.set(kSinePath);
		// As loading a song does, once its instruments are read (Song::loadAllSamples()).
		currentSong->loadAllSamples(true);
	}
	~KitPlayingTheSine() {
		if (sounding) {
			release();
			for (int block = 0; block < 200; block++) {
				render();
			}
		}
	}
	[[nodiscard]] Sample* sample() const { return static_cast<Sample*>(range->sampleHolder.audioFile); }
	ModelStackWithNoteRow* rowStack() {
		return setupModelStackWithSong(memory.data(), currentSong)
		    ->addTimelineCounter(world.kit_clip)
		    ->addNoteRow(0, world.row);
	}
	void strike() {
		world.kit->beginAuditioningforDrum(rowStack(), world.drum, 100, mpe.data());
		sounding = true;
	}
	void release() {
		world.kit->endAuditioningForDrum(rowStack(), world.drum);
		sounding = false;
	}
	void render() {
		mix.fill({});
		reverb.fill(0);
		currentSong->renderAudio(mix, reverb.data(), 0);
	}
	/// The loudest sample of `blocks` blocks rendered from now.
	int32_t peakOver(int blocks) {
		int32_t peak = 0;
		for (int block = 0; block < blocks; block++) {
			render();
			for (auto const& frame : mix) {
				peak = std::max({peak, std::abs(frame.l), std::abs(frame.r)});
			}
		}
		return peak;
	}
};
} // namespace

TEST_GROUP(SamplesInTheFirmwaresMemory){};

// A kit's drum plays a sample from the card: loading it reads its header and gives it the clusters it plays from, in
// the stealable memory, and a strike renders it. Its first clusters are read at once here; reading the rest while it
// plays is the card's streaming, not the memory's.
TEST(SamplesInTheFirmwaresMemory, AKitsDrumPlaysASampleFromTheCard) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	putTheSineOnTheCard(22050);
	KitPlayingTheSine kit;
	Sample* const sample = kit.sample();
	CHECK(sample != nullptr);
	CHECK_EQUAL(22050, sample->lengthInSamples);
	GeneralMemoryAllocator& memory = GeneralMemoryAllocator::get();
	CHECK_EQUAL(MEMORY_REGION_STEALABLE, memory.getRegion(sample));
	// The clusters the drum starts from, read now.
	Error error = Error::NONE;
	int32_t const first = sample->getFirstClusterIndexWithAudioData();
	Cluster* const cluster =
	    sample->clusters.getElement(first)->getCluster(sample, first, CLUSTER_LOAD_IMMEDIATELY, 0, &error);
	CHECK(cluster != nullptr);
	CHECK(cluster->loaded);
	CHECK_EQUAL(MEMORY_REGION_STEALABLE, memory.getRegion(cluster));
	kit.strike();
	CHECK(kit.peakOver(20) > 1 << 20);
	kit.release();
	kit.peakOver(200);
	audioFileManager.removeReasonFromCluster(*cluster, "test");
}
