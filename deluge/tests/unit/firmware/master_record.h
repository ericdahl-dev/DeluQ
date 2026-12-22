// The master recorder (Dex liw2iywv): what the sound card is sent, written to a WAV file while the engine plays. The
// codec's player (host_audio_alsa.cpp, SCHED_FIFO 80) hands each period it has played to a period sink; the sinks
// here copy it into a ring that was allocated before the player saw it and never block (a full ring drops the period
// and counts it); a writer thread of their own (SCHED_OTHER) empties the ring to a file. No firmware headers and no
// ALSA: SurfaceTests and ThreadTests build it as it is.
//   WavFile    44.1 kHz stereo 24-bit PCM, written as <name>.part and renamed when finished.
//   FrameRing  the single-producer, single-consumer ring between the player and a writer thread.
//   Recorder   a ring and a writer thread making WAV files in a folder, started and stopped from the Push.
//   RawTap     HOST_AUDIO_TAP's raw copy (S32_LE, the card's 4 channels), through the same kind of ring.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace master_record {

constexpr uint32_t kSampleRate = 44100;
/// A frame as the player sends it to the card: outputs 1-2 (the master), then loopback 3-4 (zero).
constexpr unsigned kCardChannels = 4;
constexpr unsigned kWavChannels = 2;
constexpr unsigned kWavBytesPerFrame = kWavChannels * 3;
constexpr uint32_t kWavHeaderBytes = 44;
/// The most data a RIFF file can say it holds (its size field is 32 bits and counts 36 bytes of header), in whole
/// frames: about 4 h 30 min at 44.1 kHz.
constexpr uint64_t kMaxWavDataBytes = (0xFFFFFFFFull - 36) / kWavBytesPerFrame * kWavBytesPerFrame;

/// Where a WAV file's bytes go: the file system (posixFiles()), or a test's stand-in that fills up or stalls.
class Files {
public:
	virtual ~Files() = default;
	/// Creates the file (truncating one there), for writing. A descriptor, or -errno.
	virtual int create(std::string const& path) = 0;
	/// Writes at a byte offset. The bytes written (fewer when the disk fills), or -errno.
	virtual long write(int fd, void const* bytes, size_t count, uint64_t at) = 0;
	virtual void close(int fd) = 0;
	/// 0, or -errno.
	virtual int rename(std::string const& from, std::string const& to) = 0;
	virtual bool exists(std::string const& path) = 0;
	/// Makes the folder and any missing above it. False if it isn't there afterwards.
	virtual bool makeFolder(std::string const& path) = 0;
};
Files& posixFiles();

/// Why a recording stopped by itself, or none.
enum class Stop : uint8_t {
	none,
	cantCreate, ///< The folder or the file couldn't be made
	diskFull,   ///< A write failed (ENOSPC, or any other error): what was written is kept
	sizeCap,    ///< The WAV format's 4 GB limit (kMaxWavDataBytes, or Options::maxDataBytes)
};
char const* stopText(Stop stop);

/// One WAV file being written: 44.1 kHz, stereo, 24-bit PCM, from the card's 32-bit samples by their top 24 bits. The
/// file is <folder>/.<name>.part while it is written (so a share that serves the folder never offers half a file) and
/// is renamed to <folder>/<name> when finished. Its header's sizes are written again every headerEveryFrames, so a
/// crash leaves a file that plays up to then.
class WavFile {
public:
	struct Options {
		uint64_t maxDataBytes = kMaxWavDataBytes;
		uint64_t headerEveryFrames = 2 * kSampleRate;
	};
	WavFile(Files& files, Options options) : files_(files), options_(options) {}
	WavFile(WavFile const&) = delete;
	WavFile& operator=(WavFile const&) = delete;
	~WavFile();

	/// Starts a file named name in folder. False (stopped() says why) if it can't be made.
	bool create(std::string const& folder, std::string const& name);
	/// Adds count frames, each stride samples apart, of which the first two are left and right. False once the file
	/// has stopped taking frames (stopped()); frames that didn't fit are not written.
	bool write(int32_t const* frames, size_t count, size_t stride);
	/// The header's final sizes, then the file closed and renamed to its name. The path it has now ("" if there is no
	/// file).
	std::string finish();

	uint64_t frames() const { return frames_; }
	Stop stopped() const { return stopped_; }
	std::string const& partPath() const { return partPath_; }

private:
	bool writeHeader();
	Files& files_;
	Options options_;
	int fd_ = -1;
	std::string partPath_;
	std::string path_;
	uint64_t frames_ = 0;
	uint64_t framesAtHeader_ = 0;
	Stop stopped_ = Stop::none;
	std::vector<uint8_t> packed_;
};

/// The 44-byte header of a WAV file holding dataBytes of 44.1 kHz stereo 24-bit PCM.
void wavHeader(uint8_t (&header)[kWavHeaderBytes], uint32_t dataBytes);

/// "DELUQ-YYYYMMDD-HHMMSS.WAV" for a local time; with "-N" before ".WAV" for counter N above 1.
std::string recordingName(std::time_t when, int counter);

} // namespace master_record
