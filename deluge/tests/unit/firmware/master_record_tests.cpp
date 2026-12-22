// The master recorder's WAV files (master_record.h), through an in-memory file system that can fill up: the bytes a
// file holds, checked against literal bytes written out by hand from the WAV format, not computed as the writer does.
#include "CppUTest/TestHarness.h"
#include "master_record.h"
#include <cerrno>
#include <cstring>
#include <map>

namespace {
using namespace master_record;

/// Files kept in memory. capacity: the bytes the "disk" holds over every file; a write past it writes what fits, then
/// fails with ENOSPC, as a full disk does.
class MemoryFiles : public Files {
public:
	std::map<std::string, std::vector<uint8_t>> files;
	std::map<int, std::string> open;
	std::vector<std::string> folders;
	uint64_t capacity = UINT64_MAX;
	int writes = 0;

	uint64_t used() const {
		uint64_t total = 0;
		for (auto const& [name, bytes] : files) {
			total += bytes.size();
		}
		return total;
	}
	int create(std::string const& path) override {
		files[path].clear();
		int fd = nextFd_++;
		open[fd] = path;
		return fd;
	}
	long write(int fd, void const* bytes, size_t count, uint64_t at) override {
		writes++;
		auto& file = files[open.at(fd)];
		uint64_t const end = at + count;
		uint64_t const growth = end > file.size() ? end - file.size() : 0;
		uint64_t const room = capacity > used() ? capacity - used() : 0;
		size_t fits = count;
		if (growth > room) {
			fits = (size_t)(count - (growth - room));
			if (fits == 0) {
				return -ENOSPC;
			}
		}
		if (file.size() < at + fits) {
			file.resize(at + fits);
		}
		std::memcpy(file.data() + at, bytes, fits);
		return (long)fits;
	}
	void close(int fd) override { open.erase(fd); }
	int rename(std::string const& from, std::string const& to) override {
		auto node = files.extract(from);
		if (node.empty()) {
			return -ENOENT;
		}
		node.key() = to;
		files.insert(std::move(node));
		return 0;
	}
	bool exists(std::string const& path) override { return files.contains(path); }
	bool makeFolder(std::string const& path) override {
		folders.push_back(path);
		return true;
	}

private:
	int nextFd_ = 3;
};

// Two frames of the card's 4 channels: left, right, then the loopback pair, which the file leaves out.
constexpr int32_t kTwoFrames[8] = {0x12345678, -0x12345678, 7, 7, //
                                   0x7FFFFFFF, INT32_MIN, 7, 7};

// That file, byte by byte, from the WAV format (RIFF, fmt with PCM 1, 2 channels, 44100 Hz, 264600 bytes a second,
// 6-byte frames, 24 bits; data): 0x123456 is the top 24 bits of 0x12345678, 0xEDCBA9 those of -0x12345678
// (0xEDCBA988), 0x7FFFFF and 0x800000 full scale.
constexpr uint8_t kTwoFramesFile[] = {
    'R',  'I',  'F',  'F',  48,   0,    0,    0,    'W',  'A',  'V',  'E', // RIFF, 36 + 12 bytes
    'f',  'm',  't',  ' ',  16,   0,    0,    0,    1,    0,    2,    0,   // fmt, PCM, stereo
    0x44, 0xAC, 0,    0,    0x98, 0x09, 0x04, 0,    6,    0,    24,   0,   // 44100, 264600, 6, 24
    'd',  'a',  't',  'a',  12,   0,    0,    0,                           // data, 12 bytes
    0x56, 0x34, 0x12, 0xA9, 0xCB, 0xED,                                    // frame 1
    0xFF, 0xFF, 0x7F, 0x00, 0x00, 0x80,                                    // frame 2
};

std::vector<uint8_t> bytesOf(uint8_t const* bytes, size_t count) {
	return {bytes, bytes + count};
}
} // namespace

TEST_GROUP(MasterRecordWav){};

TEST(MasterRecordWav, TwoFramesMakeTheFileTheFormatSays) {
	MemoryFiles disk;
	WavFile wav(disk, {});
	CHECK(wav.create("/rec", "A.WAV"));
	CHECK(wav.write(kTwoFrames, 2, kCardChannels));
	STRCMP_EQUAL("/rec/A.WAV", wav.finish().c_str());
	CHECK(disk.exists("/rec/A.WAV"));
	CHECK(bytesOf(kTwoFramesFile, sizeof(kTwoFramesFile)) == disk.files["/rec/A.WAV"]);
	LONGS_EQUAL(2, wav.frames());
}

namespace {
/// The 32-bit little-endian number at a byte offset.
uint32_t le32(std::vector<uint8_t> const& bytes, size_t at) {
	return bytes[at] | bytes[at + 1] << 8 | bytes[at + 2] << 16 | (uint32_t)bytes[at + 3] << 24;
}
/// count frames of the card's 4 channels, all 0x01020300 (top 24 bits 0x010203).
std::vector<int32_t> cardFrames(size_t count) {
	return std::vector<int32_t>(count * kCardChannels, 0x01020300);
}
} // namespace

TEST(MasterRecordWav, IsAHiddenPartFileUntilFinished) {
	MemoryFiles disk;
	WavFile wav(disk, {});
	CHECK(wav.create("/rec", "A.WAV"));
	CHECK(wav.write(kTwoFrames, 2, kCardChannels));
	CHECK(disk.exists("/rec/.A.WAV.part"));
	CHECK_FALSE(disk.exists("/rec/A.WAV"));
	wav.finish();
	CHECK_FALSE(disk.exists("/rec/.A.WAV.part"));
	CHECK(disk.exists("/rec/A.WAV"));
}

// Every headerEveryFrames the sizes are written again, so a file left by a crash plays up to then.
TEST(MasterRecordWav, RewritesItsSizesAsItGoes) {
	MemoryFiles disk;
	WavFile wav(disk, {.headerEveryFrames = 100});
	CHECK(wav.create("/rec", "A.WAV"));
	auto const frames = cardFrames(150);
	CHECK(wav.write(frames.data(), 50, kCardChannels));
	auto const& part = disk.files["/rec/.A.WAV.part"];
	LONGS_EQUAL(36, le32(part, 4)); // nothing yet: the header from create()
	LONGS_EQUAL(0, le32(part, 40));
	CHECK(wav.write(frames.data(), 60, kCardChannels)); // 110 frames: past 100
	LONGS_EQUAL(36 + 660, le32(part, 4));
	LONGS_EQUAL(660, le32(part, 40));
	CHECK(wav.write(frames.data(), 40, kCardChannels)); // 150: not 100 past the last
	LONGS_EQUAL(660, le32(part, 40));
	LONGS_EQUAL(44 + 900, part.size());
}

// The disk fills part way through a write: the frames that fit whole are kept, the header says so, the file is
// renamed as usual, and the writer says why it stopped.
TEST(MasterRecordWav, DiskFullKeepsWhatFitAndSaysSo) {
	MemoryFiles disk;
	disk.capacity = 44 + 10 * 6 + 4; // ten frames and part of the eleventh
	WavFile wav(disk, {});
	CHECK(wav.create("/rec", "A.WAV"));
	auto const frames = cardFrames(20);
	CHECK_FALSE(wav.write(frames.data(), 20, kCardChannels));
	CHECK(Stop::diskFull == wav.stopped());
	LONGS_EQUAL(10, wav.frames());
	CHECK_FALSE(wav.write(frames.data(), 1, kCardChannels)); // stays stopped
	STRCMP_EQUAL("/rec/A.WAV", wav.finish().c_str());
	auto const& file = disk.files["/rec/A.WAV"];
	LONGS_EQUAL(60, le32(file, 40));
	LONGS_EQUAL(36 + 60, le32(file, 4));
	BYTES_EQUAL(0x01, file[44 + 59]); // the tenth frame's last byte: 0x01020300's top byte, little-endian last
}

TEST(MasterRecordWav, StopsAtItsSizeCap) {
	MemoryFiles disk;
	WavFile wav(disk, {.maxDataBytes = 8 * 6});
	CHECK(wav.create("/rec", "A.WAV"));
	auto const frames = cardFrames(5);
	CHECK(wav.write(frames.data(), 5, kCardChannels));
	CHECK_FALSE(wav.write(frames.data(), 5, kCardChannels)); // 3 of these fit
	CHECK(Stop::sizeCap == wav.stopped());
	LONGS_EQUAL(8, wav.frames());
	wav.finish();
	LONGS_EQUAL(48, le32(disk.files["/rec/A.WAV"], 40));
}

// The real cap: the most whole frames whose RIFF size (36 + data) still fits 32 bits.
TEST(MasterRecordWav, TheFormatsCapIsWholeFramesUnder4GB) {
	CHECK(kMaxWavDataBytes % 6 == 0);
	CHECK(kMaxWavDataBytes + 36 <= 0xFFFFFFFFull);
	CHECK(kMaxWavDataBytes + 6 + 36 > 0xFFFFFFFFull);
}

TEST(MasterRecordWav, ANameFromTheClockAndACounter) {
	setenv("TZ", "UTC", 1);
	tzset();
	STRCMP_EQUAL("DELUQ-20261221-224801.WAV", recordingName(1797893281, 1).c_str()); // 2026-12-21 22:48:01 UTC
	STRCMP_EQUAL("DELUQ-20261221-224801-2.WAV", recordingName(1797893281, 2).c_str());
}
