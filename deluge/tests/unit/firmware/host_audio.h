// The audio engine's codec on a Linux host (host_audio_alsa.cpp): plays the SSI TX ring to an ALSA device.
#pragma once
#include "host_audio_levels.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace master_record {
class PeriodSink;
}

namespace host_audio {
struct Stats {
	size_t periods = 0;   // periods played
	size_t underruns = 0; // the card ran dry
	bool realtime = false; // the player thread got SCHED_FIFO
	int32_t peak = 0;      // the loudest sample played, of either channel, as a magnitude (full scale is 2^31 - 1)
};
// Opens the ALSA device (e.g. "hw:EVO4") and starts playing the TX ring. "null" plays to no card, at the card's pace
// (the player sleeps a period's time after each): a PC with no sound card can run the engine, and record it. False, with the reason on stderr, if not;
// with whyNot given, the reason goes there and not to stderr (the engine's session tries again, and says so itself).
bool start(char const* device, std::string* whyNot = nullptr);
// From any thread: whether the card stopped playing for good since start() (unplugged: a write failed in a way ALSA
// can't recover from). The player's thread has ended; stop() still closes the device.
bool lost();
/// A card in place of ALSA's, for tests: the player hands it each period, as snd_pcm_writei() would be handed it.
class Output {
public:
	virtual ~Output() = default;
	/// Returns once the card has room for a period, before the player copies it out of the ring. Nothing by default: the
	/// card's write() waits instead.
	virtual void waitForRoom() {}
	/// frames frames of 4 channels (S32, interleaved). The frames taken, or -errno (-EPIPE: the card ran dry).
	virtual long write(int32_t const* frames, unsigned long count) = 0;
};
/// Starts playing the TX ring to output (which outlives stop()).
bool startOn(Output& output);
/// The master recorder (master_record.h), or nullptr: what each period played is handed to after the card has taken
/// it, on the player's thread. From any thread; it returns once the player is out of the sink it replaced, so that one
/// may then be destroyed. HOST_AUDIO_TAP's raw copy is a sink of the same kind, kept by host_audio itself.
void setSink(master_record::PeriodSink* sink);
/// From any thread: the card is played silence (true) until told otherwise (false), at its own pace, faded out and in
/// over a period. For while the engine stands still (a firmware freeze): the ring it no longer renders into would
/// otherwise play again and again, a loud buzz, as it does on a frozen Deluge. What the ring held is dropped, and no
/// period is counted late meanwhile.
void silence(bool silent);
/// The clock the ring's place is timed by (ring_position.h), in the host clock's ticks; null: the host clock. For
/// simulated time (simulated_time.h), which moves only as the scheduler idles. While the player waits for its card.
void setClock(uint64_t (*ticks)());
// Stops playing and closes the device.
void stop();
/// From any thread, while it plays too: the figures since the last start, as they are now.
Stats getStats();
// From any thread while playing: the underruns so far and the loudest sample since the last call (host_audio_levels.h).
Levels takeLevels();
// From any thread: the underruns since the card was last opened, taking nothing (takeLevels() has one reader).
uint64_t underruns();
// SCHED_FIFO at this priority for the calling thread. False without CAP_SYS_NICE (e.g. docker --cap-add SYS_NICE).
bool makeRealtime(int priority);
} // namespace host_audio
