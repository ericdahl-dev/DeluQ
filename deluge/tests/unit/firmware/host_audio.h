// The audio engine's codec on a Linux host: the Codec ring (codec_ring.h) played to a sound card (host_audio_alsa.cpp).
#pragma once
#include "codec_ring.h"
#include <string>

namespace host_audio {
// Opens the ALSA device (e.g. "hw:EVO4") and starts playing the TX ring. "null" plays to no card, at the card's pace
// (the player sleeps a period's time after each): a PC with no sound card can run the engine, and record it. False, with the reason on stderr, if not;
// with whyNot given, the reason goes there and not to stderr (the engine's session tries again, and says so itself).
bool start(char const* device, std::string* whyNot = nullptr);
} // namespace host_audio
