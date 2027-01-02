// The engine-late counters' store (engine_late.h): a latest-value slot, and the player's own count.
#include "engine_late.h"
#include "latest_slot.h"
#include <atomic>
#include <optional>

namespace engine_late {
namespace {
latest::Slot<Counts> published;
std::atomic<uint32_t> markCount{0};
std::atomic<uint32_t> lateCount{0}; // the player's; wraps after 2^32 periods (36 days of nothing but late periods)
static_assert(std::atomic<uint32_t>::is_always_lock_free);
} // namespace

void publish(Counts const& counts) {
	published.put(counts);
}

bool read(Counts& counts) {
	std::optional<Counts> const last = published.read();
	if (!last && !published.empty()) {
		return false;
	}
	counts = last.value_or(Counts{}); // nothing published yet: the player's count only
	counts.latePeriods += lateCount.load(std::memory_order_relaxed);
	return true;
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
