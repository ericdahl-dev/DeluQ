// The null card (null_card.h) on the Codec ring's player, in real time: what holds however late a busy machine runs a
// thread. VoiceBenchTests and ThreadTests (under ThreadSanitizer) both run it.
#include "CppUTest/TestHarness.h"
#include "master_record.h"
#include "null_card.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}

namespace {
using Clock = std::chrono::steady_clock;
constexpr double kPeriodSeconds = host_audio::Period::kFrames / 44100.0;

size_t periods() {
	return host_audio::getStats().periods;
}
double since(Clock::time_point start) {
	return std::chrono::duration<double>(Clock::now() - start).count();
}
/// Plays until the card has taken this many periods, calling each() meanwhile; at most a minute.
template <typename Each>
void playPeriods(size_t count, Each each) {
	auto const start = Clock::now();
	while (periods() < count && since(start) < 60) {
		each();
	}
	CHECK(periods() >= count);
}
/// The null card, which stops the player before it goes.
struct Card : host_audio::NullCard {
	using NullCard::NullCard;
	~Card() override { host_audio::stop(); }
};
void aMoment() {
	std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
} // namespace

TEST_GROUP(NullCard) {
	void teardown() override { host_audio::setSink(nullptr); }
};

// Never early, on a second start too, which owes nothing for the time between.
TEST(NullCard, TakesPeriodsAtTheCardsPace) {
	Card card;
	for (int start = 0; start < 2; start++) {
		auto const started = Clock::now();
		CHECK(host_audio::startOn(card));
		playPeriods(100, aMoment);
		size_t const taken = periods();
		double const due = since(started) / kPeriodSeconds;
		std::printf("\nnull card: %zu periods taken, %.1f due\n", taken, due);
		CHECK((double)taken <= due + 1);
		host_audio::stop();
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
}

// A period leaves the ring when its time comes, and is played from then: the engine has until then to render it. Here
// the test writes the time into the whole ring again and again, and a sink reads how old the freshest period was when
// the card had taken it: a card that took the period and then waited would make each at least a period old.
TEST(NullCard, LeavesAPeriodInTheRingUntilItsTimeComes) {
	static auto const start = Clock::now();
	auto const microseconds = [] { return (int32_t)(since(start) * 1e6); };
	struct Ages : master_record::PeriodSink {
		void period(int32_t const* frames, size_t /*count*/) noexcept override {
			youngest = std::min(youngest, (int32_t)(since(start) * 1e6) - (frames[0] >> 8));
		}
		int32_t youngest = INT32_MAX;
	} ages;
	Card card;
	host_audio::setSink(&ages);
	CHECK(host_audio::startOn(card));
	playPeriods(200, [&] {
		int32_t const stamp = microseconds() << 8; // as the engine's samples, whose low byte is 0
		for (int32_t* sample = getTxBufferStart(); sample != getTxBufferEnd(); sample++) {
			__atomic_store_n(sample, stamp, __ATOMIC_RELAXED);
		}
	});
	host_audio::stop();
	std::printf("\nnull card: the freshest period %d us old\n", (int)ages.youngest);
	CHECK(ages.youngest < 1e6 * kPeriodSeconds / 2);
}

// Held up, it says so, and takes what came due meanwhile at once: a sound card's clock doesn't wait.
TEST(NullCard, CountsItsLateWakeUpsAndCatchesUp) {
	struct Hold : master_record::PeriodSink {
		void period(int32_t const* /*frames*/, size_t /*count*/) noexcept override {
			if (!held) {
				held = true;
				std::this_thread::sleep_for(std::chrono::milliseconds(20)); // 27 periods
			}
		}
		bool held = false;
	} hold;
	Card card;
	host_audio::setSink(&hold);
	CHECK(host_audio::startOn(card));
	playPeriods(40, aMoment);
	host_audio::stop();
	CHECK(card.lateWakeUps() >= 27);
}

TEST(NullCard, PinsThePlayersThreadWhenAsked) {
	Card pinned(0);
	CHECK(host_audio::startOn(pinned));
	playPeriods(1, aMoment);
	host_audio::stop();
	CHECK(pinned.pinned());
	Card free;
	CHECK(host_audio::startOn(free));
	playPeriods(1, aMoment);
	CHECK_FALSE(free.pinned());
}
