// The firmware's UI timers, its pads' fades and how long a button was held go by the samples the engine has rendered
// (AudioEngine::audioSampleTimer). With no sound card it renders none, so the instance moves that timer on by the host's
// clock (no_card_timer.h) until a card is there. Here the whole instance runs in simulated time (simulated_time.h) with a
// card that the test plugs in and out. Needs the card image (HEADLESS_CARD).
#include "card_by_hand.h"
#include "deluq_instance.h"
#include "no_card_timer.h"
#include "processing/stem_export/stem_export.h"
#include "sampled_song.h"
#include "simulated_time.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>

using namespace sampled_song;

namespace PadLEDs { // pad_leds.cpp's own, which its header doesn't declare
extern int8_t greyoutChangeDirection;
extern uint32_t greyoutCols;
extern uint32_t greyoutRows;
} // namespace PadLEDs

namespace {
/// An instance, and a sound card beside it that plays while it is plugged in.
class Machine {
public:
	Machine() {
		mountTheCard();
		instance_.emplace(config());
		time_.emplace([this] {
			if (card_ != nullptr && plugged) {
				card_->takePeriod();
				played_ += host_audio::Period::kFrames;
			}
		});
		time_->alongside([this] { // a millisecond at a time, in the middle of everything
			look();
			return 0.001;
		});
	}
	~Machine() {
		time_.reset();
		instance_->stop();
	}
	Machine(Machine const&) = delete;
	Machine& operator=(Machine const&) = delete;

	/// The instance runs for this long at least: how long it was. (Its run() counts real time, in which a lot of the simulated
	/// passes.)
	double run(double seconds) {
		int64_t const began = SimulatedTime::nanoseconds();
		double ran = 0;
		while (ran < seconds) {
			instance_->run(0.001);
			look();
			ran = double(SimulatedTime::nanoseconds() - began) * 1e-9;
		}
		return ran;
	}
	/// As the engine service runs it, in slices as long as the instance has them: for a tenth of a real second, in which any
	/// amount of the simulated passes, a slice at least.
	void runInItsOwnSlices() { instance_->run(0.1); }
	deluq::Report const& stop() { return instance_->stop(); }
	[[nodiscard]] bool playing() const { return card_ != nullptr; }
	[[nodiscard]] uint64_t played() const { return played_; }

	bool plugged = false;
	bool wentBack = false;    ///< The timer did, at some time
	uint32_t longestStep = 0; ///< The most it moved in a millisecond, since the test last put this to 0

private:
	deluq::Config config() {
		deluq::Config made;
		made.soundCard = {.open =
		                      [this](std::string& whyNot) {
			                      whyNot = "No such device";
			                      if (plugged) {
				                      card_ = std::make_unique<CardByHand>();
			                      }
			                      return plugged;
		                      },
		                  .lost = [this] { return !plugged; },
		                  .close = [this] { card_.reset(); }};
		made.soundCardRetrySeconds = 0; // looked for after every slice
		made.log = [](std::string const&) {};
		return made;
	}
	void look() {
		uint32_t const now = AudioEngine::audioSampleTimer;
		int32_t const moved = int32_t(now - last_);
		wentBack = wentBack || moved < 0;
		longestStep = std::max(longestStep, uint32_t(std::max(moved, 0)));
		last_ = now;
	}

	std::unique_ptr<CardByHand> card_;
	uint64_t played_ = 0;
	uint32_t last_ = AudioEngine::audioSampleTimer;
	std::optional<deluq::Instance> instance_;
	std::optional<SimulatedTime> time_;
};

/// A loop of two seconds, with a note on each beat.
SongFile aSong() {
	return SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}, {96, 48}, {192, 48}, {288, 48}}));
}
} // namespace

TEST_GROUP(NoCardTimers) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void teardown() override {
		if (card && playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
};

TEST(NoCardTimers, TheGreyoutOfASongLoadEnds) {
	if (!card) {
		return;
	}
	Machine machine;
	loadSong(aSong());
	CHECK(PadLEDs::greyoutChangeDirection != 0); // the load's, fading out
	machine.run(1);
	CHECK_EQUAL(0, int(PadLEDs::greyoutChangeDirection));
	CHECK_EQUAL(0u, PadLEDs::greyoutCols | PadLEDs::greyoutRows);
}

// As often as a button is to be told held from tapped, and a fade to look even: not once in a slice of 0.1 s.
TEST(NoCardTimers, TheTimerMovesAt44100ASecondInSmallSteps) {
	if (!card) {
		return;
	}
	Machine machine;
	machine.run(0.1);
	machine.longestStep = 0;
	uint32_t const from = AudioEngine::audioSampleTimer;
	double const seconds = machine.run(3);
	DOUBLES_EQUAL(44100 * seconds, uint32_t(AudioEngine::audioSampleTimer - from), 44);
	machine.runInItsOwnSlices();
	CHECK(machine.longestStep <= 441); // 10 ms
	CHECK_FALSE(machine.wentBack);
}

// From no card to a card, to none and back again: the timer moves on all the time, and with a card by what it has played.
TEST(NoCardTimers, TheTimerNeverGoesBackAndACardTakesItOver) {
	if (!card) {
		return;
	}
	Machine machine;
	loadSong(aSong());
	machine.run(0.5);
	for (int times = 0; times < 2; times++) {
		machine.plugged = true;
		machine.run(0.1);
		CHECK(machine.playing());
		machine.longestStep = 0;
		uint32_t const from = AudioEngine::audioSampleTimer;
		uint64_t const played = machine.played();
		machine.run(1);
		DOUBLES_EQUAL(double(machine.played() - played), uint32_t(AudioEngine::audioSampleTimer - from), 128);
		CHECK(machine.longestStep <= 441);

		machine.plugged = false;
		machine.run(0.1);
		CHECK_FALSE(machine.playing());
		uint32_t const without = AudioEngine::audioSampleTimer;
		double const seconds = machine.run(1);
		DOUBLES_EQUAL(44100 * seconds, uint32_t(AudioEngine::audioSampleTimer - without), 44);
	}
	CHECK_FALSE(machine.wentBack);
}

// The song that plays stands still where the card was lost, and goes on from there: no tick is done without a card, and
// none is made up for, all at once, when it is back.
TEST(NoCardTimers, APlayingSongStandsStillAndGoesOnFromThere) {
	if (!card) {
		return;
	}
	Machine machine;
	loadSong(aSong());
	machine.plugged = true;
	machine.run(0.7);
	CHECK(playbackHandler.isInternalClockActive());
	machine.plugged = false;
	machine.run(0.1);
	CHECK_FALSE(machine.playing());

	int64_t const stoodAt = playbackHandler.getActualSwungTickCount();
	int64_t const actioned = playbackHandler.lastSwungTickActioned;
	CHECK(stoodAt > 0);
	for (int i = 0; i < 30; i++) { // 3 s: more than the loop
		machine.run(0.1);
		CHECK(playbackHandler.isInternalClockActive());
		CHECK_EQUAL(stoodAt, playbackHandler.getActualSwungTickCount());
		CHECK_EQUAL(actioned, playbackHandler.lastSwungTickActioned);
	}

	machine.plugged = true;
	uint64_t const played = machine.played();
	machine.run(0.5);
	CHECK(machine.playing());
	double const ticks = double(machine.played() - played) / currentSong->getTimePerTimerTickFloat();
	DOUBLES_EQUAL(ticks, double(playbackHandler.getActualSwungTickCount() - stoodAt), 2);
}

// Play pressed with no card: the song is on, at its start, and plays from there once a card is there.
TEST(NoCardTimers, PlayPressedWithNoCardWaitsAtTheStart) {
	if (!card) {
		return;
	}
	Machine machine;
	loadSong(aSong());
	machine.run(0.2);
	playbackHandler.playButtonPressed(0);
	machine.run(2);
	CHECK(playbackHandler.isInternalClockActive());
	CHECK_EQUAL(0, playbackHandler.getActualSwungTickCount());

	machine.plugged = true;
	uint64_t const played = machine.played();
	machine.run(0.5);
	double const ticks = double(machine.played() - played) / currentSong->getTimePerTimerTickFloat();
	DOUBLES_EQUAL(ticks, double(playbackHandler.getActualSwungTickCount()), 2);
}

// What the report says was rendered is what the card was given, not the time without one.
TEST(NoCardTimers, TheReportCountsOnlyWhatWasRendered) {
	if (!card) {
		return;
	}
	Machine machine;
	loadSong(aSong());
	machine.plugged = true;
	machine.run(0.5);
	machine.plugged = false;
	machine.run(3);
	DOUBLES_EQUAL(double(machine.played()), double(machine.stop().rendered), 1000);
}

// A stem is ended after 12 s of silence by the same timer. Recorded as it plays, it waits for a card instead.
TEST(NoCardTimers, TheTimerWaitsInAStemExport) {
	bootOnce();
	SimulatedTime time([] {});
	no_card_timer::tick(false);
	time.spend(0.1);
	no_card_timer::tick(false);
	uint32_t const from = AudioEngine::audioSampleTimer;
	stemExport.processStarted = true;
	for (int i = 0; i < 10; i++) {
		time.spend(0.1);
		no_card_timer::tick(false);
	}
	stemExport.processStarted = false;
	uint32_t const moved = AudioEngine::audioSampleTimer - from;
	no_card_timer::tick(false); // and that time isn't made up for after it
	time.spend(0.1);
	no_card_timer::tick(false);
	CHECK_EQUAL(0u, moved);
	DOUBLES_EQUAL(4410, uint32_t(AudioEngine::audioSampleTimer - from), 5);
	no_card_timer::tick(true);
}

// A song that follows a MIDI clock isn't held: the clock goes on, and its tempo is measured by this timer, which gave none as
// long as it stood still.
TEST(NoCardTimers, AMidiClocksTempoIsMeasuredWithNoCard) {
	if (!card) {
		return;
	}
	loadSong(aSong());
	SimulatedTime time([] {});
	no_card_timer::tick(false);
	bool const was = std::exchange(playbackHandler.midiInClockEnabled, true);
	playbackHandler.startMessageReceived();
	CHECK(playbackHandler.isExternalClockActive());
	for (int i = 0; i < 48; i++) { // at 90 BPM, not the song's 120
		playbackHandler.clockMessageReceived(0);
		time.spend(60.0 / 90 / 24);
		no_card_timer::tick(false);
	}
	double const bpm = currentSong->calculateBPM(playbackHandler.getTimePerInternalTickFloat());
	playbackHandler.endPlayback();
	playbackHandler.midiInClockEnabled = was;
	no_card_timer::tick(true);
	DOUBLES_EQUAL(90, bpm, 0.5);
}
