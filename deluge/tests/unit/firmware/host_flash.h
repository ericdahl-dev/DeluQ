// The Deluge's flash memory on the host (Dex nsapv3zr), as far as the firmware uses it: the one 4 KiB sector its
// settings are in. The firmware's own FlashStorage::readSettings() and writeSettings() run unchanged on it, through the
// flash driver's functions (host_hardware.cpp), so a setting upstream adds is kept with no change here.
//
// The sector is in memory, and a file keeps it over a restart, if one is open: deluq's is DELUQ_SETTINGS
// (deluq_instance.h). With no file the flash is blank when the program starts, and what is saved is forgotten when it
// ends, as in the tests.
//
// The file is written by a thread of the flash's own, an ordinary one: the firmware's thread also renders the audio, a
// few milliseconds ahead, and a sync to the board's eMMC can take longer than that. The firmware's calls only change
// the sector in memory. Each save is a new file beside the old one, synced, then renamed over it, so the power going
// leaves the old settings or the new ones, never a part of each.
#pragma once
#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <thread>

namespace host_flash {
/// Where the firmware keeps its settings (flash_storage.cpp: 0x80000 - 0x1000), and a sector's size.
constexpr uint32_t kSettingsAddress = 0x7F000;
constexpr size_t kSectorSize = 0x1000;
using Sector = std::array<uint8_t, kSectorSize>;

struct Options {
	/// The file the sector is kept in. Its folder must be there.
	std::string file;
	/// Where lines go: a file that isn't there or is damaged, a save, a save that failed. Called from the flash's thread
	/// too (none: nothing is said).
	std::function<void(std::string const&)> log;
	/// Syncs a written file to the disk: 0, or -1 with errno set (none: fsync()). The tests give a slow disk's.
	std::function<int(int descriptor)> sync;
	/// For tests: called on the flash's thread as it takes what a save is of, before it reads that (none: nothing).
	std::function<void()> asItTakes;
};

class Flash {
public:
	Flash() { sector_.fill(0xFF); }
	/// As close().
	~Flash();
	Flash(Flash const&) = delete;
	Flash& operator=(Flash const&) = delete;

	/// Takes the sector from the file, and keeps it there from now on. A file that is missing, damaged, short or
	/// unreadable is a blank flash (every byte 0xFF), with which the firmware starts with its defaults; the log says so,
	/// and the next save replaces the file. A file already open is closed first.
	void open(Options options);
	/// Finishes a save that waits (however long the disk takes), tries one that failed once more, and leaves the file.
	/// The sector stays in memory.
	void close();

	/// As the flash chip does it: erasing sets every bit of the sector, and programming only clears bits. Each is false
	/// for an address outside the settings' sector. None waits for the disk. Programming asks for a save. Erasing
	/// doesn't: the firmware always programs right after, and the sector between the two is no settings at all, so no save takes it.
	bool read(uint32_t address, std::span<uint8_t> to);
	bool erase(uint32_t address);
	bool program(uint32_t address, std::span<uint8_t const> from);

private:
	void load();
	void keepSaving();
	bool save(Sector const& sector);
	void log(std::string const& line) const;

	Options options_;
	std::mutex mutex_; ///< Guards what follows; held only to copy the sector, never while the disk works
	std::condition_variable changed_;
	Sector sector_;
	bool saveAsked_ = false;
	bool erased_ = false; ///< And not programmed since: no save copies the sector now
	bool closing_ = false;
	std::thread writer_;
};

/// The one the firmware's flash driver is on.
Flash& flash();
} // namespace host_flash
