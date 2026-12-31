// The master recorder (Dex liw2iywv): what the sound card is sent, written to a WAV file while the engine plays. The
// codec's player (codec_ring.cpp, SCHED_FIFO 80) hands each period it has played to a period sink; the sinks
// here copy it into a ring that was allocated before the player saw it and never block (a full ring drops the period
// and counts it); a writer thread of their own (SCHED_OTHER) empties the ring to a file. No firmware headers and no
// ALSA: SurfaceTests and ThreadTests build it as it is.
//   WavFile    44.1 kHz stereo 24-bit PCM, written as <name>.part and renamed when finished.
//   FrameRing  the single-producer, single-consumer ring between the player and a writer thread.
//   Recorder   a ring and a writer thread making WAV files in a folder, started and stopped from the Push.
//   RawTap     HOST_AUDIO_TAP's raw copy (S32_LE, the card's 4 channels), through the same kind of ring.
#pragma once
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <optional>
#include <vector>

namespace free_room {
class Reader;
}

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
	// Below: what a test's stand-in may leave as it is.
	/// Opens a file there for writing, as it is (no truncation). A descriptor, or -errno.
	virtual int openExisting(std::string const& /*path*/) { return -ENOSYS; }
	/// The file's data on the disk (fdatasync). 0, or -errno.
	virtual int sync(int /*fd*/) { return 0; }
	/// The folder's entries on the disk (a rename in it kept through a power cut).
	virtual void syncFolder(std::string const& /*path*/) {}
	/// Cuts the file to bytes long.
	virtual int truncate(int /*fd*/, uint64_t /*bytes*/) { return 0; }
	virtual void remove(std::string const& /*path*/) {}
	/// The names in the folder (none if it isn't there).
	virtual std::vector<std::string> list(std::string const& /*folder*/) { return {}; }
	/// The file's size in bytes, or -1.
	virtual int64_t size(std::string const& /*path*/) { return -1; }
};
Files& posixFiles();

/// Why a recording stopped by itself or couldn't be saved, or none.
enum class Stop : uint8_t {
	none,
	cantCreate, ///< The folder or the file couldn't be made
	diskFull,   ///< A write failed (ENOSPC, or any other error): what was written is kept
	sizeCap,    ///< The WAV format's 4 GB limit (kMaxWavDataBytes, or Options::maxDataBytes)
	cantFinish, ///< The file couldn't be finished or renamed: kept under its .part name
	noRoom,     ///< The disk is down to the room kept free (free_room.h): stopped before it, or no take started
};
char const* stopText(Stop stop);

/// One WAV file being written: 44.1 kHz, stereo, 24-bit PCM, from the card's 32-bit samples by their top 24 bits. The
/// file is <folder>/.<name>.part while it is written (so a share that serves the folder never offers half a file) and
/// is renamed to <folder>/<name> when finished. Its header's sizes are written again, and the file synced to the disk,
/// every headerEveryFrames, so a crash or a power cut leaves a .part file that plays up to then (Recorder renames it
/// at the next start of the engine). Finished, it is synced, renamed, and the folder synced.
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
	/// has stopped taking frames (stopped()); frames that didn't fit are not written, and part of a frame a full disk
	/// took is cut off at finish().
	bool write(int32_t const* frames, size_t count, size_t stride);
	/// The most frames the file may have, from now on: at it, it stops taking them (Stop::noRoom).
	void stopAt(uint64_t frames) { stopAt_ = frames; }
	/// Finishes the file, then renames it only if that worked. The path it has now ("" if there is no file).
	/// If it couldn't be finished or renamed, stopped() is cantFinish and the .part is left for recovery.
	std::string finish();
	/// Closes and removes only the .part, without publishing it.
	void discard();

	uint64_t frames() const { return frames_; }
	Stop stopped() const { return stopped_; }
	std::string const& partPath() const { return partPath_; }

private:
	bool writeHeader();
	bool finalize();
	Files& files_;
	std::string folder_;
	Options options_;
	int fd_ = -1;
	std::string partPath_;
	std::string path_;
	uint64_t frames_ = 0;
	uint64_t framesAtHeader_ = 0;
	uint64_t stopAt_ = UINT64_MAX;
	Stop stopped_ = Stop::none;
	std::vector<uint8_t> packed_;
};

/// What the player hands on after each period the card has taken: count frames of kCardChannels samples. On the
/// player's real-time thread: it must never block, allocate, lock or make a system call.
class PeriodSink {
public:
	virtual ~PeriodSink() = default;
	virtual void period(int32_t const* frames, size_t count) noexcept = 0;
};

/// A single-producer (the player), single-consumer (a writer thread) ring of the card's frames, allocated and touched
/// when made, so the player never takes a page fault in it. Closed, it takes nothing; the consumer opens it (emptying
/// it) and closes it, and close() returns only once the producer is out of push(), after which nothing more arrives.
class FrameRing {
public:
	/// Room for at least frames frames (a power of two).
	explicit FrameRing(size_t frames);
	FrameRing(FrameRing const&) = delete;
	FrameRing& operator=(FrameRing const&) = delete;

	/// The producer: copies count frames in. False if closed, or if they don't all fit: then none go in, and they are
	/// counted as dropped, to come out of pop() as silence in their place. Never waits.
	bool push(int32_t const* frames, size_t count) noexcept;
	/// The consumer: up to maxFrames frames out, into into, stopping short of a gap (frames dropped). The frames
	/// copied; silenceBefore, the frames dropped just before them (0 if none), which belong in their place as silence.
	/// Frames dropped after the last frame that went in only come out by dropped(), less the silence given so far.
	size_t pop(int32_t* into, size_t maxFrames, uint32_t& silenceBefore);
	/// The consumer: empties the ring, zeroes dropped(), and takes frames from now on.
	void open();
	/// The consumer: takes nothing more, returning once the producer has left push(). What is in the ring stays for
	/// pop().
	void close();
	bool isOpen() const { return open_.load(std::memory_order_relaxed); }
	/// Frames dropped since open(): the ring was full.
	uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }
	size_t capacity() const { return mask_ + 1; }

private:
	std::vector<int32_t> samples_;
	uint32_t mask_;
	std::atomic<uint32_t> write_{0}; // frames, counted on past the capacity (masked to index)
	std::atomic<uint32_t> read_{0};
	std::atomic<uint32_t> dropped_{0};
	std::atomic<bool> open_{false};
	std::atomic<bool> pushing_{false};
	/// Where frames were dropped: before the frame at write index at, count frames. Its own SPSC queue: the producer
	/// adds a gap with the first period that goes in after it.
	struct Gap {
		uint32_t at;
		uint32_t count;
	};
	static constexpr uint32_t kGaps = 64;
	Gap gaps_[kGaps]{};
	std::atomic<uint32_t> gapWrite_{0};
	std::atomic<uint32_t> gapRead_{0};
	std::atomic<uint32_t> pendingGap_{0}; // the producer's: dropped, not yet in gaps_
};

/// Records the master to WAV files in a folder: the player feeds it (period()), a writer thread of its own (made when
/// a recording starts, SCHED_OTHER whatever thread starts it) writes the file. start(), requestStop(), stop() and
/// shutdown() from any thread but the player's (a mutex of their own); status() from any. Made, it first renames the
/// .part files a crash or power cut left in its folder to WAV files (recoverParts()).
class Recorder : public PeriodSink {
public:
	struct Options {
		std::string folder;
		Files* files = &posixFiles();
		/// The ring between the player and the writer: what the writer may fall behind by before periods drop.
		size_t ringFrames = 4 * kSampleRate;
		WavFile::Options wav{};
		std::function<std::time_t()> now = [] { return std::time(nullptr); };
		/// Where the recordings' lines go (each file's name and length when it stops); stdout if not given.
		std::function<void(std::string const&)> log;
		/// How long the writer sleeps when the ring is empty.
		double pollSeconds = 0.01;
		/// The free room on the folder's disk, or none: then a take runs until a write fails.
		free_room::Reader* room = nullptr;
	};
	struct Status {
		bool recording;
		Stop stopped;     ///< Why the last recording stopped or couldn't be saved (the REC indicator's error), or none
		uint64_t frames;  ///< Written to the file so far, silence for dropped frames included (the last one's, when
		                  ///< stopped)
		uint32_t dropped; ///< Frames lost to a full ring (the disk too slow), in the file as silence
		uint32_t gaps;    ///< Times frames were dropped
		uint64_t lastGapAt; ///< Where in the file the last gap begins, in frames
		/// Seconds of WAV left before the disk is down to the room kept free: in a take counted down with its frames.
		/// Nothing if the free room isn't known.
		std::optional<uint32_t> left;
	};
	struct Result {
		std::string path; ///< "" if no file was made
		uint64_t frames;  ///< Silence for dropped frames included: the file is as long as the time recorded
		uint32_t dropped;
		uint32_t gaps;
		Stop stopped;
	};

	explicit Recorder(Options options);
	~Recorder() override;
	Recorder(Recorder const&) = delete;
	Recorder& operator=(Recorder const&) = delete;

	void period(int32_t const* frames, size_t count) noexcept override { ring_.push(frames, count); }
	/// Starts a file named by recordingName(), making the folder if missing.
	/// False if recording (and no stop asked for), after shutdown(), with under 10 s of room, or if the file can't be made
	/// (status().stopped says so). A take still being finished (a stop asked for, or stopped by itself) is waited for first.
	bool start(std::string_view song = {});
	/// Asks the writer to stop and returns at once: what the player handed on before this goes in the file, which the
	/// writer then finishes and renames (its line logged), and status().recording turns false. Never waits on the disk.
	void requestStop();
	/// requestStop(), then waits until the file is finished. Its result.
	Result stop();
	/// stop(), and no start() after: the engine's own stop.
	Result shutdown();
	/// stop() if recording, else start(). Whether it is recording afterwards.
	bool toggle();
	Status status() const;
	std::string const& folder() const { return options_.folder; }
	/// The name of the file last started (or tried), e.g. DELUQ-20261221-213405.WAV; "" before any.
	std::string name() const;
	/// DELUQ_RECORDINGS if set, else $DELUQ_SHARE/RECORDINGS, else $HOME/deluq-share/RECORDINGS (the SMB share's).
	static std::string folderFromEnvironment();
	/// Each .<name>.WAV.part a crash or power cut left made a WAV file under its own name: its
	/// header's sizes set from its length in whole frames, the rest cut off. A line logged for each. Their paths.
	static std::vector<std::string> recoverParts(Files& files, std::string const& folder,
	                                             std::function<void(std::string const&)> const& log);

private:
	void write();
	bool writeSilence(uint32_t frames);
	void finished();
	std::optional<uint64_t> framesLeft() const;
	void countRoom();
	void say(std::string const& line) const;
	Options options_;
	mutable std::mutex control_; // start(), stop() and name() from more than one thread
	std::string name_;
	bool shutDown_ = false;
	FrameRing ring_;
	WavFile wav_;
	std::vector<int32_t> chunk_;
	std::vector<int32_t> silence_; // zeros, for frames dropped
	std::thread writer_;
	std::atomic<bool> recording_{false};
	std::atomic<bool> stopping_{false};
	std::atomic<Stop> stopped_{Stop::none};
	std::atomic<uint64_t> frames_{0};
	std::atomic<uint32_t> gaps_{0};
	std::atomic<uint64_t> lastGapAt_{0};
	/// Where the take must stop for the room kept free, in its frames; UINT64_MAX if the room isn't known.
	std::atomic<uint64_t> endAt_{UINT64_MAX};
	std::atomic<uint32_t> roomSeen_{0}; ///< The last reading endAt_ has taken in
	uint32_t silenced_ = 0; // the writer's: dropped frames written as silence
	Result result_{};
};

/// HOST_AUDIO_TAP: every frame the card is sent, raw (S32_LE, 4 channels, as before), to a file, through a ring and a
/// writer thread as Recorder's, so the player never waits on the disk. A full ring drops periods (counted).
class RawTap : public PeriodSink {
public:
	explicit RawTap(size_t ringFrames = 4 * kSampleRate);
	~RawTap() override;
	void period(int32_t const* frames, size_t count) noexcept override { ring_.push(frames, count); }
	/// Truncates path and writes to it until stop(). False if it can't be opened.
	bool start(char const* path);
	void stop();
	uint32_t dropped() const { return ring_.dropped(); }

private:
	FrameRing ring_;
	std::vector<int32_t> chunk_;
	std::FILE* file_ = nullptr;
	std::thread writer_;
	std::atomic<bool> stopping_{false};
};

/// The 44-byte header of a WAV file holding dataBytes of 44.1 kHz stereo 24-bit PCM.
void wavHeader(uint8_t (&header)[kWavHeaderBytes], uint32_t dataBytes);

/// SONG-YYYYMMDD-HHMMSS.WAV in local time, or SONG-UNDATED-<seconds since boot>.WAV before 2026.
/// An unnamed song gets DELUQ. Counters above 1 go before .WAV.
std::string recordingName(std::string_view song, std::time_t when, int64_t bootSeconds, int counter);

} // namespace master_record
