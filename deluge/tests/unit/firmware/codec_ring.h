// The Codec ring: the SSI's DMA rings as the firmware has them (drivers/ssi/ssi.h, whose functions codec_ring.cpp
// gives it), and the player, a real-time thread that takes the TX ring a period at a time and offers it to a Card.
// Everything counted on the ring is here: the place the engine sees (ring_position.h), late periods (engine_late.h),
// underruns and the peak, the fade of a firmware freeze, and what was played handed on to the master recorder.
//
// A Card is whatever takes the periods, at its own pace: the EVO 4 through ALSA and the null card (host_audio_alsa.cpp),
// or a test's. The ring asks one thing of it, take(), once a period. One ring and one player to a process, as the
// Deluge has one codec.
#pragma once
#include "card_clock.h"
#include "card_watch.h"
#include "host_audio_levels.h"
#include "ring_position.h"
#include <cstddef>
#include <cstdint>

namespace master_record {
class PeriodSink;
}

namespace host_audio {

/// The ring's next period, as the player offers it to the card.
class Period {
public:
	static constexpr uint32_t kFrames = RingPosition::kPeriod;
	static constexpr unsigned kChannels = 4; ///< The EVO 4's: outputs 1-2 (the ring's left and right), loopback 3-4 (0)
	/// kFrames frames of kChannels samples (S32, interleaved). The first call copies them out of the ring: what the
	/// engine hasn't rendered by then is late. So a card calls it only once it has room; and once each time it is
	/// offered the period, since the levels count what is offered.
	int32_t const* frames();
	/// Offered before, and not taken (Card::take() said why): frames() gives the same frames again, already copied.
	[[nodiscard]] bool again() const { return copied_; }
	/// Its place in the ring, in frames, once frames() has copied it: the tracks beside it are there in the track ring
	/// (track_ring.h).
	[[nodiscard]] uint32_t place() const { return place_; }

private:
	friend class Player;
	Period() = default;
	void putBack();
	int32_t frames_[kFrames * kChannels] = {};
	bool copied_ = false;
	uint32_t place_ = 0;
	int32_t peak_ = 0;
	int32_t gain_ = kFrames; ///< silence()'s fade, a step a frame: kFrames is full
};

/// What takes periods from the ring.
class Card {
public:
	virtual ~Card() = default;
	/// On the player's thread, once for each offer: waits until there is room for the period, then takes period.frames().
	/// Returns once it has them (or, a card that keeps time by waiting, once they are played); the engine may then render
	/// over them. The frames taken, or why the period wasn't:
	///   -EPIPE   the card ran dry, and is ready again: an underrun, and the period is offered again at once;
	///   -EAGAIN  offered again at once, and nothing counted;
	///   others   the card is gone (lost()), and the player ends.
	virtual long take(Period& period) = 0;
	/// On the player's thread, after take(): the frames it has and hasn't played yet, for the card clock (card_clock.h);
	/// -1 if it can't say. None, for a card that takes a period as it has played it.
	virtual long queued() { return 0; }
	/// From stop(), on its thread, once the player has ended: what take() has is played out, and the card closed.
	virtual void close() {}
};

struct Stats {
	size_t periods = 0;    // periods played
	size_t underruns = 0;  // the card ran dry
	bool realtime = false; // the player thread got SCHED_FIFO
	int32_t peak = 0;      // the loudest sample played, of either channel, as a magnitude (full scale is 2^31 - 1)
};

/// Starts the player on card, which outlives stop(). False if one plays already: stop() first.
bool startOn(Card& card);
/// Whether a player was started and not yet stopped, also if its card is lost. On the thread that starts and stops it.
bool playing();
/// From any thread: whether the card stopped playing for good since the start (unplugged). The player's thread has
/// ended; stop() still closes the card.
bool lost();
/// Stops the player, closes the card, then finishes HOST_AUDIO_TAP's file.
void stop();
/// The master recorder (master_record.h), or nullptr: what each period played is handed to after the card has taken
/// it, on the player's thread. From any thread; it returns once the player is out of the sink it replaced, so that one
/// may then be destroyed. HOST_AUDIO_TAP's raw copy is a sink of the same kind, kept by the ring itself.
void setSink(master_record::PeriodSink* sink);
/// From any thread: the card is played silence (true) until told otherwise (false), at its own pace, faded out and in
/// over a period. For while the engine stands still (a firmware freeze): the ring it no longer renders into would
/// otherwise play again and again, a loud buzz, as it does on a frozen Deluge. What the ring held is dropped, and no
/// period is counted late meanwhile.
void silence(bool silent);
/// The clock the ring's place is timed by (ring_position.h), in the host clock's ticks; null: the host clock. For
/// simulated time (simulated_time.h), which moves only as the scheduler idles. While the player waits for its card.
void setClock(uint64_t (*ticks)());
/// From any thread, while it plays too: the figures since the last start, as they are now.
Stats getStats();
/// From any thread while playing: the underruns so far and the loudest sample since the last call (host_audio_levels.h).
Levels takeLevels();
/// From any thread: the underruns since the last start, taking nothing (takeLevels() has one reader).
uint64_t underruns();
/// From any thread: when the card plays which frame (card_clock.h), in frames given to the card (framesTaken()) and
/// clockNow()'s time. False with no card, and for the first tenth of a second of one.
bool cardLine(CardLine& line);
/// From any thread: the frames the card has been given. Counted from the ring's place at the start, so frame n is in the
/// ring at n % RingPosition::kRing.
uint64_t framesTaken();
/// How near the card came to running dry since the last call (card_watch.h). From one thread.
CardWatch::Figures takeCardWatch();
/// Nanoseconds on the host's own crystal (CLOCK_MONOTONIC_RAW, which no NTP slews), or on setClock()'s clock.
int64_t clockNow();
/// SCHED_FIFO at this priority for the calling thread. False without CAP_SYS_NICE (e.g. docker --cap-add SYS_NICE).
bool makeRealtime(int priority);
} // namespace host_audio
