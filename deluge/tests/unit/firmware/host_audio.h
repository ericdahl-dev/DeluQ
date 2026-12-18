// The audio engine's codec on a Linux host (host_audio_alsa.cpp): plays the SSI TX ring to an ALSA device.
#pragma once
#include "host_audio_levels.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace host_audio {
struct Stats {
	size_t periods = 0;   // periods played
	size_t underruns = 0; // the card ran dry
	bool realtime = false; // the player thread got SCHED_FIFO
	int32_t peak = 0;      // the loudest sample played, of either channel, as a magnitude (full scale is 2^31 - 1)
};
// Opens the ALSA device (e.g. "hw:EVO4") and starts playing the TX ring. False, with the reason on stderr, if not;
// with whyNot given, the reason goes there and not to stderr (the engine's session tries again, and says so itself).
bool start(char const* device, std::string* whyNot = nullptr);
// From any thread: whether the card stopped playing for good since start() (unplugged: a write failed in a way ALSA
// can't recover from). The player's thread has ended; stop() still closes the device.
bool lost();
// Stops playing and closes the device.
void stop();
Stats const& getStats();
// From any thread while playing: the underruns so far and the loudest sample since the last call (host_audio_levels.h).
Levels takeLevels();
// From any thread: the underruns since the card was last opened, taking nothing (takeLevels() has one reader).
uint64_t underruns();
// SCHED_FIFO at this priority for the calling thread. False without CAP_SYS_NICE (e.g. docker --cap-add SYS_NICE).
bool makeRealtime(int priority);
} // namespace host_audio
