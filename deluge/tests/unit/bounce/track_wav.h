// One WAV of an export (track_files.h, clip_loops.h): 44.1 kHz, 24 bits, one channel if left and right are the same in every bit
// of every frame, else two. There is no file until something sounds. Written in blocks of about a third of a second, with silence left out of the
// disk's blocks: the file system reads them as zeros. Not on the disk until sync().
#pragma once
#include "dsp/stereo_sample.h"
#include "master_record.h"
#include <cstdint>
#include <string>
#include <vector>

namespace bounce {

/// -72 dBFS. The engine's reverb can go on for ever at -78, its arithmetic's own noise.
constexpr int32_t kQuiet = 1 << 19;

class TrackWav {
public:
	static constexpr size_t kBlock = 16384; ///< Frames gathered before they are written
	/// The most that comes here, upward: a track's sound in 32 bits is 16 times the mix's (track_tap.cpp). Downward it is INT32_MIN.
	static constexpr int32_t kFullScale = INT32_MAX - 15;

	TrackWav(master_record::Files& files, std::string path);
	/// Closes the file. What becomes of it is the folder's (export_folder.h).
	~TrackWav();
	TrackWav(TrackWav const&) = delete;
	TrackWav& operator=(TrackWav const&) = delete;

	/// 32 bits a sample, of which the file has the upper 24.
	void write(StereoSample const* frames, size_t count);
	/// Writes what is gathered.
	void flush();
	/// Cut or filled up to this many frames, with its header. Not yet on the disk.
	void close(uint64_t frames);
	/// On the disk.
	void sync();
	/// Gone from the folder, while it is written.
	void remove();

	[[nodiscard]] bool stereo() const { return stereo_; }
	/// The loudest sample, as a magnitude of the 32-bit full scale; 0: it made no sound, and there is no file.
	[[nodiscard]] int32_t peak() const { return peak_; }
	/// It has a sample at a file's full scale, up or down: the sound went over it, or touched it.
	[[nodiscard]] bool clipped() const { return peak_ >= kFullScale; }
	/// What counts as a sound for soundsUntil(), from the next flush on, if not kQuiet.
	void setQuiet(int32_t quiet) { quiet_ = quiet; }
	/// Frames until the end of the last sound louder than kQuiet, of what is flushed.
	[[nodiscard]] uint64_t soundsUntil() const { return soundsUntil_; }
	/// Why there is no file though it sounded; empty if all is well.
	[[nodiscard]] std::string const& failed() const { return failed_; }

private:
	[[nodiscard]] unsigned frameBytes() const { return stereo_ ? 6 : 3; }
	[[nodiscard]] uint64_t placeOf(uint64_t frame) const { return master_record::kWavHeaderBytes + frame * frameBytes(); }
	void writeBlock();
	bool widen();
	static bool readAll(int from, uint8_t* bytes, size_t count, uint64_t at);
	bool writeAll(uint8_t const* bytes, size_t count, uint64_t at);
	void fail(char const* why);

	master_record::Files& files_;
	std::string path_;
	int fd_ = -1;
	bool stereo_ = false;
	uint64_t at_ = 0; ///< Frames ahead of the block
	uint64_t soundsUntil_ = 0;
	int32_t quiet_ = kQuiet;
	int32_t peak_ = 0;
	std::string failed_;
	std::vector<StereoSample> block_;
	std::vector<uint8_t> packed_;
};

/// The louder of a frame's two samples, as a magnitude.
int32_t loudest(StereoSample const& frame);

} // namespace bounce
