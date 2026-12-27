// When the ring's periods are taken for a card with longer ones of its own (paced_takes.h), on a card that takes a whole one of
// them at a time, in a time that is the test's.
#include "CppUTest/TestHarness.h"
#include "paced_takes.h"
#include <algorithm>
#include <cstdint>
#include <random>

namespace {
struct Played {
	unsigned underruns = 0;
	int64_t shortest = INT64_MAX; ///< The least time in which a whole ring was taken: from one period to the third after it
};
/// Plays for a minute, with the player up to this late each time it wakes. frames: what a period of the ring is on the card.
Played playedOn(unsigned rate, unsigned period, bool paced, int64_t lateNs) {
	std::mt19937 random(1);
	double const frames = 32. * rate / 44100;
	double const buffer = host_audio::cardBuffer(rate, period);
	double const periodNs = 1e9 * period / rate;
	host_audio::PacedTakes takes;
	Played played;
	double written = 0;
	double startedAt = -1;
	int64_t lastTaken[4] = {};
	unsigned taken = 0;
	for (int64_t now = 0; now < 60'000'000'000;) {
		if (paced) {
			now = std::max(takes.due(), now) + (lateNs > 0 ? int64_t(random() % lateNs) : 0);
		}
		auto const playedAt = [&](int64_t at) { return startedAt < 0 ? 0 : double(int64_t((double(at) - startedAt) / periodNs) + 1) * period; };
		while (buffer - (written - playedAt(now)) < frames) { // no room: until the card's next period
			now = int64_t(startedAt + double(int64_t((double(now) - startedAt) / periodNs) + 1) * periodNs) + 1
			      + (lateNs > 0 ? int64_t(random() % lateNs) : 0);
		}
		takes.taking(now);
		if (playedAt(now) > written) {
			played.underruns++;
			written = playedAt(now);
		}
		if (taken >= 4 + 4 * buffer / 32) { // past the start
			played.shortest = std::min(played.shortest, now - lastTaken[(taken + 1) % 4]);
		}
		lastTaken[taken++ % 4] = now;
		written += frames;
		if (startedAt < 0 && written >= buffer - frames) {
			startedAt = double(now);
		}
		now += 5000; // the copy and the write
	}
	return played;
}
constexpr double kEvenly = 96e9 / 44100; // that time on a card with 32-frame periods
} // namespace

TEST_GROUP(PacedTakes){};

// Whatever the card's periods, up to the longest it is played with, it never runs dry, and the ring is never taken much sooner
// than it plays: 0.85 of its time at the least, 0.75 with each of the player's wakes up to 0.2 ms late.
TEST(PacedTakes, TheEngineHasItsTimeWhateverTheCardsPeriods) {
	for (unsigned const rate : {44100u, 48000u}) {
		for (unsigned const period : {64u, 128u, 256u, 512u, 1024u}) {
			for (int64_t const late : {0, 200'000}) {
				Played const played = playedOn(rate, period, true, late);
				CHECK_EQUAL(0u, played.underruns);
				CHECK_TEXT(double(played.shortest) > kEvenly * (late == 0 ? 0.85 : 0.75),
				           StringFromFormat("%u Hz, %u frames: %lld ns", rate, period, (long long)played.shortest).asCharString());
			}
		}
	}
}

// What it is for: taken as there is room, a card's period of 128 frames is a whole ring gone at once.
TEST(PacedTakes, UnpacedALongPeriodTakesTheRingAtOnce) {
	CHECK(double(playedOn(44100, 128, false, 0).shortest) < kEvenly / 100);
}

TEST(PacedTakes, TheBufferIsAPeriodMoreThanWhatHasToBeUnderWay) {
	CHECK_EQUAL(160u, host_audio::cardBuffer(48000, 32));
	CHECK_EQUAL(192u, host_audio::cardBuffer(44100, 64));
	CHECK_EQUAL(192u, host_audio::cardBuffer(48000, 64));
	CHECK_EQUAL(384u, host_audio::cardBuffer(44100, 128));
	CHECK_EQUAL(3072u, host_audio::cardBuffer(48000, 1024));
}
