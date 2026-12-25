// When a sample of the song is heard: the engine's own count of samples (AudioEngine::audioSampleTimer, which the song's
// ticks are timed by) put on the card clock (card_clock.h), through the codec's ring. On the firmware's thread, between
// two audio routines.
#pragma once
#include <cstdint>
#include <optional>

namespace song_clock {
/// The frame given to the sound card (host_audio::framesTaken()) that a sample of the song is, if the engine goes on as it
/// is: one that is late by a whole ring moves what it renders next by that much.
uint64_t frameOf(uint32_t sample);
/// When that sample is heard, on host_audio::clockNow()'s clock: as the sound card says it plays it. What comes after that
/// (its converters, a mixer) no software knows. Nothing without a card, or while its clock isn't known yet.
std::optional<int64_t> heardAt(uint32_t sample);
/// How long from now until the sample rendered next is heard, in seconds: the way from a render to the output.
std::optional<double> latency();
} // namespace song_clock
