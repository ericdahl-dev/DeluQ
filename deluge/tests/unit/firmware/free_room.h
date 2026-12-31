// The room for WAV takes on the disk that holds their folder (docs/ux/disk-low.md): read by a thread of its own, an
// ordinary one, so that a disk that answers slowly holds up neither the audio nor the firmware nor the Push. The
// numbers every screen and the recorder go by are here too. No firmware headers: SurfaceTests builds it as it is.
#pragma once
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace free_room {

/// A second of WAV: 44.1 kHz, stereo, 24 bits.
constexpr uint32_t kBytesPerSecond = 44100 * 6;
/// Never recorded into: a take stops before it, so that its file can be finished and the songs, settings and logs on
/// the same disk can still be written.
constexpr uint64_t kReserveBytes = 32'000'000;
constexpr uint32_t kLowSeconds = 600;       ///< Low from here down
constexpr uint32_t kRoomAgainSeconds = 720; ///< Low ends only here, so that it doesn't come and go
constexpr uint32_t kFullSeconds = 10;       ///< Full under this: no take starts
constexpr uint32_t kLastMinuteSeconds = 60; ///< The last minute of a take, under this
/// In a take, a reading makes the time left longer only if by this much (somebody deleted files): it never jitters up.
constexpr uint32_t kRaiseSeconds = 60;

/// The bytes a take may still write with so many free.
constexpr uint64_t forTakes(uint64_t freeBytes) {
	return freeBytes > kReserveBytes ? freeBytes - kReserveBytes : 0;
}
/// Whole seconds of WAV left with so many bytes free.
constexpr uint32_t secondsLeft(uint64_t freeBytes) {
	uint64_t const seconds = forTakes(freeBytes) / kBytesPerSecond;
	return seconds < UINT32_MAX ? (uint32_t)seconds : UINT32_MAX;
}

enum class Level : uint8_t { room, low, full };
/// The level at so many seconds left, after was.
constexpr Level levelAfter(Level was, uint32_t left) {
	if (left < kFullSeconds) {
		return Level::full;
	}
	if (left <= kLowSeconds || (was != Level::room && left < kRoomAgainSeconds)) {
		return Level::low;
	}
	return Level::room;
}

/// The bytes free on the disk that holds folder, or its nearest parent that exists; nothing if it can't be read.
std::optional<uint64_t> freeBytes(std::string const& folder);

/// Reads the free room every few seconds, and when asked to, on its thread.
class Reader {
public:
	struct Options {
		std::string folder;
		std::function<std::optional<uint64_t>(std::string const&)> read = freeBytes;
		double everySeconds = 5;
		/// Told once when the room can't be read, until it can be again.
		std::function<void(std::string const&)> log;
	};
	struct Reading {
		uint32_t number = 0;               ///< Counts up with each; 0: none yet
		std::optional<uint64_t> freeBytes; ///< Nothing if it couldn't be read
	};
	explicit Reader(Options options);
	~Reader();
	Reader(Reader const&) = delete;
	Reader& operator=(Reader const&) = delete;
	/// The last reading. Never waits for the disk.
	Reading last() const;
	/// Asks for a reading now (a take or an export has ended), and returns at once.
	void look();

private:
	void run();
	Options options_;
	mutable std::mutex mutex_; // never held while the disk is read
	std::condition_variable wake_;
	Reading last_;
	bool look_ = false;
	bool stop_ = false;
	std::thread thread_;
};

} // namespace free_room
