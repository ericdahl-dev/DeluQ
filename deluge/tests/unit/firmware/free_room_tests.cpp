// The room for WAV takes (free_room.h): the numbers of docs/ux/disk-low.md section 2, the reader with a stand-in for
// the disk, and the recorder that stops before the room kept free.
#include "CppUTest/TestHarness.h"
#include "free_room.h"
#include "master_record.h"
#include <atomic>
#include <cstring>
#include <map>
#include <unistd.h>

using namespace free_room;

TEST_GROUP(FreeRoom){};

TEST(FreeRoom, TheSecondsLeftAndTheirLevels) {
	LONGS_EQUAL(600, secondsLeft(190'760'000));
	LONGS_EQUAL(0, secondsLeft(31'000'000));
	LONGS_EQUAL(0, secondsLeft(32'264'599));
	LONGS_EQUAL(1, secondsLeft(32'264'600));
	// An export leaves 200 MB: never low by itself
	CHECK(Level::room == levelAfter(Level::room, secondsLeft(200'000'000)));
	struct {
		Level was;
		uint32_t left;
		Level now;
	} const rows[] = {{Level::room, 601, Level::room}, {Level::room, 600, Level::low}, {Level::low, 601, Level::low},
	                  {Level::low, 719, Level::low},   {Level::low, 720, Level::room}, {Level::low, 9, Level::full},
	                  {Level::full, 10, Level::low},   {Level::full, 720, Level::room}};
	for (auto const& row : rows) {
		CHECK(row.now == levelAfter(row.was, row.left));
	}
}

// The folder is made with the first take: before it, its nearest parent that is there tells.
TEST(FreeRoom, AFolderNotThereYetIsReadThroughItsParent) {
	CHECK(freeBytes("/").value_or(0) > 0);
	CHECK(freeBytes("/no-such-folder-here/RECORDINGS/").has_value());
	CHECK_FALSE(freeBytes("/dev/null/RECORDINGS").has_value()); // not a folder: it can't be told
}

namespace {
/// Waits, two seconds at most, until done.
template <class Done>
bool until(Done done) {
	for (int i = 0; i < 2000 && !done(); i++) {
		usleep(1000);
	}
	return done();
}

/// Files kept in memory on a disk of so many bytes, which can be asked how many are free.
class SmallDisk : public master_record::Files {
public:
	explicit SmallDisk(uint64_t bytes) : free(bytes) {}
	std::atomic<uint64_t> free;
	std::map<std::string, std::vector<uint8_t>> files; // the writer's until its take is stopped
	int create(std::string const& path) override {
		files[path].clear();
		open_ = path;
		return 3;
	}
	long write(int, void const* bytes, size_t count, uint64_t at) override {
		auto& file = files[open_];
		if (at + count > file.size()) {
			free -= at + count - file.size();
			file.resize(at + count);
		}
		std::memcpy(file.data() + at, bytes, count);
		return (long)count;
	}
	void close(int) override {}
	int rename(std::string const& from, std::string const& to) override {
		auto node = files.extract(from);
		node.key() = to;
		files.insert(std::move(node));
		return 0;
	}
	bool exists(std::string const& path) override { return files.contains(path); }
	bool makeFolder(std::string const&) override { return true; }

private:
	std::string open_;
};

constexpr size_t kPeriod = 441; // 10 ms
void play(master_record::Recorder& recorder, int periods) {
	std::vector<int32_t> const period(kPeriod * master_record::kCardChannels, 0x12345600);
	for (int i = 0; i < periods; i++) {
		recorder.period(period.data(), kPeriod);
	}
}
uint32_t at32(std::vector<uint8_t> const& file, size_t at) {
	return file[at] | file[at + 1] << 8 | file[at + 2] << 16 | (uint32_t)file[at + 3] << 24;
}
} // namespace

// The reader's own thread asks the disk: whoever wants the last reading has it at once, however long the disk takes.
TEST(FreeRoom, ADiskThatHangsHoldsNobodyUp) {
	std::atomic<bool> hang{false};
	std::atomic<int> asked{0};
	Reader reader({.folder = "/r",
	               .read = [&](std::string const&) -> std::optional<uint64_t> {
		               asked++;
		               while (hang) {
			               usleep(1000);
		               }
		               return 1000 + asked;
	               },
	               .everySeconds = 3600});
	CHECK(until([&] { return reader.last().number == 1; }));
	LONGS_EQUAL(1001, *reader.last().freeBytes);
	hang = true;
	reader.look();
	CHECK(until([&] { return asked == 2; }));
	LONGS_EQUAL(1001, *reader.last().freeBytes); // the last one, while the disk hangs
	hang = false;
	CHECK(until([&] { return reader.last().number == 2; }));
	LONGS_EQUAL(1002, *reader.last().freeBytes);
}

TEST(FreeRoom, ItLooksAgainByItselfAndTellsOnceThatItCant) {
	std::atomic<int> lines{0};
	Reader reader({.folder = "/r",
	               .read = [](std::string const&) { return std::optional<uint64_t>(); },
	               .everySeconds = 0.001,
	               .log = [&](std::string const&) { lines++; }});
	CHECK(until([&] { return reader.last().number >= 5; }));
	LONGS_EQUAL(1, lines);
	CHECK_FALSE(reader.last().freeBytes.has_value());
}

// A take that runs the disk down stops with the 32 MB still free, its file whole: renamed, its header right.
TEST(FreeRoom, ATakeStopsBeforeTheRoomKeptFree) {
	SmallDisk disk(32'000'000 + 44 + 12 * 264'600);
	std::vector<std::string> lines;
	Reader reader({.folder = "/r", .read = [&](std::string const&) { return std::optional(disk.free.load()); },
	               .everySeconds = 0.005});
	CHECK(until([&] { return reader.last().number > 0; }));
	master_record::Recorder recorder({.folder = "/r", .files = &disk, .ringFrames = 20 * 44100,
	                                  .log = [&](std::string const& line) { lines.push_back(line); },
	                                  .pollSeconds = 0.001, .room = &reader});
	LONGS_EQUAL(12, recorder.status().left.value());
	CHECK(recorder.start("Song"));
	play(recorder, 1500); // 15 s
	CHECK(until([&] { return !recorder.status().recording; }));
	CHECK(master_record::Stop::noRoom == recorder.status().stopped);
	auto const result = recorder.stop();
	STRCMP_EQUAL(("/r/" + recorder.name()).c_str(), result.path.c_str());
	auto const& file = disk.files.at(result.path);
	LONGS_EQUAL(1, disk.files.size());
	LONGS_EQUAL(44 + result.frames * 6, file.size());
	LONGS_EQUAL(result.frames * 6, at32(file, 40));
	LONGS_EQUAL(36 + result.frames * 6, at32(file, 4));
	CHECK(result.frames > 11 * 44100);
	// What is kept free, but for what was written while a reading was on its way: 4 s, the board's ring, at most
	CHECK(disk.free + 4 * 264'600 >= 32'000'000);
	CHECK(lines.back().find("stopped: 32 MB kept free") != std::string::npos);

	// Full now: the next is refused, and nothing is made.
	LONGS_EQUAL(0, recorder.status().left.value());
	CHECK_FALSE(recorder.start("Song"));
	CHECK(master_record::Stop::noRoom == recorder.status().stopped);
	LONGS_EQUAL(1, disk.files.size());
	STRCMP_EQUAL("master record: refused (disk full)", lines.back().c_str());
	// Takes deleted: one starts again.
	uint32_t const seen = reader.last().number;
	disk.free += 100'000'000;
	CHECK(until([&] { return reader.last().number > seen + 1; }));
	CHECK(recorder.start("Song"));
}

// With one reading only, the take's own count of frames stops it, to the frame.
TEST(FreeRoom, BetweenReadingsTheFramesWrittenAreCounted) {
	SmallDisk disk(0);
	std::atomic<uint64_t> told{32'000'000 + 20 * 264'600};
	Reader reader({.folder = "/r", .read = [&](std::string const&) { return std::optional(told.load()); }, .everySeconds = 3600});
	CHECK(until([&] { return reader.last().number == 1; }));
	master_record::Recorder recorder({.folder = "/r", .files = &disk, .ringFrames = 30 * 44100,
	                                  .log = [](std::string const&) {}, .pollSeconds = 0.001, .room = &reader});
	CHECK(recorder.start());
	play(recorder, 500);
	CHECK(until([&] { return recorder.status().frames == 5 * 44100; }));
	LONGS_EQUAL(15, recorder.status().left.value());
	// A reading of under a minute more leaves the count as it is.
	told = 32'000'000 + 74 * 264'600;
	reader.look();
	CHECK(until([&] { return reader.last().number == 2; }));
	usleep(20'000);
	LONGS_EQUAL(15, recorder.status().left.value());
	// One of a minute more is believed, and a lower one at once.
	told = 32'000'000 + 75 * 264'600;
	reader.look();
	CHECK(until([&] { return recorder.status().left == 75; }));
	told = 32'000'000 + 12 * 264'600;
	reader.look();
	CHECK(until([&] { return recorder.status().left == 12; }));
	play(recorder, 1500);
	CHECK(until([&] { return !recorder.status().recording; }));
	LONGS_EQUAL(17 * 44100, recorder.stop().frames);
}

// The room can't be read: takes start and run as they did.
TEST(FreeRoom, WithNothingKnownATakeRunsAsBefore) {
	SmallDisk disk(0);
	Reader reader({.folder = "/r", .read = [](std::string const&) { return std::optional<uint64_t>(); }, .everySeconds = 3600});
	CHECK(until([&] { return reader.last().number == 1; }));
	master_record::Recorder recorder({.folder = "/r", .files = &disk, .log = [](std::string const&) {}, .pollSeconds = 0.001, .room = &reader});
	CHECK(recorder.start());
	play(recorder, 100);
	CHECK_FALSE(recorder.status().left.has_value());
	auto const result = recorder.stop();
	LONGS_EQUAL(44100, result.frames);
	CHECK(master_record::Stop::none == result.stopped);
}
