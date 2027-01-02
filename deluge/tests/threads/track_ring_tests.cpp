// The track ring (../unit/firmware/track_ring.h): the tracks' frames at the mix's places, whole periods or silence. Then
// on two threads, under ThreadSanitizer.
#include "CppUTest/TestHarness.h"
#include "track_ring.h"
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

using host_audio::TrackRing;
namespace {
/// Frames numbered from first: left n, right -n; the second pair's a million on.
std::vector<int32_t> numbered(int32_t first, uint32_t frames, int32_t on = 0) {
	std::vector<int32_t> samples;
	for (uint32_t i = 0; i < frames; i++) {
		samples.push_back(first + int32_t(i) + on);
		samples.push_back(-(first + int32_t(i) + on));
	}
	return samples;
}
struct Ring {
	std::unique_ptr<TrackRing> ring = std::make_unique<TrackRing>();
	void write(uint32_t place, uint32_t frames, int32_t first) {
		auto const one = numbered(first, frames);
		auto const two = numbered(first, frames, 1000000);
		ring->write(place, frames, {one.data(), two.data()});
	}
	/// The first pair's left sample at this place, or 0 for a period that isn't whole.
	int32_t take(uint32_t place) { return ring->take(place) ? TrackRing::load(ring->pair(0, place)) : 0; }
};
} // namespace

TEST_GROUP(TrackRing){};

TEST(TrackRing, WhatIsWrittenBesideTheMixIsTakenAtTheSamePlace) {
	Ring r;
	r.ring->start(3, 32);
	r.write(32, 96, 1);
	CHECK(r.ring->take(32));
	for (uint32_t i = 0; i < 64; i++) {
		int32_t const n = int32_t(i / 2) + 1;
		int32_t const sign = i % 2 == 0 ? 1 : -1;
		CHECK_EQUAL(sign * n, TrackRing::load(r.ring->pair(0, 32) + i));
		CHECK_EQUAL(sign * (n + 1000000), TrackRing::load(r.ring->pair(1, 32) + i));
		CHECK_EQUAL(0, TrackRing::load(r.ring->pair(2, 32) + i)); // no track
	}
	CHECK_EQUAL(33, r.take(64));
	CHECK_EQUAL(65, r.take(96));
	CHECK_EQUAL(0u, r.ring->late());
}

// The engine's windows end wherever a note starts: a period comes in pieces, over the ring's end too.
TEST(TrackRing, APeriodWrittenInPiecesIsWholeWithItsLastFrame) {
	Ring r;
	r.ring->start(2, 96);
	r.write(96, 5, 1);
	r.write(101, 40, 6); // on into the next lap
	CHECK_EQUAL(1, r.take(96));
	r.write(13, 18, 46);
	CHECK_EQUAL(0, r.take(0)); // one frame short
	CHECK_EQUAL(1u, r.ring->late());
}

// A period the engine doesn't get to is silent, and doesn't play the lap before again; and once the engine is back, what
// it writes there plays when the player comes to it next, as the mix does.
TEST(TrackRing, AnEngineThatIsLateIsSilentAndThenInStepAgain) {
	Ring r;
	r.ring->start(2, 0);
	r.write(0, 128, 1);
	for (uint32_t place = 0; place < 128; place += 32) {
		CHECK_EQUAL(int32_t(place) + 1, r.take(place));
	}
	CHECK_EQUAL(0, r.take(0));
	CHECK_EQUAL(0, r.take(32));
	CHECK_EQUAL(2u, r.ring->late());
	r.write(0, 128, 129); // from where it was
	CHECK_EQUAL(193, r.take(64));
	CHECK_EQUAL(225, r.take(96));
	CHECK_EQUAL(129, r.take(0));
	CHECK_EQUAL(161, r.take(32));
}

// Another card, with other pairs: what was left in the ring for the last one never plays.
TEST(TrackRing, AnotherCardStartsWithAnEmptyRing) {
	Ring r;
	r.ring->start(8, 0);
	r.write(0, 128, 1);
	CHECK_EQUAL(1, r.take(0));
	r.ring->start(2, 32);
	CHECK_EQUAL(2u, r.ring->pairs());
	for (uint32_t place = 32; place < 128; place += 32) {
		CHECK_EQUAL(0, r.take(place));
	}
	CHECK_EQUAL(0u, r.ring->late());
	r.write(0, 32, 500);
	CHECK_EQUAL(500, r.take(0));
	r.ring->start(20, 32);
	CHECK_EQUAL(TrackRing::kMaxPairs, r.ring->pairs());
}

// The engine and the player each on a thread, the engine sometimes too late, with a mix beside the tracks as the Codec
// ring has it: written just before them, and marked by the player as it is taken. Whenever a period of both is whole,
// they are the same frames.
TEST(TrackRing, OnTwoThreadsTheTracksAreTheMixsFrames) {
	auto const ring = std::make_unique<TrackRing>();
	ring->start(2, 0);
	constexpr uint32_t kPeriods = 20000;
	std::array<std::atomic<int32_t>, 128> mix{}; // 0: taken, and not written since
	std::atomic<uint32_t> player{0};             // its place, moved on once it has taken a period
	std::atomic<bool> done{false};
	std::thread engine([&] {
		uint32_t place = 0;
		int32_t next = 1;
		uint32_t piece = 1;
		while (!done.load(std::memory_order_relaxed)) {
			uint32_t const room = (player.load(std::memory_order_acquire) - place) % 128; // as the engine finds it
			piece = piece % 37 + 1;
			uint32_t const n = piece < room ? piece : room;
			if (n == 0) {
				std::this_thread::yield();
				continue;
			}
			for (uint32_t i = 0; i < n; i++) {
				mix[(place + i) % 128].store(next + int32_t(i), std::memory_order_relaxed);
			}
			auto const one = numbered(next, n);
			auto const two = numbered(next, n, 1000000);
			ring->write(place, n, {one.data(), two.data()});
			place = (place + n) % 128;
			next += int32_t(n);
		}
	});
	uint32_t compared = 0;
	uint32_t wrong = 0;
	uint32_t silent = 0; // since the first whole one
	bool begun = false;
	for (uint32_t period = 0; period < kPeriods; period++) {
		if (period % 64 != 0) { // else at once, whether the engine is there or not
			std::this_thread::sleep_for(std::chrono::microseconds(5));
		}
		uint32_t const place = period * 32 % 128;
		std::array<int32_t, 32> mixed{};
		bool mixWhole = true;
		for (uint32_t i = 0; i < 32; i++) {
			mixed[i] = mix[place + i].exchange(0, std::memory_order_relaxed);
			mixWhole = mixWhole && mixed[i] != 0;
		}
		bool const whole = ring->take(place);
		begun = begun || whole;
		silent += begun && !whole ? 1 : 0;
		if (whole && mixWhole) {
			compared++;
			for (uint32_t i = 0; i < 32; i++) {
				wrong += TrackRing::load(ring->pair(0, place) + i * 2) != mixed[i] ? 1 : 0;
				wrong += TrackRing::load(ring->pair(1, place) + i * 2 + 1) != -(mixed[i] + 1000000) ? 1 : 0;
			}
		}
		player.store((place + 32) % 128, std::memory_order_release);
	}
	done = true;
	engine.join();
	CHECK_EQUAL(0u, wrong);
	CHECK(compared > kPeriods / 10);
	CHECK_EQUAL(silent, ring->late());
}

/// Not to be merged: a data race on purpose, to see CI's "Thread tests" step turn red. No check in it can fail.
TEST(TrackRing, ARaceOnPurpose) {
	int shared = 0;
	std::thread other([&] {
		for (int i = 0; i < 100000; i++) {
			shared++;
		}
	});
	for (int i = 0; i < 100000; i++) {
		shared++;
	}
	other.join();
	CHECK(shared > 0);
}
