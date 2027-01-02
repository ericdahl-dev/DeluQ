// The firmware's clock while there is no sound card (Dex rv9fstp5). The firmware has one clock for its UI timers, its pads'
// fades and how long a button was held: the samples it has rendered (AudioEngine::audioSampleTimer). Rendering goes by the
// codec, and a Deluge always has one. Here the codec is the sound card, and without one nothing is rendered, so that clock
// stood still: a popup never went, and the greyout of a song load never ended. Meanwhile the host's clock moves it on, at
// 44100 a second, always forwards. Once a card plays, the renders move it again, from where it is.
//
// Nothing is rendered for that, and what follows the sound doesn't see it:
// - A song that plays by its own clock stands still where it is. Its ticks are due at samples of the same timer, so they move
//   along with it: otherwise all of them would be done at once when the card is back. One that follows a MIDI clock is left
//   alone: that clock does go on, and its ticks are timed by this one.
// - What counts samples that were rendered reads rendered(), as the note repeat of a stopped song does.
// - In a stem export nothing is added: it ends a stem after 12 s of silence by this timer, and has its own time offline.
#pragma once
#include <cstdint>

namespace no_card_timer {

/// On the firmware's thread, between two of its renders, as often as the timer is to move: whether a sound card plays.
/// The time from one call without a card to the next is added.
void tick(bool cardPlaying);

/// AudioEngine::audioSampleTimer less all that was added to it: it moves only as the engine renders. It wraps as that does.
uint32_t rendered();

} // namespace no_card_timer
