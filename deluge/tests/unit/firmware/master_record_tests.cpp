// The master recorder's WAV files (master_record.h), through an in-memory file system that can fill up: the bytes a
// file holds, checked against literal bytes written out by hand from the WAV format, not computed as the writer does.
#include "CppUTest/TestHarness.h"
#include "master_record.h"
#include <cerrno>
#include <cstring>
#include <map>
#include <unistd.h>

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

namespace {
/// A period of the card's frames whose left channel counts up from first << 8 and whose right is its negative.
std::vector<int32_t> countingPeriod(int32_t first, size_t frames = 32) {
	std::vector<int32_t> period(frames * kCardChannels, 0);
	for (size_t i = 0; i < frames; i++) {
		period[i * kCardChannels] = (first + (int32_t)i) << 8;
		period[i * kCardChannels + 1] = -((first + (int32_t)i) << 8);
	}
	return period;
}
/// The 24-bit sample at frame, channel of a WAV file's data, sign-extended.
int32_t sample24(std::vector<uint8_t> const& file, size_t frame, unsigned channel) {
	size_t const at = 44 + frame * 6 + channel * 3;
	int32_t const value = file[at] | file[at + 1] << 8 | file[at + 2] << 16;
	return value << 8 >> 8;
}
} // namespace

TEST_GROUP(MasterRecorder){};

// The periods handed on while recording make the file, in order, in the folder (made if missing), named from the
// clock; the line logged says the file and its length.
TEST(MasterRecorder, RecordsThePeriodsBetweenStartAndStop) {
	setenv("TZ", "UTC", 1);
	tzset();
	MemoryFiles disk;
	std::vector<std::string> lines;
	Recorder recorder({.folder = "/share/RECORDINGS",
	                   .files = &disk,
	                   .ringFrames = 1024,
	                   .now = [] { return std::time_t{1797893281}; },
	                   .log = [&](std::string const& line) { lines.push_back(line); },
	                   .pollSeconds = 0.001});
	recorder.period(countingPeriod(1000).data(), 32); // before start: not recorded
	CHECK(recorder.start());
	CHECK(recorder.status().recording);
	for (int p = 0; p < 10; p++) {
		recorder.period(countingPeriod(p * 32).data(), 32);
	}
	Recorder::Result const result = recorder.stop();
	CHECK_FALSE(recorder.status().recording);
	recorder.period(countingPeriod(2000).data(), 32); // after stop: not recorded
	STRCMP_EQUAL("/share/RECORDINGS/DELUQ-20261221-224801.WAV", result.path.c_str());
	LONGS_EQUAL(320, result.frames);
	LONGS_EQUAL(0, result.dropped);
	CHECK(Stop::none == result.stopped);
	CHECK(!disk.folders.empty() && disk.folders.back() == "/share/RECORDINGS");
	auto const& file = disk.files[result.path];
	LONGS_EQUAL(44 + 320 * 6, file.size());
	for (size_t i = 0; i < 320; i++) {
		LONGS_EQUAL((int32_t)i, sample24(file, i, 0));
		LONGS_EQUAL(-(int32_t)i, sample24(file, i, 1));
	}
	LONGS_EQUAL(1, lines.size());
	STRCMP_EQUAL("master record: /share/RECORDINGS/DELUQ-20261221-224801.WAV, 0:00.007 (320 frames), 0 dropped",
	             lines[0].c_str());
}

// A second recording in the same second takes a counter; the hidden .part of one being written counts as taken too.
TEST(MasterRecorder, ANameTakenGetsACounter) {
	setenv("TZ", "UTC", 1);
	tzset();
	MemoryFiles disk;
	disk.files["/r/DELUQ-20261221-224801.WAV"] = {};
	disk.files["/r/.DELUQ-20261221-224801-2.WAV.part"] = {};
	Recorder recorder({.folder = "/r", .files = &disk, .ringFrames = 64, .now = [] { return std::time_t{1797893281}; },
	                   .log = [](std::string const&) {}});
	CHECK(recorder.start());
	STRCMP_EQUAL("/r/DELUQ-20261221-224801-3.WAV", recorder.stop().path.c_str());
}

// The disk fills while recording: the writer finishes the file with what fit, stops by itself and says why, and the
// player's periods go nowhere after.
TEST(MasterRecorder, DiskFullFinishesTheFileAndSaysSo) {
	MemoryFiles disk;
	disk.capacity = 44 + 100 * 6;
	std::vector<std::string> lines;
	Recorder recorder({.folder = "/r", .files = &disk, .ringFrames = 1024,
	                   .log = [&](std::string const& line) { lines.push_back(line); }, .pollSeconds = 0.001});
	CHECK(recorder.start());
	for (int p = 0; p < 10; p++) {
		recorder.period(countingPeriod(p * 32).data(), 32);
	}
	for (int i = 0; i < 2000 && recorder.status().recording; i++) {
		usleep(1000);
	}
	Recorder::Status const status = recorder.status();
	CHECK_FALSE(status.recording);
	CHECK(Stop::diskFull == status.stopped);
	LONGS_EQUAL(100, status.frames);
	Recorder::Result const result = recorder.stop(); // stopped already: what it was
	CHECK(Stop::diskFull == result.stopped);
	LONGS_EQUAL(100, result.frames);
	CHECK(disk.exists(result.path));
	CHECK(result.path.find(".part") == std::string::npos);
	CHECK(!lines.empty() && lines.back().find("disk full") != std::string::npos);
	// A new start clears the error (and fails again here: the disk is still full).
	CHECK_FALSE(recorder.start());
	CHECK(Stop::cantCreate == recorder.status().stopped);
}

TEST(MasterRecorder, TheFolderFromTheEnvironment) {
	setenv("DELUQ_RECORDINGS", "/mnt/rec", 1);
	STRCMP_EQUAL("/mnt/rec", Recorder::folderFromEnvironment().c_str());
	unsetenv("DELUQ_RECORDINGS");
	std::string const home = std::getenv("HOME") != nullptr ? std::getenv("HOME") : "";
	setenv("HOME", "/home/arduino", 1);
	std::string const folder = Recorder::folderFromEnvironment();
	setenv("HOME", home.c_str(), 1);
	STRCMP_EQUAL("/home/arduino/deluq-share/RECORDINGS", folder.c_str());
}

TEST_GROUP(MasterRecordRing){};

// The ring is full when a period comes: it is dropped and counted, and comes out later as that many frames of silence
// in its place, before the next period that fitted, so a file stays as long as the time it covers.
TEST(MasterRecordRing, ADroppedPeriodComesOutAsSilenceInItsPlace) {
	FrameRing ring(64);
	ring.open();
	CHECK(ring.push(countingPeriod(0).data(), 32));
	CHECK(ring.push(countingPeriod(32).data(), 32));
	CHECK_FALSE(ring.push(countingPeriod(64).data(), 32)); // full
	CHECK_FALSE(ring.push(countingPeriod(96).data(), 32));
	LONGS_EQUAL(64, ring.dropped());
	std::vector<int32_t> out(64 * kCardChannels);
	uint32_t silence = 99;
	LONGS_EQUAL(64, ring.pop(out.data(), 64, silence));
	LONGS_EQUAL(0, silence);
	LONGS_EQUAL(63 << 8, out[63 * kCardChannels]);
	CHECK(ring.push(countingPeriod(128).data(), 32));
	LONGS_EQUAL(32, ring.pop(out.data(), 64, silence));
	LONGS_EQUAL(64, silence); // the two dropped periods, before frame 128
	LONGS_EQUAL(128 << 8, out[0]);
	LONGS_EQUAL(0, ring.pop(out.data(), 64, silence));
	LONGS_EQUAL(0, silence);
}

// Two gaps, each in its place: a pop stops at a gap, which the next pop gives before its frames.
TEST(MasterRecordRing, TwoGapsEachInItsPlace) {
	FrameRing ring(64);
	ring.open();
	std::vector<int32_t> out(64 * kCardChannels);
	uint32_t silence = 0;
	CHECK(ring.push(countingPeriod(0).data(), 32));
	CHECK(ring.push(countingPeriod(32).data(), 32));
	CHECK_FALSE(ring.push(countingPeriod(64).data(), 32)); // gap 1
	LONGS_EQUAL(32, ring.pop(out.data(), 32, silence));    // frames 0-31: room for one period
	CHECK(ring.push(countingPeriod(96).data(), 32));
	CHECK_FALSE(ring.push(countingPeriod(128).data(), 32)); // gap 2
	LONGS_EQUAL(32, ring.pop(out.data(), 64, silence));     // frames 32-63, up to gap 1
	LONGS_EQUAL(0, silence);
	LONGS_EQUAL(32 << 8, out[0]);
	LONGS_EQUAL(32, ring.pop(out.data(), 64, silence)); // gap 1, then frames 96-127
	LONGS_EQUAL(32, silence);
	LONGS_EQUAL(96 << 8, out[0]);
	CHECK(ring.push(countingPeriod(160).data(), 32));
	LONGS_EQUAL(32, ring.pop(out.data(), 64, silence)); // gap 2, then frames 160-191
	LONGS_EQUAL(32, silence);
	LONGS_EQUAL(160 << 8, out[0]);
	LONGS_EQUAL(64, ring.dropped());
}
