// The audio engine's codec on a Linux host: the Codec ring (codec_ring.h) played to a sound card (host_audio_alsa.cpp).
#pragma once
#include "codec_ring.h"
#include <string>

namespace host_audio {
/// In place of a device: any USB interface that can play the ring, found by what it can do and never by its name.
inline constexpr char const* kAnyInterface = "auto";
/// The ALSA buffer asked of a card, in frames: 4 of the ring's periods. As much again waits in USB, since the driver makes
/// transfers for all of it, so what is heard is that much later. Not less: with 3 periods the EVO 4 took a tenth of
/// its frames too few, and nothing counted it (docs/benchmarks/card-buffer.md).
inline constexpr unsigned kCardFrames = 128;
/// The buffer that a setting (DELUQ_CARD_FRAMES) asks for: 128, or 96 or 64, for a test only. Anything else is
/// kCardFrames, with the reason in refused.
unsigned cardFramesFrom(std::string const& setting, std::string& refused);
/// For the cards opened from now on. On the thread that starts and stops the card.
void setCardFrames(unsigned frames);
/// The buffer of the card that plays, as ALSA gave it; 0 with none, or the null card.
unsigned cardFrames();
/// Opens the ALSA device (e.g. "hw:EVO4") and starts playing the TX ring: the mix on its first two outputs, and on a
/// card with more than four the song's tracks on the pairs after them (track_ring.h); silence on the others. The device is asked for its shape: outputs, sample format, rate and shortest period. A card with no
/// 44.1 kHz is played at 48, converted on the player's thread (rate_converter.h), what is recorded isn't. One with no 32-frame
/// periods is played in the shortest it has, up to 1024, with more in its buffer: the engine has its periods taken one by one
/// all the same. No mixer control of any card is ever changed.
/// kAnyInterface: of the USB interfaces that can, the one with the most outputs. A card that isn't USB (HDMI, the
/// board's own codecs) and one that only has MIDI (the Push 2, the Midihub) are never opened.
/// "null" plays to no card, at the card's pace (the player sleeps a period's time after each): a PC with no sound card
/// can run the engine, and record it. False, with the reason on stderr, if not; with whyNot given, the reason goes there
/// and not to stderr (the engine's session tries again, and says so itself).
bool start(char const* device, std::string* whyNot = nullptr);
/// Words for the player about an interface at the wrong rate, 38 characters at most; empty if there is none, and if openAgain()
/// sees to it. "XR18 at 96 kHz: set 44.1 or 48": either the last start failed for that, or the card that plays runs at another
/// rate than it was opened at (Linux goes on with a mixer that keeps a clock of its own, and the song is then too fast and too
/// high). "XR18 is at 48 kHz: set it to 44.1": the same, of one that says it has 44.1 and nothing else. "EVO4 plays 9.8
/// % slow: replug it": the card that plays is off its own rate by more than any clock is. Both are measured (card_pace.h),
/// so ask often, on the thread that starts and stops the card; the first takes a second or two to tell, the second 20 to 30.
std::string const& wrongRate();
/// Whether the card that plays has to be closed and opened again, by the caller, to play right, as wrongRate() last measured
/// it; and why, in words for the log. Either it runs at 48 kHz though it took 44.1, or the other way round: it is opened at
/// what it runs at, if it takes that. Or it is off its own rate with a shorter buffer than kCardFrames asked for: that is
/// what is asked for from now on.
bool openAgain(std::string& why);
/// The pairs of outputs the card that plays has for tracks, besides the mix's; 0 with two or four outputs (the EVO 4's
/// third and fourth are its loopback), or no card. On the thread that starts and stops the card.
unsigned trackPairs();
/// On the player's thread, from its sink (setSink()): the frames written to the ALSA device and not played yet, those of
/// the period just taken among them, as ALSA says (snd_pcm_delay()); -1 with no device open, or if it can't say.
long framesInCard();
} // namespace host_audio
