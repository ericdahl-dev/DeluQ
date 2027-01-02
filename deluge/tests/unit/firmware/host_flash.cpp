#include "host_flash.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace host_flash {
namespace {
// The file: these 8 bytes, the sector's CRC-32 (as zip's and Ethernet's; little endian), then the sector.
constexpr std::string_view kMagic = "DELUQFL1";
constexpr size_t kHeaderSize = kMagic.size() + 4;
using File = std::array<uint8_t, kHeaderSize + kSectorSize>;

uint32_t crc32(std::span<uint8_t const> data) {
	uint32_t crc = 0xFFFFFFFF;
	for (uint8_t const byte : data) {
		crc ^= byte;
		for (int bit = 0; bit < 8; bit++) {
			crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320 : 0);
		}
	}
	return ~crc;
}

File pack(Sector const& sector) {
	File file;
	auto end = std::ranges::copy(kMagic, file.begin()).out;
	uint32_t const crc = crc32(sector);
	for (int shift = 0; shift < 32; shift += 8) {
		*end++ = uint8_t(crc >> shift);
	}
	std::ranges::copy(sector, end);
	return file;
}

/// Up to a file's size and a byte more, which shows a file that is too long. Nothing if it can't be read (errno).
std::optional<size_t> readUpTo(char const* name, std::span<uint8_t> to) {
	int const descriptor = ::open(name, O_RDONLY | O_CLOEXEC);
	if (descriptor < 0) {
		return std::nullopt;
	}
	size_t done = 0;
	while (done < to.size()) {
		ssize_t const n = ::read(descriptor, to.data() + done, to.size() - done);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n < 0) {
			int const why = errno;
			::close(descriptor);
			errno = why;
			return std::nullopt;
		}
		if (n == 0) {
			break;
		}
		done += size_t(n);
	}
	::close(descriptor);
	return done;
}

bool writeAll(int descriptor, std::span<uint8_t const> data) {
	while (!data.empty()) {
		ssize_t const n = ::write(descriptor, data.data(), data.size());
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n < 0) {
			return false;
		}
		data = data.subspan(size_t(n));
	}
	return true;
}

/// The rename itself on the disk. Some file systems can't sync a folder: the rename is then theirs to keep.
void syncFolderOf(std::string const& file) {
	size_t const slash = file.rfind('/');
	std::string const folder = slash == std::string::npos ? "." : file.substr(0, slash + 1);
	int const descriptor = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (descriptor >= 0) {
		::fsync(descriptor);
		::close(descriptor);
	}
}

bool inSector(uint32_t address, size_t size) {
	return address >= kSettingsAddress && size <= kSectorSize && address - kSettingsAddress <= kSectorSize - size;
}
} // namespace

Flash::~Flash() {
	close();
}

void Flash::log(std::string const& line) const {
	if (options_.log) {
		options_.log(line);
	}
}

void Flash::open(Options options) {
	close();
	options_ = std::move(options);
	load();
	closing_ = false;
	writer_ = std::thread([this] { keepSaving(); });
}

void Flash::close() {
	if (!writer_.joinable()) {
		return;
	}
	closing_ = true;
	wakeWriter();
	writer_.join();
}

void Flash::wakeWriter() {
	calls_.set(calls_.get() + 1);
	calls_.wake();
}

void Flash::load() {
	std::array<uint8_t, sizeof(File) + 1> read{};
	auto const size = readUpTo(options_.file.c_str(), read);
	int const why = errno;
	sector_.fill(0xFF);
	if (!size) {
		log(why == ENOENT ? "settings: no file " + options_.file + " yet: the Deluge's defaults"
		                  : "settings: can't read " + options_.file + " (" + std::strerror(why)
		                        + "): the Deluge's defaults");
		return;
	}
	Sector sector;
	std::copy_n(read.begin() + kHeaderSize, kSectorSize, sector.begin());
	if (*size != sizeof(File) || !std::ranges::equal(pack(sector), std::span(read).first(sizeof(File)))) {
		log("settings: " + options_.file + " is damaged: the Deluge's defaults");
		return;
	}
	sector_ = sector;
	log("settings: from " + options_.file);
}

void Flash::keepSaving() {
	bool failed = false; // the last save: tried again at the next one asked for, and at the close
	while (true) {
		uint32_t const call = calls_.get(); // before the looks below: a call after them ends the sleep at once
		bool const last = closing_;         // before the next: what was asked for before the close is there by then
		if ((waiting_.load(std::memory_order_relaxed) & kFresh) != 0) {
			writing_ = waiting_.exchange(writing_, std::memory_order_acq_rel) & ~kFresh;
			if (options_.asItTakes) {
				options_.asItTakes();
			}
			failed = !save(copies_[writing_]);
			continue;
		}
		if (last) {
			if (failed) {
				save(copies_[writing_]);
			}
			return;
		}
		calls_.sleepWhile(call);
	}
}

bool Flash::save(Sector const& sector) {
	std::string const fresh = options_.file + ".new";
	auto failed = [&](int why) {
		log("settings: NOT saved to " + options_.file + " (" + std::strerror(why) + ")");
		return false;
	};
	int const descriptor = ::open(fresh.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (descriptor < 0) {
		return failed(errno);
	}
	bool const written =
	    writeAll(descriptor, pack(sector)) && (options_.sync ? options_.sync(descriptor) : ::fsync(descriptor)) == 0;
	int why = errno;
	bool const closed = ::close(descriptor) == 0;
	if (written && !closed) {
		why = errno;
	}
	if (!written || !closed || ::rename(fresh.c_str(), options_.file.c_str()) != 0) {
		why = written && closed ? errno : why;
		::unlink(fresh.c_str());
		return failed(why);
	}
	syncFolderOf(options_.file);
	log("settings: saved to " + options_.file);
	return true;
}

bool Flash::read(uint32_t address, std::span<uint8_t> to) {
	if (!inSector(address, to.size())) {
		return false;
	}
	std::copy_n(sector_.begin() + (address - kSettingsAddress), to.size(), to.begin());
	return true;
}

bool Flash::erase(uint32_t address) {
	if (!inSector(address, 1)) {
		return false;
	}
	sector_.fill(0xFF);
	return true;
}

bool Flash::program(uint32_t address, std::span<uint8_t const> from) {
	if (!inSector(address, from.size())) {
		return false;
	}
	for (size_t i = 0; i < from.size(); i++) {
		sector_[address - kSettingsAddress + i] &= from[i];
	}
	if (writer_.joinable()) { // a file is open
		copies_[filling_] = sector_;
		filling_ = waiting_.exchange(filling_ | kFresh, std::memory_order_acq_rel) & ~kFresh;
		wakeWriter();
	}
	return true;
}

Flash& flash() {
	static auto* theFlash = new Flash; // never destroyed, as the firmware never exits
	return *theFlash;
}
} // namespace host_flash
