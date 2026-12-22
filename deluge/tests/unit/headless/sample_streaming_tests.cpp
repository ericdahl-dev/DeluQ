// A sample longer than what the firmware keeps loaded up front plays to its end, its clusters streamed from the card as
// it plays: the firmware queues each next one, the card reader reads it on its thread (card_reader.h) and the firmware
// finishes it off between renders (loadAnyEnqueuedClusters(), as its scheduler's "load clusters" task does). The tests
// write their own samples to the card (a sine, made here), so they need it (HEADLESS_CARD). Their kit renders while the
// booted song is set aside, as sample_memory_tests.cpp's does.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "instruments.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "processing/engines/audio_engine.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include "storage/multi_range/multisample_range.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

extern "C" {
#include "ff.h"
}

namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace {
constexpr char const* kFolder = "SAMPLES/DELUQTST";
constexpr char const* kLongPath = "SAMPLES/DELUQTST/LONG.WAV";
constexpr uint32_t kRate = 44100;
constexpr size_t kBlock = 128; ///< Frames a render makes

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
	put32(wav, kRate);
	put32(wav, kRate * 2);
	put16(wav, 2);
	put16(wav, 16);
	tag("data");
	put32(wav, frames * 2);
	for (uint32_t i = 0; i < frames; i++) {
		auto const value = static_cast<int16_t>(16384 * std::sin(2 * M_PI * 441 * i / double(kRate)));
		put16(wav, static_cast<uint16_t>(value));
	}
	return wav;
}
/// The card mounted, with a sine `frames` long at `path`, written through the firmware's own file system.
void putASineOnTheCard(char const* path, uint32_t frames) {
	CHECK(StorageManager::initSD() == Error::NONE);
	FRESULT const made = f_mkdir("SAMPLES");
	CHECK(made == FR_OK || made == FR_EXIST);
	FRESULT const folder = f_mkdir(kFolder);
	CHECK(folder == FR_OK || folder == FR_EXIST);
	std::vector<uint8_t> const bytes = sineWav(frames);
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, bytes.data(), bytes.size(), &written));
	CHECK_EQUAL(bytes.size(), written);
	CHECK_EQUAL(FR_OK, f_close(&file));
}

/// The booted song set aside while the test's kit renders, and put back after (output_meters_song_tests).
struct BootedSongAside {
	Song* booted;
	BootedSongAside() : booted((bootOnce(), currentSong)) { AudioEngine::audioRoutineLocked = true; }
	~BootedSongAside() {
		currentSong = booted;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
	}
};

/// The instrument tests' kit (instruments.h), its sound drum playing a sample from the card, rendered a block at a
/// time with the firmware's cluster loading between blocks, for as long as a block lasts, as in real time.
struct KitPlayingFromTheCard {
	BootedSongAside aside;
	Instruments world;
	MultisampleRange* range = nullptr;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, kBlock> mix{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 2 * kBlock> reverb{};
	bool sounding = false;
	int32_t last = 0;      ///< The left channel's last sample rendered
	int signChanges = 0;   ///< Times the left channel has crossed zero, counted by renders

	explicit KitPlayingFromTheCard(char const* path) {
		AudioEngine::audioRoutineLocked = false;
		range = static_cast<MultisampleRange*>(world.drum->sources[0].getOrCreateFirstRange());
		CHECK(range != nullptr);
		range->sampleHolder.filePath.set(path);
		currentSong->loadAllSamples(true); // As loading a song does, once its instruments are read
	}
	~KitPlayingFromTheCard() {
		if (sounding) {
			release();
		}
		for (int block = 0; block < 400; block++) {
			renderAndLoad();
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
	/// One block rendered, then the clusters loaded for as long as it lasts. Its loudest sample.
	int32_t renderAndLoad() {
		mix.fill({});
		reverb.fill(0);
		currentSong->renderAudio(mix, reverb.data(), 0);
		auto const until = std::chrono::steady_clock::now() + std::chrono::microseconds(1'000'000 * kBlock / kRate);
		do {
			audioFileManager.loadAnyEnqueuedClusters();
		} while (std::chrono::steady_clock::now() < until);
		int32_t peak = 0;
		for (auto const& frame : mix) {
			peak = std::max({peak, std::abs(frame.l), std::abs(frame.r)});
			signChanges += (frame.l < 0) != (last < 0) ? 1 : 0;
			last = frame.l;
		}
		return peak;
	}
};

/// How many of the sample's clusters are loaded.
int loadedClusters(Sample& sample) {
	int loaded = 0;
	for (int i = 0; i < sample.clusters.getNumElements(); i++) {
		Cluster const* cluster = sample.clusters.getElement(i)->cluster;
		loaded += cluster != nullptr && cluster->loaded ? 1 : 0;
	}
	return loaded;
}
} // namespace

TEST_GROUP(SampleStreaming){};

// A 3 s sine, many times what's loaded up front, plays to its end: every tenth of a second of it sounds, as the sine it
// is (441 Hz: 88 zero crossings a tenth of a second), though only its first clusters were loaded when it was struck,
// and it's silent once it has ended.
TEST(SampleStreaming, ALongSamplePlaysToItsEndStreamedFromTheCard) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	constexpr uint32_t kFrames = 3 * kRate;
	putASineOnTheCard(kLongPath, kFrames);
	KitPlayingFromTheCard kit(kLongPath);
	Sample* const sample = kit.sample();
	CHECK(sample != nullptr);
	CHECK_EQUAL(kFrames, sample->lengthInSamples);
	int const clusters = sample->clusters.getNumElements();
	int const loadedAtFirst = loadedClusters(*sample);
	std::cerr << "\nSampleStreaming: cluster size " << Cluster::size << ", " << clusters << " clusters, " << loadedAtFirst
	          << " loaded at first\n";
	CHECK(clusters >= 8);
	CHECK(loadedAtFirst < clusters / 2);

	kit.strike();
	constexpr size_t kWindow = kRate / 10 / kBlock; // Blocks in a tenth of a second
	constexpr size_t kSounding = kFrames / kBlock / kWindow - 1; // Whole windows before its end
	for (size_t window = 0; window < kSounding; window++) {
		int32_t peak = 0;
		int const changesBefore = kit.signChanges;
		for (size_t block = 0; block < kWindow; block++) {
			peak = std::max(peak, kit.renderAndLoad());
		}
		int const crossings = kit.signChanges - changesBefore;
		std::string const at = " at " + std::to_string(window / 10.0) + " s";
		if (peak <= 1 << 20) {
			FAIL(("silent" + at).c_str());
		}
		// A window is 34 blocks, a little under a tenth of a second: 86 or 87 crossings.
		if (crossings < 84 || crossings > 90) {
			FAIL((std::to_string(crossings) + " zero crossings, not a 441 Hz sine's," + at).c_str());
		}
	}
	// Past its end (and the last window it ends in), nothing.
	for (size_t block = 0; block < 2 * kWindow; block++) {
		kit.renderAndLoad();
	}
	int32_t after = 0;
	for (size_t block = 0; block < kWindow; block++) {
		after = std::max(after, kit.renderAndLoad());
	}
	CHECK(after < 1 << 12);
}
