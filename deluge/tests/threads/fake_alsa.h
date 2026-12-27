// ALSA's functions as the sound card calls them (../unit/firmware/host_audio_alsa.cpp), for ThreadTests: the
// image has no 64-bit ALSA library, only its headers. Every call is written down, in order, and answered from the
// test's script; what each error means is as ALSA's documentation has it (snd_pcm_writei(), snd_pcm_recover()).
//
// The cards plugged in are the script's too: what each says of itself, and the shapes it plays in. What asks and changes
// nothing isn't written down (the shape, the cards' names). A card's controls are opened to be read only: any other way
// of opening them is refused here, so a card whose mixer could be touched fails the tests.
#pragma once
#include <alsa/asoundlib.h>
#include <cstdint>
#include <string>
#include <vector>

namespace fake_alsa {
/// A sample format, and the most channels the card plays in it.
struct Shape {
	snd_pcm_format_t format = SND_PCM_FORMAT_S32_LE;
	unsigned channels = 4;
};
/// A sound card; by default the EVO 4 as the engine has always opened it.
struct Card {
	std::string id = "EVO4";          ///< "hw:EVO4" opens it
	std::string name = "EVO4";        ///< For people
	std::string driver = "USB-Audio"; ///< The kernel's driver: a USB device's is always this
	bool playback = true;             ///< False: MIDI only, like the Push 2 and the Midihub
	std::vector<Shape> shapes = {{}};
	unsigned lowestRate = 44100;
	unsigned highestRate = 44100;
	unsigned long shortestPeriod = 32;
	int openResult = 0;
	int paramsResult = 0;
};
struct Script {
	std::vector<Card> cards;  ///< The cards plugged in. None: any device opens, with the EVO 4's shape
	int openResult = 0;       ///< snd_pcm_open()'s
	int paramsResult = 0;     ///< snd_pcm_hw_params()'s
	unsigned rate = 0;        ///< The rate the card settles on; 0: the one it is asked for
	unsigned long period = 0; ///< And the period
	int delayResult = 0;      ///< snd_pcm_delay()'s
	long delay = 0;           ///< And the frames it says are queued
	std::vector<long> writes; ///< Each snd_pcm_writei()'s answer, in order, or all it was given if that is less; `then` once they are used up
	long then = -ENODEV;
	int prepareResult = 0;    ///< snd_pcm_prepare()'s
	/// Once the writes are used up the card says nothing more, and isn't gone: a wait runs out; a write or a drain waits
	/// for it (as the kernel has it, for 10 s, then -EIO; here 2), or with snd_pcm_nonblock() is -EAGAIN at once.
	bool fallsSilent = false;
	double pace = 0;          ///< Frames a second the card really plays; 0: as fast as they are written
	double byItself = 0;      ///< Frames a second it plays by ticks(), a clock of its own; 0: that clock stands still
};
void start(Script script);
/// The host clock's ticks as a card with byItself tells them (host_audio::setClock()): on by a write's time with each one,
/// however long that takes here, so that half a minute of a card is over in a moment and always the same. Never goes back.
uint64_t ticks();
/// The calls since start(), once the player has stopped.
std::vector<std::string> const& calls();
/// The bytes the card took, of every write, once the player has stopped.
std::vector<unsigned char> const& taken();
/// The bytes of the last period written, once the player has stopped.
std::vector<unsigned char> const& lastPeriod();
} // namespace fake_alsa
