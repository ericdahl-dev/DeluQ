// The Codec ring (codec_ring.h) through its interface: a Card that does what the test wrote down, the firmware's
// view of the ring (getTxBufferCurrentPlace() and the rest), and the counts. Every test runs on a clock of its own
// (host_audio::setClock()), which moves only as the card's script says, so each has one answer on any machine. The card
// plays the engine too: it writes numbered frames into the ring just before the card has room for the period.
// HeadlessTests and ThreadTests (under ThreadSanitizer) both run it.
#include "CppUTest/TestHarness.h"
#include "codec_ring.h"
#include "definitions.h"
#include "engine_late.h"
#include "master_record.h"
#include "ring_memory.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <thread>
#include <utility>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace {
constexpr uint32_t kPeriodFrames = 32;
constexpr uint32_t kRingFrames = SSI_TX_BUFFER_NUM_SAMPLES;
constexpr unsigned kChannels = 4; // the card's

std::atomic<uint64_t> ticks{0}; // the clock
constexpr uint64_t microseconds(uint32_t us) {
	return (uint64_t)us * 3333 / 100; // 33.33 MHz
}
uint64_t readTicks() {
	return ticks.load(std::memory_order_relaxed);
}
uint32_t place() {
	return (uint32_t)((int32_t*)getTxBufferCurrentPlace() - getTxBufferStart()) / 2;
}
uint64_t latePeriods() {
	engine_late::Counts counts{};
	engine_late::read(counts);
	return counts.latePeriods;
}
/// Frame n as the engine writes it: its output's low byte is 0.
int32_t leftOf(uint32_t n) {
	return (int32_t)(n << 8);
}
int32_t rightOf(uint32_t n) {
	return -leftOf(n);
}

/// One time the player offers the card a period.
struct Step {
	uint32_t afterMicroseconds = 726; ///< Since the offer before, until the card has room
	uint32_t rendered = kPeriodFrames; ///< Frames of the period the engine renders by then
	long result = kPeriodFrames;       ///< What the card answers: the frames it took, or -errno
};

/// A card that follows a script, then is gone (-ENODEV), which ends the player.
class ScriptedCard : public host_audio::Card {
public:
	explicit ScriptedCard(std::vector<Step> script) : script_(std::move(script)), slot_(place()) {}

	long take(host_audio::Period& period) override {
		if (!period.again()) {
			hasRoom();
		}
		return offered(period.frames());
	}

	/// Plays the script to its end and stops the player.
	void play() {
		CHECK(host_audio::startOn(*this));
		while (!host_audio::lost()) {
			std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
		host_audio::stop();
	}
	long queued() override { return inCard; }
	long inCard = 0; ///< What it says it has and hasn't played
	/// Called as the card is offered each period, with the step's number, before it answers.
	std::function<void(size_t)> atOffer = [](size_t) {};

	std::vector<int32_t> left, right; ///< Every offer's frames, in order (the last one's, as the card goes, too)
	std::vector<uint32_t> places;     ///< Where the engine saw the codec: at each offer, and each 50 us of each wait
	std::vector<uint64_t> lateAt;     ///< The late periods counted by each offer
	unsigned waits = 0;               ///< Periods it made room for
	bool loopbackSilent = true;

private:
	Step step() const { return at_ < script_.size() ? script_[at_] : Step{.result = -ENODEV}; }
	void hasRoom() {
		waits++;
		Step const now = step();
		for (uint32_t t = 0; t < now.afterMicroseconds; t += 50) {
			places.push_back(place());
			ticks += microseconds(std::min(50u, now.afterMicroseconds - t));
		}
		for (uint32_t i = 0; i < now.rendered; i++) {
			int32_t* const frame = getTxBufferStart() + (slot_ + i) % kRingFrames * 2;
			frame[0] = leftOf(next_ + i);
			frame[1] = rightOf(next_ + i);
		}
		next_ += kPeriodFrames; // what it didn't render is never rendered
	}
	long offered(int32_t const* frames) {
		for (uint32_t i = 0; i < kPeriodFrames; i++) {
			left.push_back(frames[i * kChannels]);
			right.push_back(frames[i * kChannels + 1]);
			loopbackSilent = loopbackSilent && frames[i * kChannels + 2] == 0 && frames[i * kChannels + 3] == 0;
		}
		places.push_back(place());
		lateAt.push_back(latePeriods());
		atOffer(at_);
		long const result = step().result;
		at_++;
		if (result >= 0) {
			slot_ = (slot_ + kPeriodFrames) % kRingFrames;
		}
		return result;
	}
	std::vector<Step> const script_;
	size_t at_ = 0;
	uint32_t slot_;
	uint32_t next_ = 1;
};

/// What the player hands on, kept.
class KeepingSink : public master_record::PeriodSink {
public:
	KeepingSink() { left.reserve(1 << 16); }
	void period(int32_t const* frames, size_t count) noexcept override {
		counts.push_back(count);
		for (size_t i = 0; i < count; i++) {
			left.push_back(frames[i * kChannels]);
		}
	}
	std::vector<int32_t> left;
	std::vector<size_t> counts;
};
} // namespace

// Each test starts on a silent ring, all of it rendered, and leaves the codec where it found it: a later test's engine
// (HeadlessTests') then has as much queued as it had.
TEST_GROUP(CodecRing) {
	uint32_t startedAt = 0;
	uint64_t late = 0;
	void setup() override {
		startedAt = place();
		ticks = 1'000'000;
		host_audio::setClock(&readTicks);
		std::fill(getTxBufferStart(), getTxBufferEnd(), 0);
		late = latePeriods();
	}
	void teardown() override {
		host_audio::silence(false);
		host_audio::setSink(nullptr);
		std::vector<Step> const rest((startedAt + kRingFrames - place()) % kRingFrames / kPeriodFrames);
		ScriptedCard card(rest); // which begins its counts anew, of underruns too, for a later test's engine
		card.play();
		std::fill(getTxBufferStart(), getTxBufferEnd(), 0);
		host_audio::setClock(nullptr);
		CHECK_EQUAL(startedAt, place());
	}
};

// An engine in time: the card is sent each frame once, in order, left and right, the loopback pair silent; every period
// is counted, none late, and the peak is the loudest sample.
TEST(CodecRing, TheCardIsSentEveryFrameInOrder) {
	ScriptedCard card(std::vector<Step>(12));
	card.play();
	for (uint32_t n = 0; n < 12 * kPeriodFrames; n++) {
		CHECK_EQUAL(leftOf(n + 1), card.left[n]);
		CHECK_EQUAL(rightOf(n + 1), card.right[n]);
	}
	CHECK(card.loopbackSilent);
	CHECK_EQUAL(late, card.lateAt.back());
	CHECK_EQUAL(12u, host_audio::getStats().periods);
	CHECK_EQUAL(0u, host_audio::getStats().underruns);
	CHECK_EQUAL(leftOf(13 * kPeriodFrames), host_audio::getStats().peak); // the period the card went away on counts too
}

// The card clock (card_clock.h) as the player keeps it: frames counted from the ring's place, less those the card still
// has, at the clock's time. Unknown at first, after an underrun, and once the card is gone.
TEST(CodecRing, TheCardClockSaysWhenAFrameIsPlayed) {
	std::vector<Step> script(400);
	script[200].result = -EPIPE;
	ScriptedCard card(script);
	card.inCard = 64;
	uint32_t const from = place();
	std::vector<bool> known;      // the player's thread writes these, and they are looked at once it has ended
	std::vector<double> off;      // nanoseconds
	std::vector<uint64_t> taken;
	card.atOffer = [&](size_t /*step*/) {
		host_audio::CardLine line;
		known.push_back(host_audio::cardLine(line));
		if (known.back()) {
			// Offered now: the frames before it were given a period's time ago (726 us, 0.04 % more than 32 frames last).
			int64_t const given = host_audio::clockNow() - 726'000;
			off.push_back((double)(line.heardAt(host_audio::framesTaken() - 64) - given));
		}
		taken.push_back(host_audio::framesTaken());
	};
	card.play();
	for (double const ns : off) {
		DOUBLES_EQUAL(0, ns, 100'000);
	}
	for (size_t step = 0; step < taken.size(); step++) {
		CHECK_EQUAL(from + (step - (step > 200 ? 1 : 0)) * kPeriodFrames, taken[step]);
	}
	CHECK_FALSE(known[50]);
	CHECK(known[190]);
	CHECK_FALSE(known[202]);
	CHECK(known[390]);
	host_audio::CardLine line;
	CHECK_FALSE(host_audio::cardLine(line));
}

// How near the card came to running dry (card_watch.h). It has 224 frames once it has taken a period, so 192 as the player
// comes with the next. One wait of 3 ms, 2.274 longer than a period, costs it 100 of them; one of 1.6 ms, 39. Taken, the
// figures start again.
TEST(CodecRing, TheCardWatchSaysHowNearItCameToRunningDry) {
	host_audio::takeCardWatch();
	std::vector<Step> script(300);
	script[150].afterMicroseconds = 3000;
	script[250].afterMicroseconds = 1600;
	ScriptedCard card(script);
	card.inCard = 224;
	std::vector<host_audio::CardWatch::Figures> seen; // the player's thread writes it, and it is looked at once it has ended
	card.atOffer = [&](size_t step) {
		if (step == 149 || step == 152 || step == 299) {
			seen.push_back(host_audio::takeCardWatch());
		}
	};
	card.play();
	CHECK_EQUAL(3u, seen.size());
	DOUBLES_EQUAL(726, seen[0].longestUs, 2);
	CHECK_EQUAL(0u, seen[0].overTwo);
	DOUBLES_EQUAL(192, seen[0].leastHeld, 3);
	DOUBLES_EQUAL(3000, seen[1].longestUs, 2);
	CHECK_EQUAL(1u, seen[1].overTwo);
	CHECK_EQUAL(1u, seen[1].overThree);
	DOUBLES_EQUAL(92, seen[1].leastHeld, 3);
	DOUBLES_EQUAL(1600, seen[2].longestUs, 2);
	CHECK_EQUAL(1u, seen[2].overTwo);
	CHECK_EQUAL(0u, seen[2].overThree);
}

// The ring as the engine is given it: aligned to its own size (the engine finds its room from the addresses), its RX
// side silent and moving with the TX side.
TEST(CodecRing, TheRingIsAlignedToItsSizeAndTheInputIsSilent) {
	CHECK_EQUAL(kRingFrames * 2, getTxBufferEnd() - getTxBufferStart());
	CHECK_EQUAL(0u, (uintptr_t)getTxBufferStart() % (kRingFrames * 2 * sizeof(int32_t)));
	CHECK_EQUAL(SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS, getRxBufferEnd() - getRxBufferStart());
	// The rings' memory (ring_memory.h), which the offline codec has too.
	POINTERS_EQUAL(host_audio::ring_memory::tx, getTxBufferStart());
	POINTERS_EQUAL(host_audio::ring_memory::rx, getRxBufferStart());
	auto const rxPlace = [] { return (int32_t*)getRxBufferCurrentPlace() - getRxBufferStart(); };
	auto const before = rxPlace();
	ScriptedCard card(std::vector<Step>(5));
	card.play();
	CHECK_EQUAL((before + 5 * kPeriodFrames * NUM_MONO_INPUT_CHANNELS) % (getRxBufferEnd() - getRxBufferStart()), rxPlace());
	CHECK(std::all_of(getRxBufferStart(), getRxBufferEnd(), [](int32_t s) { return s == 0; }));
}

// An engine that renders 20 of the sixth period's 32 frames: that period is late, once, before the card is offered it,
// and its other 12 frames play the lap before's.
TEST(CodecRing, APeriodHalfRenderedIsLateOnceAndPlaysTheLapBefore) {
	std::vector<Step> script(8);
	script[5].rendered = 20;
	ScriptedCard card(script);
	card.play();
	for (uint32_t n = 0; n < 8 * kPeriodFrames; n++) {
		bool const old = n >= 5 * kPeriodFrames + 20 && n < 6 * kPeriodFrames;
		CHECK_EQUAL(leftOf(old ? n + 1 - kRingFrames : n + 1), card.left[n]);
		CHECK_EQUAL(rightOf(old ? n + 1 - kRingFrames : n + 1), card.right[n]);
	}
	CHECK_EQUAL(late, card.lateAt[4]);
	CHECK_EQUAL(late + 1, card.lateAt[5]);
	CHECK_EQUAL(late + 1, card.lateAt.back());
}

// The card runs dry twice on the third period (-EPIPE): the player offers the same frames again at once, without waiting
// for room again. Two underruns; the period is counted and handed on once, when the card takes it, and the engine sees
// the codec stand still until then.
TEST(CodecRing, APeriodTheCardRanDryOnIsPlayedAgain) {
	std::vector<Step> script(6);
	script[2].result = script[3].result = -EPIPE;
	ScriptedCard card(script);
	KeepingSink sink;
	host_audio::setSink(&sink);
	card.play();
	CHECK_EQUAL(7u, card.left.size() / kPeriodFrames);
	for (uint32_t offer = 0; offer < 7; offer++) {
		uint32_t const period = offer < 2 ? offer : offer < 5 ? 2 : offer - 2;
		for (uint32_t i = 0; i < kPeriodFrames; i++) {
			CHECK_EQUAL(leftOf(period * kPeriodFrames + i + 1), card.left[offer * kPeriodFrames + i]);
		}
	}
	CHECK_EQUAL(5u, card.waits); // 4 periods, and the one it went away on
	CHECK_EQUAL(2u, host_audio::getStats().underruns);
	CHECK_EQUAL(2u, host_audio::underruns());
	CHECK_EQUAL(4u, host_audio::getStats().periods);
	CHECK_EQUAL(4 * kPeriodFrames, sink.left.size());
	for (uint32_t n = 0; n < sink.left.size(); n++) {
		CHECK_EQUAL(leftOf(n + 1), sink.left[n]);
	}
	CHECK_EQUAL(startedAt, place()); // four periods: right round
	CHECK_EQUAL(late, latePeriods());
}

// A card gone with a period copied and not played: lost, until the next start. The period is still the engine's: the
// next card is offered it first, and it isn't late.
TEST(CodecRing, APeriodALostCardDidNotTakeIsPlayedByTheNextAndIsNotLate) {
	ScriptedCard card(std::vector<Step>(3));
	card.play();
	CHECK(host_audio::lost());
	CHECK_EQUAL((startedAt + 3 * kPeriodFrames) % kRingFrames, place());
	std::vector<int32_t> const untaken(card.left.end() - kPeriodFrames, card.left.end());
	CHECK_EQUAL(leftOf(3 * kPeriodFrames + 1), untaken.front());
	std::vector<Step> script(1);
	script[0].rendered = 0; // nothing new by then
	ScriptedCard next(script);
	next.play();
	CHECK(std::equal(untaken.begin(), untaken.end(), next.left.begin()));
	CHECK_EQUAL(late, next.lateAt[0]);
	CHECK_EQUAL(1u, host_audio::getStats().periods); // since that start
}

// stop() as the card runs dry on a period: the player ends without offering it again, and the period is still the
// engine's, as above. Not lost.
TEST(CodecRing, APeriodCopiedAsThePlayerIsStoppedIsNotLateLater) {
	std::vector<Step> script(3);
	script[2].result = -EPIPE;
	ScriptedCard card(script);
	std::atomic<bool> offered{false};
	card.atOffer = [&](size_t step) {
		if (step == 2) {
			offered = true;
			std::this_thread::sleep_for(std::chrono::milliseconds(200)); // stop() is called meanwhile
		}
	};
	CHECK(host_audio::startOn(card));
	while (!offered) {
		std::this_thread::sleep_for(std::chrono::microseconds(200));
	}
	host_audio::stop();
	CHECK_FALSE(host_audio::lost());
	CHECK_EQUAL(3u, card.left.size() / kPeriodFrames);
	CHECK_EQUAL(2u, host_audio::getStats().periods);
	CHECK_EQUAL((startedAt + 2 * kPeriodFrames) % kRingFrames, place());
	script.assign(1, Step{.rendered = 0});
	ScriptedCard next(script);
	next.play();
	CHECK_EQUAL(leftOf(2 * kPeriodFrames + 1), next.left[0]);
	CHECK_EQUAL(late, next.lateAt[0]);
}

// silence(): faded out over the period after it is asked for, a 32nd a frame, then silence, and back in the same way. An
// engine that renders nothing meanwhile isn't late, and what the ring held doesn't come back.
TEST(CodecRing, SilenceFadesOutAndInOverAPeriodAndCountsNothingLate) {
	constexpr int32_t kTone = 1 << 28;
	std::vector<Step> script(12);
	for (size_t i = 0; i < 9; i++) {
		script[i].rendered = 0;
	}
	std::fill(getTxBufferStart(), getTxBufferEnd(), kTone);
	ScriptedCard card(script);
	card.atOffer = [](size_t step) {
		if (step == 1) {
			host_audio::silence(true);
		}
		if (step == 8) {
			host_audio::silence(false);
		}
	};
	card.play();
	for (int32_t i = 0; i < (int32_t)kPeriodFrames; i++) {
		CHECK_EQUAL(kTone, card.left[1 * kPeriodFrames + i]);
		CHECK_EQUAL(kTone / 32 * (31 - i), card.left[2 * kPeriodFrames + i]);
		CHECK_EQUAL((int64_t)leftOf(9 * kPeriodFrames + i + 1) * (i + 1) / 32, card.left[9 * kPeriodFrames + i]);
		CHECK_EQUAL(leftOf(10 * kPeriodFrames + i + 1), card.left[10 * kPeriodFrames + i]);
	}
	for (uint32_t n = 3 * kPeriodFrames; n < 9 * kPeriodFrames; n++) {
		CHECK_EQUAL(0, card.left[n]);
	}
	CHECK_EQUAL(late, card.lateAt.back());
}

// Three periods within no time: the engine sees them half a period (363 us) apart; the next, a period's time later, and
// everything once the player has stopped, as they are.
TEST(CodecRing, TheEngineSeesPeriodsTheCardTakesTogetherOneAfterAnother) {
	std::vector<Step> script(4);
	script[1].afterMicroseconds = 2400;
	script[2].afterMicroseconds = script[3].afterMicroseconds = 0;
	ScriptedCard card(script);
	std::vector<uint32_t> seen;
	card.atOffer = [&](size_t step) {
		if (step == 3) { // three taken, the second and third just now
			uint64_t const now = ticks;
			for (uint32_t us : {0u, 350u, 370u, 715u, 735u}) {
				ticks = now + microseconds(us);
				seen.push_back((place() + kRingFrames - startedAt) % kRingFrames);
			}
			ticks = now;
		}
	};
	card.play();
	std::vector<uint32_t> const expected{64, 64, 96, 96, 96};
	CHECK(expected == seen);
	CHECK_EQUAL(startedAt, place());
}

// The meter: takeLevels() starts the peak again and leaves the underruns; full scale either way is 2^31 - 1.
TEST(CodecRing, TheLevelsAreThePeakSinceTheyWereTakenAndTheUnderrunsSinceTheStart) {
	std::vector<Step> script(4);
	script[1].result = -EPIPE;
	for (Step& step : script) {
		step.rendered = 0;
	}
	getTxBufferStart()[startedAt * 2 + 7] = INT32_MIN; // period 0's frame 3, on the right
	ScriptedCard card(script);
	std::vector<host_audio::Levels> levels;
	card.atOffer = [&](size_t) { levels.push_back(host_audio::takeLevels()); };
	card.play();
	CHECK_EQUAL(INT32_MAX, levels[0].peak);
	CHECK_EQUAL(0, levels[1].peak);
	CHECK_EQUAL(0u, levels[1].underruns);
	CHECK_EQUAL(1u, levels[2].underruns);
	CHECK_EQUAL(1u, levels[3].underruns);
	CHECK_EQUAL(INT32_MAX, host_audio::getStats().peak);
}

// A card that takes part of a period: the sink is handed the frames it took, and the codec moves on a whole period.
TEST(CodecRing, TheSinkIsHandedTheFramesTheCardTook) {
	std::vector<Step> script(4);
	script[1].result = 20;
	ScriptedCard card(script);
	KeepingSink sink;
	host_audio::setSink(&sink);
	card.play();
	std::vector<size_t> const expected{32, 20, 32, 32};
	CHECK(expected == sink.counts);
	CHECK_EQUAL(leftOf(2 * kPeriodFrames + 1), sink.left[52]);
	CHECK_EQUAL(startedAt, place());
}

// setSink() returns only once the player is out of the sink it replaced, which may then be destroyed.
TEST(CodecRing, SetSinkWaitsForThePlayerToLeaveTheSinkItReplaced) {
	class SlowSink : public master_record::PeriodSink {
	public:
		void period(int32_t const*, size_t) noexcept override {
			in = true;
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			in = false;
			calls++;
		}
		std::atomic<bool> in{false};
		std::atomic<int> calls{0};
	};
	SlowSink slow;
	KeepingSink next;
	next.counts.reserve(64);
	host_audio::setSink(&slow);
	ScriptedCard card(std::vector<Step>(8));
	CHECK(host_audio::startOn(card));
	while (!slow.in) {
		std::this_thread::yield();
	}
	host_audio::setSink(&next);
	CHECK_FALSE(slow.in);
	int const calls = slow.calls;
	while (!host_audio::lost()) {
		std::this_thread::sleep_for(std::chrono::microseconds(200));
	}
	host_audio::stop();
	CHECK_EQUAL(calls, slow.calls.load());
	CHECK_EQUAL(8u, calls + next.counts.size());
}

// 20,000 offers from a fixed sequence: bunches, stalls, an engine late by some or all of a period, a card that runs dry,
// silences. Everything the card, the engine and the counters see goes into one hash, whose value was recorded from the
// player as it was in host_audio_alsa.cpp before the Codec ring was a module of its own (master 8878439, Dex 29h7eb95).
// A change that means to change what is played, counted or shown records it again and says so.
TEST(CodecRing, ALongScriptPlaysAndCountsAsItDidBeforeTheRingWasItsOwnModule) {
	uint32_t random = 29;
	auto const roll = [&random](uint32_t below) {
		random = random * 1664525 + 1013904223;
		return (random >> 8) % below;
	};
	std::vector<Step> script(20000);
	for (Step& step : script) {
		uint32_t const time = roll(10);
		step.afterMicroseconds = time == 0 ? roll(20) : time == 1 ? 1000 + roll(2500) : 600 + roll(250);
		uint32_t const engine = roll(12);
		step.rendered = engine == 0 ? 0 : engine == 1 ? roll(kPeriodFrames) : kPeriodFrames;
		step.result = roll(40) == 0 ? -EPIPE : (long)kPeriodFrames;
	}
	ScriptedCard card(script);
	KeepingSink sink;
	sink.left.reserve(script.size() * kPeriodFrames);
	host_audio::setSink(&sink);
	std::vector<uint64_t> levels;
	card.atOffer = [&](size_t step) {
		if (step % 500 == 250) {
			host_audio::silence(true);
		}
		if (step % 500 == 260) {
			host_audio::silence(false);
		}
		if (step % 7 == 0) {
			auto const now = host_audio::takeLevels();
			levels.push_back((uint32_t)now.peak);
			levels.push_back(now.underruns);
		}
	};
	card.play();

	uint64_t hash = 14695981039346656037ull; // FNV-1a, a word at a time
	auto const add = [&hash](uint64_t word) { hash = (hash ^ word) * 1099511628211ull; };
	auto const addAll = [&add](auto const& words) {
		for (auto const word : words) {
			add((uint64_t)(int64_t)word);
		}
	};
	addAll(card.left);
	addAll(card.right);
	for (uint32_t const at : card.places) {
		add((at + kRingFrames - startedAt) % kRingFrames);
	}
	for (uint64_t const count : card.lateAt) {
		add(count - late);
	}
	addAll(sink.left);
	addAll(levels);
	host_audio::Stats const stats = host_audio::getStats();
	add(stats.periods);
	add(stats.underruns);
	add((uint32_t)stats.peak);
	add(card.waits);
	std::printf("codec ring script: %u periods, %u underruns, %u late, %u places, hash %016llx\n",
	            (unsigned)stats.periods, (unsigned)stats.underruns, (unsigned)(card.lateAt.back() - late),
	            (unsigned)card.places.size(), (unsigned long long)hash);
	CHECK(hash == 0x2bf581ecd1639d9dull);
}
