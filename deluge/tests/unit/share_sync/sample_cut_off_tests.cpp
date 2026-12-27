// Whether a sample was cut off (deluge/hosted/sample_cut_off.h), from its bytes alone: a copy that broke off is told, and no
// whole file is taken for one, however odd the lengths its recorder left. The files are made here.
#include "CppUTest/TestHarness.h"
#include "sample_cut_off.h"
#include "sample_files.h"
#include <algorithm>
#include <string>

using namespace sample_files;

namespace {
int reads = 0;

bool cut(std::string const& file) {
	return hosted::sampleCutOff(file.size(), [&file](uint64_t offset, char* to, size_t size) {
		reads++;
		CHECK(offset + size <= file.size());
		std::copy_n(file.data() + offset, size, to);
		return true;
	});
}
std::string const kSound(20001, 's'); // an odd length
std::string const kLoop(60, 'l');
} // namespace

TEST_GROUP(SampleCutOff) {
	void setup() override { reads = 0; }
};

TEST(SampleCutOff, EveryCutOfAWavIsToldButForItsLastFewBytes) {
	std::string const whole = wav(kFormat + chunk("data", kSound));
	size_t const before = whole.size() - kSound.size() - 1;
	CHECK_FALSE(cut(whole));
	for (size_t size = 0; size < whole.size() - 1 - before - 8; size++) {
		CHECK_TEXT(cut(whole.substr(0, size)), std::to_string(size).c_str());
	}
}

TEST(SampleCutOff, EveryCutOfAnAiffIsToldButForItsLastFewBytes) {
	std::string const whole = aiff(kCommon + aiffChunk("SSND", std::string(8, '\0') + kSound));
	size_t const before = whole.size() - kSound.size() - 1;
	CHECK_FALSE(cut(whole));
	for (size_t size = 0; size < whole.size() - 1 - before - 8; size++) {
		CHECK_TEXT(cut(whole.substr(0, size)), std::to_string(size).c_str());
	}
	CHECK_FALSE(cut(aiff(kCommon + aiffChunk("SSND", std::string(8, '\0') + kSound), "AIFC")));
}

// The sound is all there, and the loop points behind it aren't: the card's good one has them.
TEST(SampleCutOff, ACutInTheChunksBehindTheSoundIsTold) {
	std::string const whole = wav(kFormat + chunk("data", kSound) + chunk("smpl", kLoop));
	CHECK_FALSE(cut(whole));
	CHECK(cut(whole.substr(0, whole.size() - 30)));
}

// A recorder that writes to a pipe, or was switched off, never came back to fill in the lengths.
TEST(SampleCutOff, LengthsNeverFilledInAreWhole) {
	std::string const whole = wav(kFormat + chunk("data", kSound));
	size_t const dataLength = whole.find("data") + 4;
	for (uint32_t const never : {0u, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x7FFFF000u, 0x80000000u, 0xFFFFFFFFu - 36}) {
		std::string both = whole;
		both.replace(4, 4, le32(never)).replace(dataLength, 4, le32(never));
		CHECK_FALSE(cut(both));
		std::string dataOnly = whole;
		dataOnly.replace(dataLength, 4, le32(never));
		CHECK_FALSE(cut(dataOnly));
		std::string riffOnly = whole;
		riffOnly.replace(4, 4, le32(never));
		CHECK_FALSE(cut(riffOnly));
	}
	std::string const mac = aiff(kCommon + aiffChunk("SSND", std::string(8, '\0') + kSound));
	for (uint32_t const never : {0u, 0xFFFFFFFFu}) {
		std::string both = mac;
		both.replace(4, 4, be32(never)).replace(mac.find("SSND") + 4, 4, be32(never));
		CHECK_FALSE(cut(both));
	}
}

// Lengths that count the header too, or eight bytes too many; and one of the two right, which says the file is whole.
TEST(SampleCutOff, LengthsSlightlyOffAreWhole) {
	std::string const whole = wav(kFormat + chunk("data", kSound + "s")); // even, no padding
	size_t const dataLength = whole.find("data") + 4;
	auto const with = [&](uint32_t riff, uint32_t data) {
		return std::string(whole).replace(4, 4, le32(riff)).replace(dataLength, 4, le32(data));
	};
	uint32_t const size = whole.size();
	uint32_t const sound = kSound.size() + 1;
	CHECK_FALSE(cut(with(size, sound)));
	CHECK_FALSE(cut(with(size, size)));
	CHECK_FALSE(cut(with(size + 8, size)));
	CHECK_FALSE(cut(with(size + 36, sound + 36)));
	CHECK_FALSE(cut(with(size - 8, sound * 2)));
	CHECK_FALSE(cut(with(size * 2, sound)));
	CHECK_FALSE(cut(with(size - 100, sound - 100)));
}

TEST(SampleCutOff, AnOddLengthNeedsNoPaddingByte) {
	std::string const padded = wav(kFormat + chunk("data", kSound));
	CHECK_FALSE(cut(padded.substr(0, padded.size() - 1))); // and the RIFF length counts it
	std::string const bare = kFormat + "data" + le32(kSound.size()) + kSound;
	CHECK_FALSE(cut(wav(bare)));
	CHECK_FALSE(cut(wav(bare + chunk("smpl", kLoop)))); // the next chunk where the padding should be
	CHECK_FALSE(cut(wav("LIST" + le32(5) + "INFOx" + bare))); // and one before the sound
}

TEST(SampleCutOff, MoreChunksAndWhatFollowsTheEndAreNoMatter) {
	std::string const more = chunk("bext", std::string(602, '\0')) + chunk("JUNK", std::string(4096, '\0'));
	std::string const whole = wav(more + kFormat + chunk("fact", "1234") + chunk("data", kSound) + chunk("LIST", "INFOISFT")
	                              + chunk("id3 ", std::string(3000, 'i')));
	CHECK_FALSE(cut(whole));
	CHECK(cut(whole.substr(0, 15000)));
	CHECK(cut(whole.substr(0, 3000))); // in front of the sound
	CHECK_FALSE(cut(whole + std::string(5000, '\0')));
	CHECK_FALSE(cut(whole + "TAG and what else a tagger writes"));
}

// The engine, or nobody, says what these are.
TEST(SampleCutOff, WhatIsNoneOfTheseIsNotToldAsCut) {
	CHECK_FALSE(cut("not a sample"));
	CHECK_FALSE(cut("no"));
	CHECK_FALSE(cut(std::string(100000, 'k')));
	CHECK_FALSE(cut(std::string(5000, '\0')));
	CHECK_FALSE(cut("RIFF" + le32(100000) + "AVI LIST"));
	CHECK_FALSE(cut("RF64" + le32(0xFFFFFFFF) + "WAVEds64" + le32(28) + std::string(28, '\0')));
	CHECK_FALSE(hosted::sampleCutOff(100, [](uint64_t, char*, size_t) { return false; })); // it can't be read
}

// A few bytes a chunk, however long the sample; and a file of thousands of chunks isn't walked to its end.
TEST(SampleCutOff, ALongSampleTakesAFewShortReads) {
	CHECK_FALSE(cut(wav(kFormat + chunk("data", std::string(8 << 20, 's')))));
	CHECK(reads <= 4);
	reads = 0;
	std::string many;
	for (int i = 0; i < 5000; i++) {
		many += chunk("junk", "");
	}
	CHECK_FALSE(cut(wav(many)));
	CHECK(reads <= 200);
}
