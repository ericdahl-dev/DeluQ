// The last value one thread put, for any thread to read whole: what the firmware's thread or the sound card's player says to
// the threads that draw, log and count. Neither side ever waits for the other, nor allocates.
//
// Two copies, written in turn, so the last value put stays whole while the next is written. A writer stopped in the middle of
// a put holds up no reader. A reader starts again only if two puts overtook it in the middle of its copy, and gives up after
// kTries of those. The copies are atomic words, so a read that meets a put is no data race, only thrown away.
//
// For values read in another process, see surface/hdmi_shared.h. For a value that one thread takes from another, once,
// this is the wrong thing. Standard C++ only, no firmware.
#pragma once
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>

namespace latest {

struct NotHeld {
	static void copying(size_t) {}
};

/// Held::copying() is called before each word is copied, either way: for the tests, to stop a thread there.
template <typename T, typename Held = NotHeld>
class Slot {
	static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % sizeof(uint32_t) == 0);
	static_assert(std::atomic<uint32_t>::is_always_lock_free);

public:
	static constexpr int kTries = 64;

	constexpr Slot() = default;
	/// As if this many had been put and then cleared: for the tests.
	constexpr explicit Slot(uint32_t puts) : begun_(puts) {}

	// One thread only, or one after another.

	void put(T const& value) {
		uint32_t const number = (begun_.load(std::memory_order_relaxed) + 1) & kNumber;
		begun_.store(number, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release); // who reads a word of this put sees that it began
		Copy& copy = copies_[number % 2];
		for (size_t i = 0; i < kWords; i++) {
			Held::copying(i);
			uint32_t word;
			std::memcpy(&word, reinterpret_cast<std::byte const*>(&value) + i * sizeof word, sizeof word);
			copy[i].store(word, std::memory_order_relaxed);
		}
		whole_.store(number | kAny, std::memory_order_release);
	}
	/// As before the first put.
	void clear() { whole_.store(0, std::memory_order_release); }

	// Any thread.

	/// The last value put. None before the first, or if each try was overtaken.
	[[nodiscard]] std::optional<T> read() const {
		for (int tries = 0; tries < kTries; tries++) {
			uint32_t const whole = whole_.load(std::memory_order_acquire);
			if (whole == 0) {
				return std::nullopt;
			}
			Copy const& copy = copies_[whole % 2];
			std::array<uint32_t, kWords> words;
			for (size_t i = 0; i < kWords; i++) {
				Held::copying(i);
				words[i] = copy[i].load(std::memory_order_relaxed);
			}
			std::atomic_thread_fence(std::memory_order_acquire); // the words were read before this look at begun_
			// The next put goes to the other copy; only the one after that writes over this one.
			if (((begun_.load(std::memory_order_relaxed) - whole) & kNumber) < 2) {
				return std::bit_cast<T>(words);
			}
		}
		return std::nullopt;
	}
	/// Nothing put, or cleared since.
	[[nodiscard]] bool empty() const { return whole_.load(std::memory_order_acquire) == 0; }

private:
	static constexpr size_t kWords = sizeof(T) / sizeof(uint32_t);
	static constexpr uint32_t kAny = 0x80000000; ///< In whole_: there is one, whatever its number
	static constexpr uint32_t kNumber = kAny - 1;
	using Copy = std::array<std::atomic<uint32_t>, kWords>;

	std::array<Copy, 2> copies_{};   ///< Put number n is in copies_[n % 2]
	std::atomic<uint32_t> begun_{0}; ///< The number of the newest put begun
	std::atomic<uint32_t> whole_{0}; ///< The number of the newest put done, with kAny; 0 for none
};

} // namespace latest
