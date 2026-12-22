// A WAV file of the engine's output: 44.1 kHz, stereo, 24-bit PCM, each sample the top 24 bits of the 32-bit ring's
// (the codec's own left-justified 24 bits). The bounce's own (Dex liw2iywv); the live recorder's writer
// (host_audio_alsa.cpp's lane) writes the same format, and the two are to be made one when the lanes merge.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace bounce {
class WavWriter {
public:
	WavWriter() = default;
	~WavWriter();
	WavWriter(WavWriter const&) = delete;
	WavWriter& operator=(WavWriter const&) = delete;

	/// Creates the file (replacing one there) with a header for no frames yet. False, with why, if it can't.
	bool open(std::string const& path, std::string& why);
	/// Adds frames: interleaved L, R, as 32-bit ring samples. False if a write failed (the disk full, say).
	bool write(int32_t const* frames, size_t count);
	/// Puts the frames' count in the header and closes the file. False if that failed.
	bool close();
	uint64_t frames() const { return frames_; }

private:
	std::FILE* file_ = nullptr;
	uint64_t frames_ = 0;
	bool failed_ = false;
};
} // namespace bounce
