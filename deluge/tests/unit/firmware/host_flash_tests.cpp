// The settings' flash and the file it is kept in (host_flash.h), without the firmware. Run by HeadlessTests, and by
// ThreadTests under ThreadSanitizer: the saves are a thread's of its own.
#include "CppUTest/TestHarness.h"
#include "host_flash.h"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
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

// A save that is due while the firmware is between its erase and its program waits for the program.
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
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	CHECK_EQUAL(1, syncs);
	CHECK(afterARestart() == page(1));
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
