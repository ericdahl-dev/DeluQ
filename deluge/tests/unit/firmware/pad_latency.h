// How long a pad hit on the Push 2 takes to be heard, measured with nobody at the board (Dex 3a32d282). A probe pretends
// to be a finger: at random moments it has a pad's three MIDI bytes "arrive", as if the Push 2 had just sent them, and
// follows that hit through the engine by the clock:
//
//   arrived    the moment the bytes were there to be read (made up, so exact: no thread has to wake for it)
//   read       the surface runner read them from its MIDI port
//   firmware   a task of the firmware's took the press: note repeat's in Note view (note_repeat_engine.h), which every pad
//              there goes through for its velocity, and the buttons-and-pads task, over the PIC link, in any other
//   rendered   the audio routine call that put the note's first sample in the Codec ring ended
//   taken      the sound card took the period with that sample in it
//   heard      that sample leaves the card's buffer, by what ALSA says is queued before it
//
// One hit is under way at a time. Its note is known by its channel: the measuring song (headless/pad_latency) plays on
// the left alone and the pad's synth on the right alone, so the right channel is silent but for the hits: 0, give or
// take the last bit of the engine's rounding (kSound).
// What it can't see: the Push 2's own scan of its pads and the USB transfer before "arrived", and the sound card's
// converters after "heard".
//
// No firmware here, and nothing runs unless a probe exists (deluq with DELUQ_PAD_LATENCY, pad_latency_run.h).
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace pad_latency {
using Nanos = int64_t;

struct Hit {
	Nanos arrived, read, firmware, rendered, taken, heard;
};

/// The hits' figures over one step of the way, in nanoseconds.
struct Figures {
	double mean = 0;
	Nanos least = 0, median = 0, p95 = 0, p99 = 0, p999 = 0, worst = 0;
};
/// Of these times: percentiles are the nearest rank's, always a time that was measured. All 0 of none.
Figures figuresOf(std::vector<Nanos> times);

struct Result {
	std::vector<Hit> hits;
	unsigned lost = 0;      ///< Hits never heard (within kGiveUp)
	unsigned neverTaken = 0; ///< Of those, the ones no task of the firmware's took
	unsigned unclean = 0;   ///< Hits left out: the right channel sounded before the firmware had them
	unsigned postponed = 0; ///< Hits put off, as the right channel wasn't silent yet
	bool neverSilent = false; ///< It ended early: the right channel was never silent (not the measuring song?)
	int32_t restSample = 0;   ///< A sample heard on the right just before a hit was put off
	/// A table of the steps, then a histogram of the whole way, a millisecond a line.
	[[nodiscard]] std::string text() const;
	/// A line a hit: when it arrived, then each step's time, in microseconds.
	[[nodiscard]] std::string csv() const;
};

/// Three threads each call their own part, never waiting for each other: the surface runner's, the firmware's and the
/// sound card player's.
class Probe {
public:
	static constexpr uint8_t kPadNote = 63;      ///< The Push 2's pad: the fourth column of the fourth row
	static constexpr Nanos kHeldFor = 25'000'000;
	static constexpr Nanos kLeastRest = 40'000'000; ///< From a release to the next hit; at random up to kLongestRest
	static constexpr Nanos kLongestRest = 120'000'000;
	static constexpr Nanos kGiveUp = 500'000'000;
	static constexpr unsigned kSilentPeriods = 8; ///< Silence on the right before a hit
	static constexpr unsigned kMostPutOff = 100;  ///< Times a hit is put off before the measurement ends

	/// The least that counts as sound, -102 dBFS: the notes are some 50 dB louder, from their first sample or two.
	static constexpr int32_t kSound = 1 << 14;
	static bool isSound(int32_t sample) { return sample >= kSound || sample <= -kSound; }

	/// now: a clock any thread may read.
	Probe(unsigned hits, Nanos (*now)(), uint32_t seed = 1);

	/// From any thread: hits come from now on.
	void begin() { begun_.store(true, std::memory_order_release); }
	/// From any thread: every hit has been played and released.
	[[nodiscard]] bool done() const { return done_.load(std::memory_order_acquire); }
	/// Once done, or once the surface's thread has stopped.
	[[nodiscard]] Result const& result() const { return result_; }

	/// The surface runner's thread, reading its MIDI port: the bytes that have arrived, 3 or 0.
	size_t read(std::span<uint8_t> into);
	/// The same thread: how long until the next bytes arrive, 0 if they are there; a second if it can't be said yet.
	[[nodiscard]] Nanos untilBytes() const;
	/// The firmware's thread: it took this byte from the PIC link.
	void picByte(uint8_t byte);
	/// The firmware's thread: it is about to play a pad's press. Again if it couldn't take it then.
	void press();
	/// The firmware's thread, after an audio routine call: whether to look for the note in the ring, and that it is there.
	[[nodiscard]] bool lookInRing() const { return stage_.load(std::memory_order_acquire) == Stage::firmware; }
	void inRing();
	/// The player's thread: the card took this period (count frames of channels samples), and queued frames are now in its
	/// buffer, these among them; negative: the card has none, or can't say, and these play from now.
	void period(int32_t const* frames, size_t count, size_t channels, long queued);

private:
	enum class Stage { resting, read, firmware, rendered, heard };
	void next(Nanos from);

	unsigned const wanted_;
	Nanos (*const now_)();
	std::atomic<bool> begun_{false};
	std::atomic<bool> done_{false};
	std::atomic<Stage> stage_{Stage::resting};
	/// The hit under way. Each is written by the one thread whose step it is, before it moves stage_ on, and gathered by
	/// the surface's thread once stage_ is heard.
	std::atomic<Nanos> read_{0}, firmware_{0}, rendered_{0}, taken_{0}, heard_{0};
	std::atomic<bool> unclean_{false};
	std::atomic<unsigned> silentPeriods_{0};
	std::atomic<int32_t> lastLoud_{0}; ///< The last sample on the right that was sound
	static_assert(std::atomic<Nanos>::is_always_lock_free);

	// The surface's thread's
	std::mt19937 random_;
	bool waiting_ = false; ///< pressAt_ is set
	bool down_ = false;
	Nanos pressAt_ = 0;
	Result result_;
	unsigned pressed_ = 0;
	unsigned putOff_ = 0; ///< The next hit, so far

	// The firmware's thread's
	bool nextIsRelease_ = false;
};

} // namespace pad_latency
