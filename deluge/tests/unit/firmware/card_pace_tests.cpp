// The sound card's pace (card_pace.h): what is told as wrong, how soon, and what a card that is well never sets off. The
// time is the test's; the figures of the 96-frame buffer are the board's (39,757 frames a second, 2026-12-26).
#include "CppUTest/TestHarness.h"
#include "card_pace.h"

namespace {
/// A card that takes periods of 32 frames at a rate, and its pace asked for every 20 ms, as the main loop's slices do.
struct PlayingCard {
	host_audio::CardPace pace;
	double seconds = 0;
	double frames = 0;
	uint64_t underruns = 0;
	explicit PlayingCard(unsigned openedAt = 44100) { pace.start(openedAt, 32); }
	void read() { pace.read(int64_t(seconds * 1e9), uint64_t(frames / 32), underruns); }
	/// Plays on for this long; bunch: a reading sees the periods in bunches of this many frames.
	void play(double rate, double forSeconds, double bunch = 32) {
		for (double const until = seconds + forSeconds; seconds < until;) {
			seconds += 0.02;
			frames += rate * 0.02;
			pace.read(int64_t(seconds * 1e9), uint64_t(frames / bunch) * uint64_t(bunch / 32), underruns);
		}
	}
	/// Its buffer and what is under way in USB, taken at once.
	void fill() {
		frames += 256;
		read();
	}
	bool well() const { return pace.offPpm() == 0 && pace.otherRate() == 0; }
};
} // namespace

TEST_GROUP(CardPace){};

// What the board did all day: known within half a minute, and as far off as it was.
TEST(CardPace, ACardThatTakesATenthTooLittleIsOff) {
	PlayingCard card;
	card.fill();
	card.play(39757, 19);
	CHECK(card.well()); // one stretch proves nothing
	card.play(39757, 3);
	DOUBLES_EQUAL(-98480, card.pace.offPpm(), 700);
	CHECK_EQUAL(0u, card.pace.otherRate());
	card.play(39757, 60);
	DOUBLES_EQUAL(-98480, card.pace.offPpm(), 700);
	card.play(44100, 21);
	CHECK(card.well());
}

TEST(CardPace, ACardAtAnotherOfAnInterfacesRatesIsKnownInASecond) {
	for (unsigned const rate : {48000u, 88200u, 96000u}) {
		PlayingCard card;
		card.fill();
		card.play(rate, 2.2);
		CHECK_EQUAL(rate, card.pace.otherRate());
		card.play(rate, 60);
		CHECK_EQUAL(0, card.pace.offPpm()); // said once, as the rate it is
	}
	PlayingCard at48(48000); // opened at 48 and there
	at48.fill();
	at48.play(48000, 60);
	CHECK(at48.well());
}

// The furthest a clock on USB may be off, with a start's filling on top and the periods seen four at a time.
TEST(CardPace, ACardThatIsWellIsNeverOff) {
	for (double const ppm : {-2500., -500., -10., 0., 10., 500., 2300.}) {
		PlayingCard card;
		card.fill();
		for (int i = 0; i < 300; i++) {
			card.play(44100 * (1 + ppm * 1e-6), 1, 128);
			CHECK_TEXT(card.well(), "a card that is well was called off");
		}
	}
}

// A stall: nothing taken for as long as a card may say nothing before it is given up (half a second), then on.
TEST(CardPace, AStallIsNotAPace) {
	PlayingCard card;
	card.fill();
	for (int i = 0; i < 20; i++) {
		card.play(44100, 21.3);
		CHECK(card.well());
		card.play(0, 0.5);
		CHECK(card.well());
	}
}

// At 48 kHz a stall of 80 ms makes a second's worth 44,160: that isn't an interface at 44.1, which is one every second.
TEST(CardPace, AStallAt48IsNot44) {
	PlayingCard card(48000);
	card.fill();
	for (int i = 0; i < 20; i++) {
		card.play(48000, 21.3);
		CHECK(card.well());
		card.play(0, 0.08);
		CHECK(card.well());
	}
	card.play(44100, 3.2);
	CHECK_EQUAL(44100u, card.pace.otherRate());
	card.play(48000, 2.2);
	CHECK_EQUAL(0u, card.pace.otherRate());
}

// Underruns, each with the card filled again after: the count of those says it, not the pace.
TEST(CardPace, AStretchWithAnUnderrunCountsForNothing) {
	PlayingCard card;
	card.fill();
	for (int i = 0; i < 100; i++) {
		card.play(40000, 0.7);
		card.underruns++;
		card.fill();
		CHECK(card.well());
	}
	card.play(39757, 31);
	CHECK_FALSE(card.well());
	card.underruns++; // takes nothing back
	card.play(39757, 11);
	CHECK_FALSE(card.well());
	card.play(44100, 21);
	CHECK(card.well());
}

// The engine's thread away for a while (a long load): the stretch is longer, and as right.
TEST(CardPace, AReadingThatComesLateIsAsGood) {
	PlayingCard card;
	card.fill();
	for (int i = 0; i < 10; i++) {
		card.seconds += 17;
		card.frames += 17 * 44100.;
		card.read();
		CHECK(card.well());
	}
}

// Another card: nothing of the last one's is kept.
TEST(CardPace, AnotherCardBeginsWell) {
	PlayingCard card;
	card.fill();
	card.play(39757, 40);
	CHECK_FALSE(card.well());
	card.pace.start(44100, 32);
	CHECK(card.well());
}
