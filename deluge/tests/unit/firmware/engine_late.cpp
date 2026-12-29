// The engine-late counters' store (engine_late.h): a sequence lock over the counts in words, as engine_status's.
#include "engine_late.h"
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <tuple>
#include <type_traits>

namespace engine_late {
namespace {
static_assert(std::is_trivially_copyable_v<Counts> && sizeof(Counts) % sizeof(uint32_t) == 0);
using Words = std::array<uint32_t, sizeof(Counts) / sizeof(uint32_t)>;
// Odd while being written, 0 before anything is. Each word a relaxed atomic, so a read that meets a write is no data
// race, only thrown away.
std::atomic<uint32_t> sequence{0};
std::array<std::atomic<uint32_t>, std::tuple_size_v<Words>> published{};
std::atomic<uint32_t> markCount{0};
std::atomic<uint32_t> lateCount{0}; // the player's; wraps after 2^32 periods (36 days of nothing but late periods)
// A read that meets a write tries again, this many times at most: a publish is a copy of a few dozen words.
constexpr int kTries = 64;
static_assert(std::atomic<uint32_t>::is_always_lock_free);
} // namespace

void publish(Counts const& counts) {
	Words const words = std::bit_cast<Words>(counts);
	uint32_t at = sequence.load(std::memory_order_relaxed);
	if (at + 2 == 0) { // after 2^31 publishes: never back to 0, which says nothing was ever published
		at = 2;
	}
	sequence.store(at + 1, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release);
	for (size_t i = 0; i < words.size(); i++) {
		published[i].store(words[i], std::memory_order_relaxed);
	}
	sequence.store(at + 2, std::memory_order_release);
}

bool read(Counts& counts) {
	for (int tries = 0; tries < kTries; tries++) {
		uint32_t const before = sequence.load(std::memory_order_acquire);
		if (before == 0) { // nothing published yet: the player's count only
			counts = Counts{};
			counts.latePeriods = lateCount.load(std::memory_order_relaxed);
			return true;
		}
		if (before & 1) {
			continue;
		}
		Words words;
		for (size_t i = 0; i < words.size(); i++) {
			words[i] = published[i].load(std::memory_order_relaxed);
		}
		std::atomic_thread_fence(std::memory_order_acquire);
		if (sequence.load(std::memory_order_relaxed) == before) {
			counts = std::bit_cast<Counts>(words);
			counts.latePeriods += lateCount.load(std::memory_order_relaxed);
			return true;
		}
	}
	return false;
}

void mark() {
	markCount.fetch_add(1, std::memory_order_relaxed);
}

uint32_t marks() {
	return markCount.load(std::memory_order_relaxed);
}

void periodPlayedLate() {
	lateCount.fetch_add(1, std::memory_order_relaxed);
}

uint32_t periodsPlayedLate() {
	return lateCount.load(std::memory_order_relaxed);
}

} // namespace engine_late
