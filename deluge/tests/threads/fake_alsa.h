// ALSA's PCM functions as the EVO 4's card calls them (../unit/firmware/host_audio_alsa.cpp), for ThreadTests: the
// image has no 64-bit ALSA library, only its headers. Every call is written down, in order, and answered from the
// test's script; what each error means is as ALSA's documentation has it (snd_pcm_writei(), snd_pcm_recover()).
#pragma once
#include <string>
#include <vector>

namespace fake_alsa {
struct Script {
	int openResult = 0;       ///< snd_pcm_open()'s
	int paramsResult = 0;     ///< snd_pcm_hw_params()'s
	unsigned rate = 44100;    ///< The rate the card settles on
	unsigned long period = 32; ///< And the period
	int delayResult = 0;      ///< snd_pcm_delay()'s
	long delay = 0;           ///< And the frames it says are queued
	std::vector<long> writes; ///< Each snd_pcm_writei()'s answer, in order; -ENODEV once they are used up
};
void start(Script script);
/// The calls since start(), once the player has stopped.
std::vector<std::string> const& calls();
} // namespace fake_alsa
