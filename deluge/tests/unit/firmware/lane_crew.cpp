#include "lane_crew.h"
#include <algorithm>
#include <ctime>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {
constexpr uint32_t runOf(uint32_t o) { return o >> 16; }
constexpr uint32_t piecesOf(uint32_t o) { return (o >> 8) & 0xFF; }
constexpr uint32_t takenOf(uint32_t o) { return o & 0xFF; }
constexpr uint32_t nextRun(uint32_t o, uint32_t pieces) { return ((runOf(o) + 1) & 0xFFFF) << 16 | pieces << 8; }

void relax() {
#if defined(__arm__) || defined(__aarch64__)
	__asm__ volatile("yield");
#else
	__builtin_ia32_pause();
#endif
}
/// Nanoseconds since `start`, for less than a second: 32 bits hold them.
long sinceNs(timespec const& start) {
	timespec t{};
	clock_gettime(CLOCK_MONOTONIC, &t);
	auto const seconds = t.tv_sec - start.tv_sec;
	return seconds > 1 ? 1'000'000'000 : static_cast<long>(seconds) * 1'000'000'000 + (t.tv_nsec - start.tv_nsec);
}
timespec now() {
	timespec t{};
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t;
}
} // namespace

long LaneCrew::futex(int operation, uint32_t value) {
	static_assert(sizeof(std::atomic<uint32_t>) == 4 && std::atomic<uint32_t>::is_always_lock_free);
	return syscall(SYS_futex, &offer_, operation | FUTEX_PRIVATE_FLAG, value, nullptr, nullptr, 0);
}

bool LaneCrew::takePieces(int lane) {
	bool any = false;
	uint32_t o = offer_.load(std::memory_order_acquire);
	while (takenOf(o) < piecesOf(o)) {
		if (!offer_.compare_exchange_weak(o, o + 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
			continue;
		}
		// Taken: this run can't end before the piece does, so piece_ and context_ are its own.
		piece_(context_, lane, static_cast<int>(takenOf(o)));
		any = true;
		finished_.fetch_add(1, std::memory_order_release);
		o = offer_.load(std::memory_order_acquire);
	}
	return any;
}

long LaneCrew::run(int count, Piece piece, void* context) {
	piece_ = piece;
	context_ = context;
	finished_.store(0, std::memory_order_relaxed);
	// seq_cst against asleep_: either a helper going to sleep sees the new offer, or this sees it asleep.
	offer_.store(nextRun(offer_.load(std::memory_order_relaxed), static_cast<uint32_t>(count)), std::memory_order_seq_cst);
	if (asleep_.load(std::memory_order_seq_cst) != 0) {
		futex(FUTEX_WAKE, kMostLanes);
	}
	takePieces(0);
	if (finished_.load(std::memory_order_acquire) == static_cast<uint32_t>(count)) {
		return 0;
	}
	timespec const start = now();
	while (finished_.load(std::memory_order_acquire) != static_cast<uint32_t>(count)) {
		for (int i = 0; i < 16; i++) {
			relax();
		}
	}
	return sinceNs(start);
}

void LaneCrew::help(int lane) {
	if (woken_ != nullptr) {
		woken_(lane);
	}
	timespec idleSince = now();
	long spun = 0;
	while (!stopping_.load(std::memory_order_acquire)) {
		long const idle = sinceNs(idleSince);
		if (takePieces(lane)) {
			spun += idle;
			idleSince = now();
			continue;
		}
		uint32_t const o = offer_.load(std::memory_order_seq_cst);
		if (takenOf(o) < piecesOf(o)) {
			continue;
		}
		if (idle > kSpinNs) {
			spunUs_.fetch_add(static_cast<uint32_t>((spun + idle) / 1000), std::memory_order_relaxed);
			spun = 0;
			asleep_.fetch_add(1, std::memory_order_seq_cst);
			futex(FUTEX_WAIT, o); // returns at once if the offer has changed since
			asleep_.fetch_sub(1, std::memory_order_seq_cst);
			if (woken_ != nullptr) {
				woken_(lane);
			}
			idleSince = now();
			continue;
		}
		for (int i = 0; i < 32 && offer_.load(std::memory_order_relaxed) == o; i++) {
			relax();
		}
	}
}
void* LaneCrew::helperMain(void* helper) {
	auto const* const self = static_cast<Helper const*>(helper);
	pthread_setname_np(pthread_self(), "voice lane");
	self->crew->help(self->lane);
	return nullptr;
}

int LaneCrew::set(int lanes) {
	lanes = std::clamp(lanes, 1, kMostLanes);
	stopping_.store(true, std::memory_order_release);
	offer_.store(nextRun(offer_.load(std::memory_order_relaxed), 0), std::memory_order_seq_cst);
	futex(FUTEX_WAKE, kMostLanes);
	for (int l = 1; l < lanes_; l++) {
		pthread_join(helpers_[l].thread, nullptr);
	}
	stopping_ = false;
	lanes_ = 1;
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	pthread_attr_setstacksize(&attributes, 1 << 20);
	while (lanes_ < lanes) {
		helpers_[lanes_] = {.crew = this, .lane = lanes_, .thread = {}};
		if (pthread_create(&helpers_[lanes_].thread, &attributes, &helperMain, &helpers_[lanes_]) != 0) {
			break;
		}
		lanes_++;
	}
	pthread_attr_destroy(&attributes);
	return lanes_;
}
