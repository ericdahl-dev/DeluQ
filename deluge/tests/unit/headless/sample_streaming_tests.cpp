// A sample longer than what the firmware keeps loaded up front plays to its end, its clusters streamed from the card as
// it plays: the firmware queues each next one, the card reader reads it on its thread (card_reader.h) and the firmware
// finishes it off between renders (loadAnyEnqueuedClusters(), as its scheduler's "load clusters" task does). The tests
// write their own samples to the card (a sine, made here), so they need it (HEADLESS_CARD). Their kit renders while the
// booted song is set aside, as sample_memory_tests.cpp's does.
#include "CppUTest/TestHarness.h"
#include "allocator_blocks.h"
#include "boot_once.h"
#include "memory/general_memory_allocator.h"
#include "host_card.h"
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
// audio_engine.cpp's own, which its header doesn't declare: the voices started this render, which routine_() resets.
extern volatile int voices_started_this_render;
extern float voiceStartTimeThisRender;
} // namespace AudioEngine

namespace {
constexpr char const* kFolder = "SAMPLES/DELUQTST";
constexpr char const* kLongPath = "SAMPLES/DELUQTST/LONG.WAV";
constexpr char const* kPressedPath = "SAMPLES/DELUQTST/PRESSED.WAV"; ///< Its own file: what one test cached is its own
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
/// time with the firmware's cluster loading between blocks. On the board (a sound card named, HEADLESS_AUDIO) for as long
/// as a block lasts, as in real time: whether the card keeps up is the board's to say. Elsewhere until what the firmware
/// has asked of the card is read, however long a busy machine holds off the thread that reads it: what is tested there is
/// that the firmware asks for each cluster before it needs it, and plays what it gets.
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
	bool const realTime = std::getenv("HEADLESS_AUDIO") != nullptr;
	bool readsStuck = false; ///< Reads asked of the card were still not done after 10 s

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
		// As the audio routine does before each render: otherwise the voices started add up from test to test, and
		// past the firmware's limit no voice starts.
		AudioEngine::voices_started_this_render = 0;
		AudioEngine::voiceStartTimeThisRender = 0;
		currentSong->renderAudio(mix, reverb.data(), 0);
		auto const start = std::chrono::steady_clock::now();
		auto const passed = [start] { return std::chrono::steady_clock::now() - start; };
		do {
			audioFileManager.loadAnyEnqueuedClusters();
			if (!realTime && passed() > std::chrono::seconds(10)) {
				readsStuck = true; // never going to end: play on without them, and fail
			}
		} while (realTime ? passed() < std::chrono::microseconds(1'000'000 * kBlock / kRate)
		                  : !readsStuck && audioFileManager.hasClusterLoadsPending());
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

constexpr size_t kWindow = kRate / 10 / kBlock; ///< Blocks in (a little under) a tenth of a second

/// The kit, struck, plays a sine `frames` long to its end: every tenth of a second sounds as the sine it is (441 Hz:
/// a window of 34 blocks has 86 or 87 zero crossings), then nothing. `between`, if given, runs after each window.
template <typename Between = void (*)(size_t)>
void playsTheSineToItsEnd(KitPlayingFromTheCard& kit, uint32_t frames, Between between = [](size_t) {}) {
	size_t const sounding = frames / kBlock / kWindow - 1; // Whole windows before its end
	for (size_t window = 0; window < sounding; window++) {
		int32_t peak = 0;
		int const changesBefore = kit.signChanges;
		for (size_t block = 0; block < kWindow; block++) {
			peak = std::max(peak, kit.renderAndLoad());
		}
		int const crossings = kit.signChanges - changesBefore;
		std::string const at = " at " + std::to_string(window / 10.0) + " s";
		if (kit.readsStuck) {
			FAIL(("the card's reads never ended," + at).c_str());
		}
		if (peak <= 1 << 20) {
			FAIL(("silent" + at).c_str());
		}
		if (crossings < 84 || crossings > 90) {
			FAIL((std::to_string(crossings) + " zero crossings, not a 441 Hz sine's," + at).c_str());
		}
		between(window);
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
	playsTheSineToItsEnd(kit, kFrames);
}

// Each of those reads is timed, if that is asked for (DELUQ_CARD_READS): a cluster a read.
TEST(SampleStreaming, ItsReadsOfTheCardAreTimedIfAskedFor) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	constexpr uint32_t kFrames = 3 * kRate;
	constexpr char const* kTimedPath = "SAMPLES/DELUQTST/TIMED.WAV"; // its own file, so that none of it is loaded
	putASineOnTheCard(kTimedPath, kFrames);
	KitPlayingFromTheCard kit(kTimedPath);
	int const loadedAtFirst = loadedClusters(*kit.sample());
	kit.strike();
	CHECK_FALSE(host_card::takeReadTimes().has_value());
	host_card::timeReads(true);
	playsTheSineToItsEnd(kit, kFrames);
	auto const reads = host_card::takeReadTimes();
	host_card::timeReads(false);
	CHECK(reads.has_value());
	CHECK(reads->count >= uint32_t(loadedClusters(*kit.sample()) - loadedAtFirst));
	CHECK(reads->count > 0);
	CHECK(reads->longestUs > 0);
	CHECK(reads->totalUs >= reads->longestUs);
}

// Under memory pressure, as once the Deluge's SDRAM is full, the allocator steals back the clusters a sample has
// played and nothing holds: played again, the sample's clusters are read from the card again as it plays, and it
// plays to its end as before, with more stolen while it plays.
TEST(SampleStreaming, UnderPressureItsStolenClustersAreReadAgainAsItPlays) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	constexpr uint32_t kFrames = 3 * kRate;
	putASineOnTheCard(kPressedPath, kFrames);
	KitPlayingFromTheCard kit(kPressedPath);
	Sample* const sample = kit.sample();
	CHECK(sample != nullptr);
	kit.strike();
	playsTheSineToItsEnd(kit, kFrames);
	kit.release();
	int const cached = loadedClusters(*sample);

	// Memory asked for, a little at a time, until most of what it played is stolen back.
	GeneralMemoryAllocator& memory = GeneralMemoryAllocator::get();
	constexpr uint32_t kBlockBytes = 16 << 10;
	Blocks blocks;
	auto const press = [&memory, &blocks] {
		void* const block = memory.allocLowSpeed(kBlockBytes);
		if (block != nullptr) {
			blocks.push_back(block);
		}
		return block != nullptr;
	};
	while (loadedClusters(*sample) > cached / 4 && blocks.size() < 8000 && press()) {
	}
	int const left = loadedClusters(*sample);
	std::cerr << "\nSampleStreaming: " << cached << " clusters cached after playing, " << left << " left after "
	          << blocks.size() * 16 << " KiB asked for\n";
	// At least half: the kit's sample holder keeps its first clusters (for an instant start), which on a card of 32 KiB
	// clusters, nine for the sine, can be three or four of them.
	CHECK(left <= cached / 2);
	// Room for a few clusters given back, as a Deluge nearly full has: on a card of 32 KiB clusters the presses above
	// take every byte the allocator has, and with none a stolen cluster can't be read again, there or on a Deluge.
	for (uint32_t room = 0; room < 8 * Cluster::allocationSize() && !blocks.empty(); room += kBlockBytes) {
		memory.dealloc(blocks.back());
		blocks.pop_back();
	}

	kit.strike();
	playsTheSineToItsEnd(kit, kFrames, [&press](size_t window) {
		if (window % 5 == 0) {
			press(); // And more, while it plays
		}
	});
	kit.release();
}
