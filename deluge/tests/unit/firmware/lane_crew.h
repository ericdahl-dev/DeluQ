// A crew of threads that shares out a few microseconds' work at a time: run() hands out `count` pieces, the calling thread
// takes pieces too, and it returns when all are done. For the voices' lanes (voice_lanes.h), and knows nothing of them,
// so that it can be tested by itself, 64-bit, under the thread sanitizer (lane_crew_tests.cpp).
//
// - The caller never waits for a helper that hasn't begun: with every helper asleep or held up it does all of it.
//   It waits only for the pieces helpers have taken, at most one each.
// - A piece is run once, on one lane. What the caller wrote before run() every piece sees; what the pieces wrote the
//   caller sees after it.
// - Helpers spin for a short while after a piece (kSpinNs), then sleep until the next run() wakes them.
// set() and run() are the one calling thread's.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <pthread.h>

class LaneCrew {
public:
	static constexpr int kMostLanes = 4;
	static constexpr int kMostPieces = 255;
	/// A helper's spin after its last piece, before it sleeps.
	static constexpr long kSpinNs = 50'000;
	using Piece = void (*)(void* context, int lane, int index);
	/// Called on each helper when it starts and each time it wakes: for its priority.
	using Woken = void (*)(int lane);

	explicit LaneCrew(Woken woken = nullptr) : woken_(woken) {}
	~LaneCrew() { set(1); }
	LaneCrew(LaneCrew const&) = delete;
	LaneCrew& operator=(LaneCrew const&) = delete;

	/// Lanes, the caller's (0) included: lanes - 1 helpers are started, or the crew is let go. @return how many there are,
	/// fewer if a thread couldn't be started.
	int set(int lanes);
	[[nodiscard]] int lanes() const { return lanes_; }

	/// Every index below count, once each, on some lane.
	/// @return how long the caller waited for helpers after its own last piece, in nanoseconds
	long run(int count, Piece piece, void* context);
	/// How long helpers have spun with nothing to take, all of them together, since the start: CPU time that did nothing.
	[[nodiscard]] uint64_t spunUs() const { return spunUs_.load(std::memory_order_relaxed); }

private:
	struct Helper {
		LaneCrew* crew;
		int lane;
		pthread_t thread;
	};
	static void* helperMain(void* helper);
	void help(int lane);
	bool takePieces(int lane);
	long futex(int operation, uint32_t value);

	/// What there is to take: the run's number (16 bits), its pieces (8) and those taken (8). One word, so that a helper
	/// which slept through a run can't take a piece of the next by the last one's count.
	alignas(64) std::atomic<uint32_t> offer_{0};
	alignas(64) std::atomic<uint32_t> finished_{0};
	alignas(64) std::atomic<uint32_t> asleep_{0};
	std::atomic<bool> stopping_{false};
	std::atomic<uint32_t> spunUs_{0};
	Piece piece_ = nullptr;
	void* context_ = nullptr;
	Woken woken_;
	int lanes_ = 1;
	std::array<Helper, kMostLanes> helpers_{};
};
