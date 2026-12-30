#include "track_wav.h"
#include <algorithm>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace bounce {
namespace {
int32_t in24Bits(int32_t sample) {
	return sample >> 8;
}
bool isSilent(StereoSample const& frame) {
	return in24Bits(frame.l) == 0 && in24Bits(frame.r) == 0;
}
uint8_t* put(uint8_t* to, int32_t sample) {
	*to++ = uint8_t(sample >> 8);
	*to++ = uint8_t(sample >> 16);
	*to++ = uint8_t(sample >> 24);
	return to;
}
uint32_t magnitude(int32_t sample) {
	return sample == INT32_MIN ? uint32_t(INT32_MAX) : uint32_t(std::abs(sample));
}
} // namespace

int32_t loudest(StereoSample const& frame) {
	return int32_t(std::max(magnitude(frame.l), magnitude(frame.r)));
}

TrackWav::TrackWav(master_record::Files& files, std::string path) : files_(files), path_(std::move(path)) {
	block_.reserve(kBlock);
}
TrackWav::~TrackWav() {
	if (fd_ >= 0) {
		files_.close(fd_);
	}
}

void TrackWav::write(StereoSample const* frames, size_t count) {
	while (count > 0) {
		size_t const now = std::min(count, kBlock - block_.size());
		block_.insert(block_.end(), frames, frames + now);
		frames += now;
		count -= now;
		if (block_.size() == kBlock) {
			flush();
		}
	}
}
void TrackWav::flush() {
	size_t const count = block_.size();
	if (!std::all_of(block_.begin(), block_.end(), isSilent)) {
		for (size_t i = 0; i < count; i++) {
			int32_t const loud = loudest(block_[i]);
			peak_ = std::max(peak_, loud);
			soundsUntil_ = loud > kQuiet ? at_ + i + 1 : soundsUntil_;
		}
		if (failed_.empty()) {
			writeBlock();
		}
	}
	at_ += count;
	block_.clear();
}
void TrackWav::close(uint64_t frames) {
	if (fd_ < 0) {
		return;
	}
	uint64_t const data = frames * frameBytes();
	uint8_t header[master_record::kWavHeaderBytes];
	master_record::wavHeader(header, uint32_t(data));
	uint32_t const riff = uint32_t(36 + data + (data & 1)); // a chunk of odd length has a byte more after it
	for (int i = 0; i < 4; i++) {
		header[4 + i] = uint8_t(riff >> (8 * i));
	}
	if (!stereo_) {
		header[22] = 1;
		uint32_t const bytesASecond = master_record::kSampleRate * 3;
		for (int i = 0; i < 4; i++) {
			header[28 + i] = uint8_t(bytesASecond >> (8 * i));
		}
		header[32] = 3;
	}
	if (files_.truncate(fd_, sizeof(header) + data + (data & 1)) != 0 || !writeAll(header, sizeof(header), 0)) {
		fail("the disk is full, or a write failed");
	}
}
void TrackWav::sync() {
	if (fd_ >= 0 && files_.sync(fd_) != 0) {
		fail("the disk couldn't take it");
	}
	if (fd_ >= 0) {
		files_.close(std::exchange(fd_, -1));
	}
}
void TrackWav::writeBlock() {
	if (fd_ < 0) {
		fd_ = files_.create(path_);
		if (fd_ < 0) {
			fail("the file couldn't be made");
			return;
		}
	}
	bool const differs = std::any_of(block_.begin(), block_.end(), [](StereoSample const& frame) {
		return in24Bits(frame.l) != in24Bits(frame.r); });
	if (!stereo_ && differs && !widen()) {
		fail("the disk is full, or a write failed");
		return;
	}
	packed_.resize(block_.size() * frameBytes());
	uint8_t* to = packed_.data();
	for (StereoSample const& frame : block_) {
		to = put(to, frame.l);
		to = stereo_ ? put(to, frame.r) : to;
	}
	if (!writeAll(packed_.data(), packed_.size(), placeOf(at_))) {
		fail("the disk is full, or a write failed");
	}
}
/// Two channels from now on: what is written gets its second, from its end to its start, as each frame's new place is
/// after its old one.
bool TrackWav::widen() {
	int const in = ::open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_LARGEFILE);
	bool ok = in >= 0;
	std::vector<uint8_t> narrow(kBlock * 3);
	std::vector<uint8_t> wide(kBlock * 6);
	for (uint64_t end = at_; ok && end > 0; end -= std::min<uint64_t>(end, kBlock)) {
		size_t const count = size_t(std::min<uint64_t>(end, kBlock));
		uint64_t const first = end - count;
		std::fill(narrow.begin(), narrow.end(), 0); // past the file's end is silence that wasn't written
		ssize_t const got = ::pread64(in, narrow.data(), count * 3, off64_t(master_record::kWavHeaderBytes + first * 3));
		for (size_t i = 0; i < count; i++) {
			std::copy_n(&narrow[i * 3], 3, &wide[i * 6]);
			std::copy_n(&narrow[i * 3], 3, &wide[i * 6 + 3]);
		}
		ok = got >= 0 && writeAll(wide.data(), count * 6, master_record::kWavHeaderBytes + first * 6);
	}
	if (in >= 0) {
		::close(in);
	}
	stereo_ = true;
	return ok;
}
bool TrackWav::writeAll(uint8_t const* bytes, size_t count, uint64_t at) {
	while (count > 0) {
		long const n = files_.write(fd_, bytes, count, at);
		if (n <= 0) {
			return false;
		}
		bytes += n;
		at += uint64_t(n);
		count -= size_t(n);
	}
	return true;
}
void TrackWav::fail(char const* why) {
	failed_ = why;
	remove();
}
void TrackWav::remove() {
	if (fd_ >= 0) {
		files_.close(std::exchange(fd_, -1));
		files_.remove(path_);
	}
}

} // namespace bounce
