// The part of what HeadlessTests' tests start from (known_start.h) that must hold through a test too: the engine never
// takes the machine's own delays for what a voice costs.
//
// It times each voice it starts, and keeps an average (AudioEngine::voiceStarted()). While that says there is no time for
// another, a note waits for the next render, which starts at least one. A test that renders by itself has no such render,
// and only more starts bring the average down: so after one start of 30 ms or more, on a machine that held the thread off
// then, its notes and those of the tests after it stayed silent (Dex 93rbypno). HeadlessTests links with
// --wrap=<voiceStarted()> (CMakeLists.txt), so here no start counts for more than 1 ms, 44 samples' time. A start takes a
// sample or two, and with the average at 44 there is still time: 128 are queued, and 48 must be left.
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <algorithm>
#include <cstdint>

// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming): the linker's names
extern "C" {
void __real__ZN11AudioEngine12voiceStartedEj(uint32_t ticksTaken);
void __wrap__ZN11AudioEngine12voiceStartedEj(uint32_t ticksTaken);
void __wrap__ZN11AudioEngine12voiceStartedEj(uint32_t ticksTaken) {
	constexpr uint32_t kMost = DELUGE_CLOCKS_PER / 1000;
	__real__ZN11AudioEngine12voiceStartedEj(std::min(ticksTaken, kMost));
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
