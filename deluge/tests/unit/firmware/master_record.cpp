// The master recorder (master_record.h). Only FrameRing::push() runs on the player's thread; everything else on a
// writer thread or the thread that starts and stops a recording.
#include "master_record.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace master_record {
namespace {
void put32(uint8_t* at, uint32_t value) {
	at[0] = value & 0xFF;
	at[1] = (value >> 8) & 0xFF;
	at[2] = (value >> 16) & 0xFF;
	at[3] = (value >> 24) & 0xFF;
}
void put16(uint8_t* at, uint16_t value) {
	at[0] = value & 0xFF;
	at[1] = value >> 8;
}

/// The file system. Large-file offsets (pwrite64), so a 32-bit build (the board's armhf, the PC's -m32) writes past
/// 2 GB.
class PosixFiles : public Files {
public:
	int create(std::string const& path) override {
		int const fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_LARGEFILE, 0644);
		return fd < 0 ? -errno : fd;
	}
	long write(int fd, void const* bytes, size_t count, uint64_t at) override {
		ssize_t const n = ::pwrite64(fd, bytes, count, (off64_t)at);
		return n < 0 ? -errno : (long)n;
	}
	void close(int fd) override { ::close(fd); }
	int rename(std::string const& from, std::string const& to) override {
		return ::rename(from.c_str(), to.c_str()) == 0 ? 0 : -errno;
	}
	bool exists(std::string const& path) override {
		struct stat st{};
		return ::stat(path.c_str(), &st) == 0;
	}
	bool makeFolder(std::string const& path) override {
		for (size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1)) {
			::mkdir(path.substr(0, slash).c_str(), 0755);
		}
		::mkdir(path.c_str(), 0755);
		struct stat st{};
		return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
	}
};
} // namespace

Files& posixFiles() {
	static PosixFiles files;
	return files;
}

char const* stopText(Stop stop) {
	switch (stop) {
	case Stop::none:
		return "";
	case Stop::cantCreate:
		return "can't create the file";
	case Stop::diskFull:
		return "disk full (or a write failed)";
	case Stop::sizeCap:
		return "reached the WAV format's 4 GB limit";
	}
	return "";
}

void wavHeader(uint8_t (&header)[kWavHeaderBytes], uint32_t dataBytes) {
	std::memcpy(header, "RIFF", 4);
	put32(header + 4, 36 + dataBytes);
	std::memcpy(header + 8, "WAVEfmt ", 8);
	put32(header + 16, 16);
	put16(header + 20, 1); // PCM
	put16(header + 22, kWavChannels);
	put32(header + 24, kSampleRate);
	put32(header + 28, kSampleRate * kWavBytesPerFrame);
	put16(header + 32, kWavBytesPerFrame);
	put16(header + 34, 24);
	std::memcpy(header + 36, "data", 4);
	put32(header + 40, dataBytes);
}

std::string recordingName(std::time_t when, int counter) {
	std::tm local{};
	localtime_r(&when, &local);
	char name[48];
	std::strftime(name, sizeof(name), "DELUQ-%Y%m%d-%H%M%S", &local);
	std::string text = name;
	if (counter > 1) {
		text += "-" + std::to_string(counter);
	}
	return text + ".WAV";
}

WavFile::~WavFile() {
	finish();
}

bool WavFile::create(std::string const& folder, std::string const& name) {
	path_ = folder + "/" + name;
	partPath_ = folder + "/." + name + ".part";
	frames_ = framesAtHeader_ = 0;
	stopped_ = Stop::none;
	fd_ = files_.create(partPath_);
	if (fd_ < 0 || !writeHeader()) {
		if (fd_ >= 0) {
			files_.close(fd_);
		}
		fd_ = -1;
		stopped_ = Stop::cantCreate;
		return false;
	}
	return true;
}

bool WavFile::writeHeader() {
	uint8_t header[kWavHeaderBytes];
	wavHeader(header, (uint32_t)(frames_ * kWavBytesPerFrame));
	framesAtHeader_ = frames_;
	return files_.write(fd_, header, sizeof(header), 0) == (long)sizeof(header);
}

bool WavFile::write(int32_t const* frames, size_t count, size_t stride) {
	if (fd_ < 0 || stopped_ != Stop::none) {
		return false;
	}
	uint64_t const room = (options_.maxDataBytes - frames_ * kWavBytesPerFrame) / kWavBytesPerFrame;
	bool const capped = count >= room;
	if (capped) {
		count = (size_t)room;
	}
	packed_.resize(count * kWavBytesPerFrame);
	uint8_t* to = packed_.data();
	for (size_t i = 0; i < count; i++) {
		for (unsigned c = 0; c < kWavChannels; c++) {
			// The top 24 bits, little-endian: the sample's bytes 1 to 3.
			uint32_t const sample = (uint32_t)frames[i * stride + c];
			*to++ = (sample >> 8) & 0xFF;
			*to++ = (sample >> 16) & 0xFF;
			*to++ = (sample >> 24) & 0xFF;
		}
	}
	uint64_t const at = kWavHeaderBytes + frames_ * kWavBytesPerFrame;
	size_t done = 0;
	while (done < packed_.size()) {
		long const n = files_.write(fd_, packed_.data() + done, packed_.size() - done, at + done);
		if (n <= 0) {
			break;
		}
		done += (size_t)n;
	}
	// A frame cut short by a full disk isn't counted: the header's size says whole frames.
	frames_ += done / kWavBytesPerFrame;
	if (done < packed_.size()) {
		stopped_ = Stop::diskFull;
		return false;
	}
	if (capped) {
		stopped_ = Stop::sizeCap;
		return false;
	}
	if (frames_ - framesAtHeader_ >= options_.headerEveryFrames) {
		writeHeader(); // a failure here shows at the next write, or at finish()
	}
	return true;
}

std::string WavFile::finish() {
	if (fd_ < 0) {
		return stopped_ == Stop::cantCreate || path_.empty() ? std::string() : path_;
	}
	writeHeader();
	files_.close(fd_);
	fd_ = -1;
	if (files_.rename(partPath_, path_) != 0) {
		return partPath_; // still a playable file, under its .part name
	}
	return path_;
}

} // namespace master_record
