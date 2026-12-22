#include "bounce_wav.h"
#include <cerrno>
#include <cstring>

namespace bounce {
namespace {
constexpr uint32_t kRate = 44100;
constexpr uint16_t kChannels = 2;
constexpr uint16_t kBytesPerSample = 3;
constexpr uint32_t kHeaderBytes = 44;

void put16(uint8_t* at, uint16_t v) {
	at[0] = v & 0xFF;
	at[1] = v >> 8;
}
void put32(uint8_t* at, uint32_t v) {
	for (int i = 0; i < 4; i++) {
		at[i] = (v >> (8 * i)) & 0xFF;
	}
}
// The canonical 44-byte header for this many frames.
void header(uint8_t* h, uint64_t frames) {
	uint32_t const data = (uint32_t)(frames * kChannels * kBytesPerSample);
	std::memcpy(h, "RIFF", 4);
	put32(h + 4, 36 + data + (data & 1));
	std::memcpy(h + 8, "WAVEfmt ", 8);
	put32(h + 16, 16);
	put16(h + 20, 1); // PCM
	put16(h + 22, kChannels);
	put32(h + 24, kRate);
	put32(h + 28, kRate * kChannels * kBytesPerSample);
	put16(h + 32, kChannels * kBytesPerSample);
	put16(h + 34, 8 * kBytesPerSample);
	std::memcpy(h + 36, "data", 4);
	put32(h + 40, data);
}
} // namespace

WavWriter::~WavWriter() {
	close();
}

bool WavWriter::open(std::string const& path, std::string& why) {
	file_ = std::fopen(path.c_str(), "wb");
	if (file_ == nullptr) {
		why = path + ": " + std::strerror(errno);
		return false;
	}
	frames_ = 0;
	failed_ = false;
	uint8_t h[kHeaderBytes];
	header(h, 0);
	if (std::fwrite(h, 1, sizeof h, file_) != sizeof h) {
		why = path + ": " + std::strerror(errno);
		failed_ = true;
		return false;
	}
	return true;
}

bool WavWriter::write(int32_t const* frames, size_t count) {
	if (file_ == nullptr || failed_) {
		return false;
	}
	uint8_t out[256 * kChannels * kBytesPerSample];
	while (count > 0) {
		size_t const n = count < 256 ? count : 256;
		for (size_t i = 0; i < n * kChannels; i++) {
			uint32_t const s = (uint32_t)frames[i] >> 8; // the top 24 bits
			out[i * 3] = s & 0xFF;
			out[i * 3 + 1] = (s >> 8) & 0xFF;
			out[i * 3 + 2] = (s >> 16) & 0xFF;
		}
		size_t const bytes = n * kChannels * kBytesPerSample;
		if (std::fwrite(out, 1, bytes, file_) != bytes) {
			failed_ = true;
			return false;
		}
		frames += n * kChannels;
		count -= n;
		frames_ += n;
	}
	return true;
}

bool WavWriter::close() {
	if (file_ == nullptr) {
		return !failed_;
	}
	bool ok = !failed_;
	uint64_t const data = frames_ * kChannels * kBytesPerSample;
	if (ok && (data & 1) != 0) {
		ok = std::fputc(0, file_) != EOF; // RIFF pads a chunk to an even length
	}
	uint8_t h[kHeaderBytes];
	header(h, frames_);
	ok = ok && std::fseek(file_, 0, SEEK_SET) == 0 && std::fwrite(h, 1, sizeof h, file_) == sizeof h;
	ok = (std::fclose(file_) == 0) && ok;
	file_ = nullptr;
	failed_ = !ok;
	return ok;
}
} // namespace bounce
