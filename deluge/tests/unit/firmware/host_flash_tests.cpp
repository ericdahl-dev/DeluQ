// The settings' flash and the file it is kept in (host_flash.h), without the firmware. Run by HeadlessTests, and by
// ThreadTests under ThreadSanitizer: the saves are a thread's of its own.
#include "CppUTest/TestHarness.h"
#include "host_flash.h"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using host_flash::Flash;
using host_flash::kSettingsAddress;

namespace {
using Page = std::array<uint8_t, 256>; // what the firmware saves

Page page(uint8_t value) {
	Page all;
	all.fill(value);
	return all;
}
Page readPage(Flash& flash) {
	Page got{};
	CHECK(flash.read(kSettingsAddress, got));
	return got;
}
/// As FlashStorage::writeSettings() does it.
void save(Flash& flash, uint8_t value) {
	CHECK(flash.erase(kSettingsAddress));
	CHECK(flash.program(kSettingsAddress, page(value)));
}
std::string contents(std::string const& file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}
void setContents(std::string const& file, std::string const& to) {
	std::ofstream(file, std::ios::binary | std::ios::trunc) << to;
}
/// Waits up to 5 s.
template <typename Condition>
bool soon(Condition condition) {
	for (int i = 0; i < 1000 && !condition(); i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return condition();
}
} // namespace

TEST_GROUP(HostFlash) {
	std::string folder;
	std::string file;
	std::mutex mutex;
	std::string said; ///< Every line, from the test's thread and the flash's

	void setup() override {
		char name[] = "/tmp/deluq-flash-XXXXXX";
		CHECK(mkdtemp(name) != nullptr);
		folder = name;
		file = folder + "/settings.flash";
	}
	void teardown() override { std::filesystem::remove_all(folder); }
	host_flash::Options options() {
		return {.file = file, .log = [this](std::string const& line) {
			        std::lock_guard const lock(mutex);
			        said += line + "\n";
		        }};
	}
	bool saidSo(char const* part) {
		std::lock_guard const lock(mutex);
		return said.find(part) != std::string::npos;
	}
	/// What a program started now would find.
	Page afterARestart() {
		Flash flash;
		flash.open(options());
		return readPage(flash);
	}
	void checkBlankAndSaid(char const* part) {
		CHECK(afterARestart() == page(0xFF));
		CHECK(saidSo(part));
	}
};

TEST(HostFlash, WithNoFileItIsBlankAndNothingIsWritten) {
	Flash flash;
	CHECK(readPage(flash) == page(0xFF));
	save(flash, 7);
	CHECK(readPage(flash) == page(7));
	flash.close();
	CHECK(std::filesystem::is_empty(folder));
}

TEST(HostFlash, WhatIsSavedIsThereAfterARestart) {
	{
		Flash flash;
		flash.open(options());
		save(flash, 7);
	}
	CHECK(afterARestart() == page(7));
	CHECK(saidSo("saved to"));
	CHECK_FALSE(std::filesystem::exists(file + ".new"));
}

// While the engine runs on, not only at its clean stop: the power may just go.
TEST(HostFlash, ASaveReachesTheFileWithoutAClose) {
	Flash flash;
	flash.open(options());
	save(flash, 7);
	CHECK(soon([&] { return saidSo("saved to"); }));
	CHECK(afterARestart() == page(7));
}

// As the chip: programming clears bits, only an erase sets them.
TEST(HostFlash, ProgrammingOnlyClearsBits) {
	Flash flash;
	save(flash, 0b1100);
	CHECK(flash.program(kSettingsAddress, page(0b1010)));
	CHECK(readPage(flash) == page(0b1000));
	CHECK(flash.erase(kSettingsAddress));
	CHECK(readPage(flash) == page(0xFF));
}

TEST(HostFlash, OnlyTheSettingsSectorIsThere) {
	Flash flash;
	Page got{};
	CHECK_FALSE(flash.read(kSettingsAddress - 1, got));
	CHECK_FALSE(flash.read(kSettingsAddress + host_flash::kSectorSize - 255, got));
	CHECK(flash.read(kSettingsAddress + host_flash::kSectorSize - 256, got));
	CHECK_FALSE(flash.erase(kSettingsAddress + host_flash::kSectorSize));
	CHECK_FALSE(flash.program(0, got));
}

TEST(HostFlash, AMissingFileIsABlankFlash) {
	checkBlankAndSaid("no file");
	CHECK_FALSE(std::filesystem::exists(file)); // looking makes none
}

TEST(HostFlash, ADamagedFileIsABlankFlashUntilTheNextSave) {
	{
		Flash flash;
		flash.open(options());
		save(flash, 7);
	}
	std::string const good = contents(file);
	std::string flipped = good;
	flipped[100] ^= 1;
	for (std::string const& bad : {std::string(), good.substr(0, 5), good.substr(0, good.size() - 1), good + "x", flipped,
	                               std::string(good.size(), '\0'), std::string("not a settings file")}) {
		setContents(file, bad);
		said.clear();
		checkBlankAndSaid("damaged");
	}
	{
		Flash flash;
		flash.open(options());
		save(flash, 9);
	}
	CHECK(afterARestart() == page(9));
}

TEST(HostFlash, AFileThatCantBeReadIsABlankFlash) {
	std::filesystem::create_directory(file); // root reads any file, but not a folder
	checkBlankAndSaid("can't read");
}

// The power going at any moment of a save: until the new file is whole and on the disk, the old one is as it was.
TEST(HostFlash, TheOldFileIsWholeUntilTheNewOneIsSynced) {
	{
		Flash flash;
		flash.open(options());
		save(flash, 7);
	}
	std::string const old = contents(file);
	std::atomic<bool> oldWasThere{false};
	std::atomic<bool> newWasWhole{false};
	{
		Flash flash;
		auto slow = options();
		slow.sync = [&](int descriptor) {
			oldWasThere = contents(file) == old;
			newWasWhole = contents(file + ".new").size() == old.size();
			return fsync(descriptor);
		};
		flash.open(slow);
		save(flash, 9);
	}
	CHECK(oldWasThere);
	CHECK(newWasWhole);
	CHECK(contents(file) != old);
}

TEST(HostFlash, AHalfWrittenNewFileLeftByAPowerCutIsNotRead) {
	{
		Flash flash;
		flash.open(options());
		save(flash, 7);
	}
	setContents(file + ".new", "half");
	CHECK(afterARestart() == page(7));
}

// A disk that takes half a second a sync holds up no call: they are the firmware's thread's, which renders the audio.
// The close waits for the last save.
TEST(HostFlash, ASlowDiskHoldsUpTheCloseOnly) {
	using Clock = std::chrono::steady_clock;
	Flash flash;
	auto slow = options();
	slow.sync = [](int) {
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
		return 0;
	};
	flash.open(slow);
	save(flash, 1);
	std::this_thread::sleep_for(std::chrono::milliseconds(100)); // the disk is at it
	auto const before = Clock::now();
	save(flash, 2);
	CHECK(readPage(flash) == page(2));
	CHECK(Clock::now() - before < std::chrono::milliseconds(100));
	flash.close();
	CHECK(afterARestart() == page(2));
}

// The flash's thread is put off its core as it takes a save, until the firmware has read, saved and read again: none of the
// firmware's calls waits for it. The save it has is written whole, as it was asked for, and the next one isn't lost. (The
// limit only ends a run that fails.)
TEST(HostFlash, TheFirmwaresThreadGoesOnWhileTheFlashsIsHeld) {
	std::atomic<bool> held{false};
	std::atomic<bool> wentOn{false};
	std::atomic<bool> inTime{false};
	std::vector<std::string> written; // the flash's thread's, until the close
	Flash flash;
	auto holding = options();
	holding.asItTakes = [&] {
		if (held.exchange(true)) {
			return;
		}
		inTime = soon([&] { return wentOn.load(); });
	};
	holding.sync = [&](int) {
		written.push_back(contents(file + ".new"));
		return 0;
	};
	flash.open(holding);
	save(flash, 1);
	CHECK(soon([&] { return held.load(); }));
	CHECK(readPage(flash) == page(1));
	save(flash, 2);
	CHECK(readPage(flash) == page(2));
	wentOn = true;
	flash.close();
	CHECK_TRUE_TEXT(inTime, "the firmware's thread waited for the held one");
	CHECK_EQUAL(2, written.size());
	CHECK(afterARestart() == page(2));
	setContents(file, written[0]);
	CHECK(afterARestart() == page(1));
}

// Saves as fast as they come, while the flash's thread writes: each file is one save, whole, none is older than the one before
// it, and the last is kept.
TEST(HostFlash, EachFileIsOneWholeSaveAndTheLastIsKept) {
	constexpr uint32_t kSaves = 50000;
	using Words = std::array<uint32_t, sizeof(Page) / sizeof(uint32_t)>;
	uint32_t last = 0; // these are the flash's thread's, until the close
	int files = 0;
	int mixed = 0;
	int older = 0;
	Flash flash;
	auto checked = options();
	checked.log = nullptr;
	checked.sync = [&](int) {
		std::string const whole = contents(file + ".new");
		Words words{};
		if (whole.size() < host_flash::kSectorSize) {
			mixed++;
			return 0;
		}
		std::memcpy(words.data(), whole.data() + whole.size() - host_flash::kSectorSize, sizeof(words));
		for (uint32_t const word : words) {
			mixed += word != words[0] ? 1 : 0;
		}
		older += words[0] <= last ? 1 : 0;
		last = words[0];
		files++;
		return 0;
	};
	flash.open(checked);
	for (uint32_t i = 1; i <= kSaves; i++) {
		Words words;
		words.fill(i);
		Page one;
		std::memcpy(one.data(), words.data(), sizeof(one));
		flash.erase(kSettingsAddress);
		flash.program(kSettingsAddress, one);
	}
	flash.close();
	CHECK_EQUAL(0, mixed);
	CHECK_EQUAL(0, older);
	CHECK_EQUAL(kSaves, last);
	CHECK(files > 1);
}

// A save that is due while the firmware is between its erase and its program is of what was programmed before the erase.
TEST(HostFlash, ASaveNeverTakesTheErasedSector) {
	std::atomic<int> syncs{0};
	std::atomic<bool> goOn{false};
	Flash flash;
	auto held = options();
	held.sync = [&](int) {
		syncs++;
		while (!goOn) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return 0;
	};
	flash.open(held);
	save(flash, 1);
	CHECK(soon([&] { return syncs == 1; }));
	save(flash, 2); // asked for while the disk is busy with the first
	CHECK(flash.erase(kSettingsAddress));
	goOn = true;
	CHECK(soon([&] { return afterARestart() == page(2); }));
	CHECK_EQUAL(2, syncs);
	CHECK(flash.program(kSettingsAddress, page(3)));
	flash.close();
	CHECK(afterARestart() == page(3));
}

// A full disk, say: the engine plays on, the log says so, the old file stays, and the close tries again.
TEST(HostFlash, ASaveThatFailsIsSaidAndTriedAgainAtTheClose) {
	std::atomic<bool> full{false};
	Flash flash;
	auto filling = options();
	filling.sync = [&](int) {
		if (full) {
			errno = ENOSPC;
			return -1;
		}
		return 0;
	};
	flash.open(filling);
	save(flash, 1);
	CHECK(soon([&] { return saidSo("saved to"); }));
	full = true;
	save(flash, 2);
	CHECK(soon([&] { return saidSo("NOT saved"); }));
	CHECK(saidSo("No space left"));
	CHECK(readPage(flash) == page(2));
	CHECK_FALSE(std::filesystem::exists(file + ".new"));
	CHECK(afterARestart() == page(1));
	full = false;
	flash.close();
	CHECK(afterARestart() == page(2));
}
