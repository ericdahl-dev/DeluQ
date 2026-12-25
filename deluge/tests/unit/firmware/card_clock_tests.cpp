// The card clock (card_clock.h) on a made-up sound card, whose true time is known: a crystal that is off, a player that
// asks late, periods that stop and then come in a bunch, underruns, and another card.
#include "CppUTest/TestHarness.h"
#include "card_clock.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

using host_audio::CardClock;
using host_audio::CardLine;

namespace {
constexpr double kPeriod = 32;
constexpr double kPeriodNs = kPeriod * CardLine::kNominalNs;
constexpr double kMicroframeNs = 125e3;

/// A USB card as Linux plays it (sound/usb/pcm.c, 7.0). A transfer ends on one of the bus's 8 microframes a millisecond,
/// and the next is sent at once; the player is woken by that, gives it a period, and every fourth time asks what the card
/// has played. The driver answers with what it had at that transfer, and 44 frames more for each millisecond tick of the
/// bus since, however short a time ago the transfer was.
class MadeUpCard {
public:
	/// wakeUs: how long after a transfer the player asks, on average; now and then it is much longer.
	explicit MadeUpCard(double ppm, double wakeUs = 40) : nsPerFrame_(CardLine::kNominalNs / (1 + ppm * 1e-6)), wake_(1 / wakeUs) {}

	void play(double seconds) {
		double const until = now_ + seconds * 1e9;
		while (now_ < until) {
			played_ += 32;
			double const ended = std::ceil(heardAt((double)played_) / kMicroframeNs) * kMicroframeNs;
			double const sent = std::max(ended, stalledUntil_) + 10e3;
			now_ = std::max(now_, sent);
			if (++periods_ % 4 == 0) {
				double const asked = now_ + 15e3 + wake_(random_) * 1e3 + (jitter && late_(random_) < 0.5 ? late_(random_) * kPeriodNs : 0);
				double const ticks = std::floor(asked / 1e6) - std::floor(sent / 1e6);
				early += ticks > 0 && asked - sent < 0.5e6;
				clock.read(played_ + (uint64_t)(ticks * 44), (int64_t)asked);
			}
		}
	}
	bool jitter = false; ///< Half the readings up to a period later still
	int early = 0;       ///< Readings told a millisecond more than was played, near enough
	/// The card says nothing for this long, and plays on.
	void stall(double seconds) { stalledUntil_ = now_ + seconds * 1e9; }
	/// It runs dry, and starts again after this long.
	void underrun(double seconds) {
		now_ = std::max(now_, heardAt((double)played_)) + seconds * 1e9;
		startNs_ = now_;
		startFrame_ = (double)played_;
		clock.interrupted();
	}
	/// The true time a frame is heard.
	[[nodiscard]] double heardAt(double frame) const { return startNs_ + (frame - startFrame_) * nsPerFrame_; }
	/// How far off the line is for the frame it has just played, in microseconds: later is above 0.
	[[nodiscard]] double error() const {
		CardLine line;
		CHECK(clock.line(line));
		return ((double)line.heardAt(played_) - heardAt((double)played_)) / 1000;
	}
	[[nodiscard]] CardLine line() const {
		CardLine line;
		CHECK(clock.line(line));
		return line;
	}
	CardClock clock;

private:
	double nsPerFrame_;
	double startNs_ = 5e12;
	double startFrame_ = 96;
	double now_ = startNs_;
	double stalledUntil_ = 0;
	uint64_t played_ = 96;
	int periods_ = 0;
	std::mt19937 random_{1};
	std::uniform_real_distribution<double> late_{0, 1};
	std::exponential_distribution<double> wake_;
};
} // namespace

TEST_GROUP(CardClock){};

TEST(CardClock, KnowsNothingUntilTheCardHasPlayedAMoment) {
	MadeUpCard card(50);
	CardLine line;
	CHECK_FALSE(card.clock.line(line));
	card.play(0.02);
	CHECK_FALSE(card.clock.line(line));
	card.play(0.1);
	CHECK(card.clock.line(line));
	CHECK_FALSE(line.rateKnown);
	DOUBLES_EQUAL(0, card.error(), 1000);
}

// Two crystals 50 parts in a million apart, either way: the rate to 5 of those within 10 s and to 1 within 30, and the time
// a frame is heard to a quarter of a millisecond, for as long as it plays.
TEST(CardClock, FindsTheCrystalsDriftAndHoldsTheTime) {
	for (double const ppm : {50.0, -50.0, 0.0}) {
		MadeUpCard card(ppm);
		card.play(10);
		CHECK(card.line().rateKnown);
		DOUBLES_EQUAL(ppm, card.line().ppm(), 5);
		card.play(20);
		for (int minute = 0; minute < 10; minute++) {
			card.play(60);
			DOUBLES_EQUAL(ppm, card.line().ppm(), 1);
			DOUBLES_EQUAL(0, card.error(), 250);
		}
	}
}

// Readings a millisecond early, few or many by how soon the player asks: 1 in 80 on the board. With the earliest reading of
// each block in place of the middle one, a steady crystal was told as anything from -9 to 19 parts in a million.
TEST(CardClock, EarlyReadingsMoveNothing) {
	for (double const wakeUs : {20.0, 40.0, 60.0, 80.0, 120.0}) {
		MadeUpCard card(8, wakeUs);
		card.play(30);
		double least = 1e9;
		double most = -1e9;
		for (int i = 0; i < 60; i++) {
			card.play(30);
			DOUBLES_EQUAL(8, card.line().ppm(), 1);
			least = std::min(least, card.error());
			most = std::max(most, card.error());
		}
		CHECK(card.early > 100);
		CHECK(most - least < 20); // microseconds
	}
}

// Half the readings asked for up to a period late: what the line says of one frame hardly moves from one look to the next.
TEST(CardClock, JitterOfAPeriodDoesntMoveIt) {
	MadeUpCard card(50);
	card.jitter = true;
	card.play(30);
	double before = card.error();
	double most = 0;
	for (int i = 0; i < 300; i++) {
		card.play(0.1);
		double const now = card.error();
		most = std::max(most, std::abs(now - before));
		before = now;
	}
	CHECK(most < 20); // microseconds
}

// The card's periods stop for 2.8 ms, then come at once: the UNO Q's do, about every 5 minutes. Here 3 times a second.
TEST(CardClock, AStallMovesNothing) {
	MadeUpCard card(50);
	card.play(30);
	for (int i = 0; i < 90; i++) {
		card.stall(0.0028);
		card.play(0.33);
		DOUBLES_EQUAL(0, card.error(), 250);
	}
	DOUBLES_EQUAL(50, card.line().ppm(), 1);
}

// After an underrun the frames come later by however long it took: nothing is said until that is known again, a tenth of
// a second on, and the drift is remembered.
TEST(CardClock, AnUnderrunMovesTheTimeAndNotTheRate) {
	MadeUpCard card(-80);
	card.play(30);
	card.underrun(0.0071);
	CardLine line;
	CHECK_FALSE(card.clock.line(line));
	card.play(0.1);
	DOUBLES_EQUAL(-80, card.line().ppm(), 1);
	CHECK(card.line().rateKnown);
	DOUBLES_EQUAL(0, card.error(), 500);
	card.play(10);
	DOUBLES_EQUAL(0, card.error(), 250);
	DOUBLES_EQUAL(-80, card.line().ppm(), 5);
}

// Another card, or the same one plugged in again: its own crystal, and frames counted from elsewhere.
TEST(CardClock, AnotherCardStartsAfresh) {
	MadeUpCard first(50);
	first.play(30);
	MadeUpCard second(-20);
	first.clock.start();
	CardLine line;
	CHECK_FALSE(first.clock.line(line));
	second.play(0.1);
	CHECK_FALSE(second.line().rateKnown);
	DOUBLES_EQUAL(0, second.line().ppm(), 0.001);
	second.play(30);
	DOUBLES_EQUAL(-20, second.line().ppm(), 1);
}

// Time lost with no word of an underrun: the line steps to the new place within a block or two, and keeps the rate.
TEST(CardClock, AStepNobodyToldOfIsNoticed) {
	CardClock clock;
	double const rate = CardLine::kNominalNs * (1 - 30e-6);
	int64_t lost = 0;
	uint64_t frame = 0;
	auto const play = [&](int readings) {
		for (int i = 0; i < readings; i++, frame += 128) {
			clock.read(frame, (int64_t)std::llround((double)frame * rate) + lost);
		}
	};
	play(CardClock::kSkipped + 64 * CardClock::kBlockReadings);
	lost = 8'000'000;
	play(2 * CardClock::kBlockReadings);
	CardLine line;
	CHECK(clock.line(line));
	DOUBLES_EQUAL((double)frame * rate + 8e6, (double)line.heardAt(frame), 50'000);
	DOUBLES_EQUAL(30, line.ppm(), 1);
}

// An interface that runs at another rate than it was asked for (host_audio::wrongRate()): the line follows that too.
TEST(CardClock, ACardAtAnotherRateIsFollowed) {
	MadeUpCard card((48000 / 44100.0 - 1) * 1e6);
	card.play(30);
	DOUBLES_EQUAL(0, card.error(), 250);
}
