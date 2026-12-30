// Samples of one name in memory at once, as when a recording is deleted in the browser and another gets its name, a few times
// over: each is found, and goes from the list with its memory (engine patch 0122).
#include "sampled_song.h"
#include "model/sample/sample.h"
#include "storage/audio/audio_file_manager.h"
#include <algorithm>
#include <vector>

using namespace sampled_song;

TEST_GROUP(SamplesOfOneName){};

// Every one of up to seven, among neighbors of other names, whichever goes first.
TEST(SamplesOfOneName, EachIsFoundAndGoesWithItsMemory) {
	bootOnce();
	auto& files = audioFileManager.audioFiles;
	int const before = files.getNumElements();
	for (int many = 1; many <= 7; many++) {
		for (int first = 0; first < many; first++) {
			std::vector<Sample*> samples;
			for (int i = 0; i < many + 2; i++) {
				void* const memory = GeneralMemoryAllocator::get().allocStealable<Sample>();
				CHECK(memory != nullptr);
				auto* const sample = new (memory) Sample;
				sample->addReason();
				CHECK(sample->initialize(1) == Error::NONE);
				sample->filePath.set(i == many ? "SAMPLES/A.WAV" : i > many ? "SAMPLES/C.WAV" : "SAMPLES/B.WAV");
				CHECK(files.insertElement(sample) == Error::NONE);
				samples.push_back(sample);
			}
			std::rotate(samples.begin(), samples.begin() + first, samples.end());
			for (Sample* const sample : samples) {
				int const at = files.searchForExactObject(sample);
				CHECK_COMPARE(at, >=, 0);
				POINTERS_EQUAL(sample, files.getElement(at));
				sample->removeReason("TEST");
				audioFileManager.deleteUnusedAudioFileFromMemoryIndexUnknown(*sample);
			}
			CHECK_EQUAL(before, files.getNumElements());
		}
	}
}

// Their memory is taken for something else: none stays in the list, which the next save goes through (it froze then, E339).
TEST(SamplesOfOneName, NoneStaysInTheListWithoutItsMemory) {
	bootOnce();
	auto& files = audioFileManager.audioFiles;
	std::vector<void*> samples;
	for (int i = 0; i < 5; i++) {
		void* const memory = GeneralMemoryAllocator::get().allocStealable<Sample>();
		CHECK(memory != nullptr);
		auto* const sample = new (memory) Sample;
		sample->addReason();
		CHECK(sample->initialize(1) == Error::NONE);
		sample->filePath.set("SAMPLES/B.WAV");
		CHECK(files.insertElement(sample) == Error::NONE);
		sample->removeReason("TEST");
		samples.push_back(sample);
	}
	Blocks taken;
	takeAllMemory(taken);
	int gone = 0;
	for (void* const sample : samples) {
		auto const at = reinterpret_cast<uintptr_t>(sample);
		bool const isTaken = std::any_of(taken.begin(), taken.end(), [&](void* block) {
			auto const from = reinterpret_cast<uintptr_t>(block);
			return at >= from && at < from + GeneralMemoryAllocator::get().getAllocatedSize(block);
		});
		gone += isTaken ? 1 : 0;
		for (int i = 0; isTaken && i < files.getNumElements(); i++) {
			CHECK(files.getElement(i) != sample);
		}
	}
	CHECK_COMPARE(gone, >, 2); // or this shows nothing
}
