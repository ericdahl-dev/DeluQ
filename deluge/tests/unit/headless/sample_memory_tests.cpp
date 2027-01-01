// Samples, delay and reverb on the firmware's own allocator (host_memory.cpp): a kit's drum plays a sample from the
// card, which the firmware loads into its stealable memory and plays from; and that memory is stolen back under
// pressure, as on the Deluge. The tests write their own samples to the card (a sine, made here), so they need it
// (HEADLESS_CARD). Their instruments render while the booted song is set aside, as output_meters_song_tests.cpp's do.
#include "CppUTest/TestHarness.h"
#include "allocator_blocks.h"
#include "dsp/dx/engine.h"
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
#include <new>
#include <span>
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
/// A render as the audio routine makes it: the count of voices started reset first, which routine_() does, or the
/// starts add up from test to test and, past the firmware's limit, no voice starts.
void renderAsTheRoutineDoes(std::span<StereoSample> mix, int32_t* reverb) {
	AudioEngine::voices_started_this_render = 0;
	AudioEngine::voiceStartTimeThisRender = 0;
	currentSong->renderAudio(mix, reverb, 0);
}
} // namespace

namespace {
constexpr char const* kSineFolder = "SAMPLES/DELUQTST";
constexpr char const* kSinePath = "SAMPLES/DELUQTST/SINE.WAV";          // half a second
constexpr char const* kLongSinePath = "SAMPLES/DELUQTST/LONGSINE.WAV"; // five seconds

void put16(std::vector<uint8_t>& out, uint32_t value) {
	out.push_back(value & 0xFF);
	out.push_back((value >> 8) & 0xFF);
}
void put32(std::vector<uint8_t>& out, uint32_t value) {
	put16(out, value & 0xFFFF);
	put16(out, value >> 16);
}
/// The tests' sine's sample `frame`: 441 Hz at half scale, 44.1 kHz.
int16_t sineSample(uint32_t frame) {
	return static_cast<int16_t>(16384 * std::sin(2 * M_PI * 441 * frame / 44100.0));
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
		auto const value = sineSample(i);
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
/// The card mounted, with a sine of the tests' on it. A path is given one length only: the firmware keeps the files it
/// has read.
void putTheSineOnTheCard(char const* path, uint32_t frames) {
	CHECK(StorageManager::initSD() == Error::NONE);
	FRESULT const made = f_mkdir("SAMPLES");
	CHECK(made == FR_OK || made == FR_EXIST);
	FRESULT const folder = f_mkdir(kSineFolder);
	CHECK(folder == FR_OK || folder == FR_EXIST);
	writeToCard(path, sineWav(frames));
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

	explicit KitPlayingTheSine(char const* path) {
		AudioEngine::audioRoutineLocked = false;
		range = static_cast<MultisampleRange*>(world.drum->sources[0].getOrCreateFirstRange());
		CHECK(range != nullptr);
		range->sampleHolder.filePath.set(path);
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
		renderAsTheRoutineDoes(mix, reverb.data());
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
	putTheSineOnTheCard(kSinePath, 22050);
	KitPlayingTheSine kit(kSinePath);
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

namespace {
/// The instrument tests' synth (instruments.h), its oscillators sines (the blank synth's supersaw renders only on ARM),
/// with its delay's feedback and its reverb send turned up.
struct SynthWithDelayAndReverb {
	BootedSongAside aside;
	Instruments world;
	ModelStackWithThreeMainThings* stack = nullptr;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb{};
	bool sounding = false;

	SynthWithDelayAndReverb() {
		AudioEngine::audioRoutineLocked = false;
		world.synth->sources[0].setOscType(OscType::SINE);
		world.synth->sources[1].setOscType(OscType::SINE);
		PatchedParamSet* patched = world.synth_clip->paramManager.getPatchedParamSet();
		patched->params[params::GLOBAL_DELAY_FEEDBACK].setCurrentValueBasicForSetup(0x40000000);
		patched->params[params::GLOBAL_REVERB_AMOUNT].setCurrentValueBasicForSetup(0x7FFFFFFF);
		// As a preset's loading does once its parameters are read.
		world.synth->patcher.performInitialPatching(*world.synth, world.synth_clip->paramManager);
		stack = setupModelStackWithSong(memory.data(), currentSong)
		            ->addTimelineCounter(world.synth_clip)
		            ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
	}
	~SynthWithDelayAndReverb() {
		if (sounding) {
			release();
		}
		for (int block = 0; block < 200; block++) {
			render();
		}
	}
	void play() {
		world.synth->sendNote(stack, true, 60, mpe.data(), 0, 100, 0, 0, 0);
		sounding = true;
	}
	void release() {
		world.synth->sendNote(stack, false, 60, mpe.data(), 0, 64, 0, 0, 0);
		sounding = false;
	}
	void render() {
		mix.fill({});
		reverb.fill(0);
		renderAsTheRoutineDoes(mix, reverb.data());
	}
	struct Peaks {
		int32_t mix = 0;
		int32_t reverb = 0;
	};
	/// The loudest of `blocks` blocks rendered from now, in the mix and in what it sends the reverb.
	Peaks peaksOver(int blocks) {
		Peaks peaks;
		for (int block = 0; block < blocks; block++) {
			render();
			for (auto const& frame : mix) {
				peaks.mix = std::max({peaks.mix, std::abs(frame.l), std::abs(frame.r)});
			}
			for (int32_t const sent : reverb) {
				peaks.reverb = std::max(peaks.reverb, std::abs(sent));
			}
		}
		return peaks;
	}
};
} // namespace

// A synth with its delay and reverb on plays: the delay's buffer comes from the firmware's allocator once it plays
// (DelayBuffer::init(), allocLowSpeed()), and what it sends the reverb is there. Its echo rings after the note has
// ended. The delay is synced to the song's tempo, which in these tests is slow: the echo comes about a second later.
TEST(SamplesInTheFirmwaresMemory, ASynthWithItsDelayAndReverbOnPlaysAndItsEchoRings) {
	SynthWithDelayAndReverb synth;
	synth.play();
	auto const playing = synth.peaksOver(40);
	CHECK(playing.mix > 1 << 20);
	CHECK(synth.world.synth->delay.isActive());
	CHECK(playing.reverb > 0);
	synth.release();
	synth.peaksOver(40); // The note's own release
	CHECK_EQUAL(0, synth.world.synth->numActiveVoices());
	CHECK(synth.peaksOver(600).mix > 1 << 20); // 1.7 s
}

// A delay that all but stands still, as cables can make it: what its speed is divided into is then infinite, and as an integer
// the largest there is, as ARM converts it. An x86 made it 0 (engine patch 0167).
TEST(SamplesInTheFirmwaresMemory, ADelaySlowedToAStandstillIsSetUpAsOnARM) {
	SynthWithDelayAndReverb synth; // The firmware's memory, for the buffer
	DelayBuffer buffer;
	CHECK(buffer.init(1 << 24) == Error::NONE);
	buffer.setupForRender(1);
	CHECK_TRUE(buffer.resampling());
	CHECK_EQUAL(0xFFFFFFFFu, buffer.resample_config_->divideByRate);
	CHECK_EQUAL(0xFFFFFFFFu, buffer.resample_config_->writeSizeAdjustment);
	buffer.discard();
}

// A synth's oscillator turned to the DX7 gets its patch: the DX7 engine comes from the firmware's fastest memory once a
// sound needs it (dsp/dx/engine.cpp, allocMaxSpeed()). It is played in wavetable_dx7_tests.cpp.
TEST(SamplesInTheFirmwaresMemory, ASynthsOscillatorTurnedToTheDx7GetsItsPatch) {
	SynthWithDelayAndReverb synth;
	synth.world.synth->sources[0].setOscType(OscType::DX7);
	CHECK(synth.world.synth->sources[0].dxPatch != nullptr);
	CHECK(dxEngine != nullptr);
	CHECK_EQUAL(MEMORY_REGION_INTERNAL, GeneralMemoryAllocator::get().getRegion(dxEngine));
	synth.world.synth->sources[0].setOscType(OscType::SINE);
}

// Under memory pressure the allocator steals back a sample's cluster that nothing plays from any more (one the
// stealable queues hold), as the Deluge does once its SDRAM is full: with every block it would give out taken, a block of
// a cluster's size comes from the cluster's memory. The cluster is read from the card again when it's asked for, and the
// drum still plays.
TEST(SamplesInTheFirmwaresMemory, UnderPressureACachedClusterIsStolenAndTheDrumStillPlays) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	putTheSineOnTheCard(kLongSinePath, 220500); // Many clusters, whatever the card's cluster size
	KitPlayingTheSine kit(kLongSinePath);
	Sample* const sample = kit.sample();
	CHECK(sample != nullptr);
	// Its last cluster: the drum holds its first two, to start from.
	int32_t const index = sample->getFirstClusterIndexWithNoAudioData() - 1;
	CHECK(index > sample->getFirstClusterIndexWithAudioData() + 1);
	SampleCluster* const holder = sample->clusters.getElement(index);
	Error error = Error::NONE;
	Cluster* const cached = holder->getCluster(sample, index, CLUSTER_LOAD_IMMEDIATELY, 0, &error);
	CHECK(cached != nullptr);
	CHECK(cached->loaded);

	// Memory filled: blocks of 1 MiB while they fit, then smaller ones, down to a cluster's size exactly (so no gap a
	// cluster fits is left, whatever earlier tests left the memory like).
	GeneralMemoryAllocator& memory = GeneralMemoryAllocator::get();
	Blocks blocks;
	for (uint32_t size = 1 << 20;;) {
		void* const block = memory.allocLowSpeed(size);
		if (block == nullptr) {
			if (size == Cluster::allocationSize()) {
				break;
			}
			size = std::max<uint32_t>(size / 2, Cluster::allocationSize());
			continue;
		}
		blocks.push_back(block);
	}
	CHECK(blocks.size() > 40); // The stealable region is 60 MiB
	CHECK(holder->cluster == cached);
	// Nothing plays from the cluster now: it stays loaded, queued as memory that may be stolen. Blocks of its size are
	// then taken from what the queues hold, until it is.
	audioFileManager.removeReasonFromCluster(*cached, "test");
	CHECK(holder->cluster == cached);
	for (int i = 0; holder->cluster != nullptr && i < 100000; i++) {
		void* const taken = memory.allocLowSpeed(Cluster::allocationSize());
		CHECK(taken != nullptr);
		CHECK_EQUAL(MEMORY_REGION_STEALABLE, memory.getRegion(taken));
		blocks.push_back(taken);
	}
	CHECK_TEXT(holder->cluster == nullptr, "the cached cluster wasn't stolen");
	blocks.release();

	// Read from the card again when asked for, and the drum plays.
	Cluster* const again = holder->getCluster(sample, index, CLUSTER_LOAD_IMMEDIATELY, 0, &error);
	CHECK(again != nullptr);
	CHECK(again->loaded);
	// What it holds is the sine as written, read from the card again: a few of its samples, away from its ends (whose
	// bytes overhang its neighbors'). Being the last, it holds the file's end, and nothing after.
	uint32_t const held = std::min<uint32_t>(
	    Cluster::size, sample->audioDataStartPosBytes + sample->audioDataLengthBytes - index * Cluster::size);
	CHECK(held >= 16);
	for (uint32_t const at : {held / 4, held / 2, 3 * held / 4}) {
		uint32_t const inFile = index * Cluster::size + at;
		uint32_t const frame = (inFile - sample->audioDataStartPosBytes) / 2;
		uint32_t const byte = sample->audioDataStartPosBytes + frame * 2 - index * Cluster::size;
		int16_t got = 0;
		std::memcpy(&got, &again->data[byte], 2);
		CHECK_EQUAL(sineSample(frame), got);
	}
	audioFileManager.removeReasonFromCluster(*again, "test");
	int32_t const first = sample->getFirstClusterIndexWithAudioData();
	Cluster* const start =
	    sample->clusters.getElement(first)->getCluster(sample, first, CLUSTER_LOAD_IMMEDIATELY, 0, &error);
	CHECK(start != nullptr);
	kit.strike();
	CHECK(kit.peakOver(20) > 1 << 20);
	kit.release();
	kit.peakOver(200);
	audioFileManager.removeReasonFromCluster(*start, "test");
}

// Every form of delete the C++ library has gives the allocator's memory back to it, as plain delete does: the aligned,
// sized-aligned and nothrow forms too (host_memory.cpp). Given back, the same block is handed out again.
TEST(SamplesInTheFirmwaresMemory, EveryFormOfDeleteGivesTheAllocatorsMemoryBack) {
	GeneralMemoryAllocator& memory = GeneralMemoryAllocator::get();
	auto const backToTheAllocator = [&memory](auto&& deleteIt) {
		void* const block = memory.allocLowSpeed(256);
		CHECK(block != nullptr);
		deleteIt(block);
		void* const again = memory.allocLowSpeed(256);
		CHECK(again == block);
		memory.dealloc(again);
	};
	backToTheAllocator([](void* block) { ::operator delete(block, std::align_val_t{16}); });
	backToTheAllocator([](void* block) { ::operator delete(block, std::size_t{256}, std::align_val_t{16}); });
	backToTheAllocator([](void* block) { ::operator delete(block, std::nothrow); });
	backToTheAllocator([](void* block) { ::operator delete(block, std::align_val_t{16}, std::nothrow); });
}
