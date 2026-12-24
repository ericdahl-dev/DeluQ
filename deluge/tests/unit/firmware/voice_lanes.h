// The voices' lanes (docs/studies/multicore.md): a sound's voices rendered on several cores at once. A study's
// prototype, built only with DELUQ_LANES.
//
// Nothing in the engine calls this. The linker sends the engine's own call of Voice::render(), in Sound::render()'s loop
// over a sound's voices, here (--wrap, CMakeLists.txt). On the call for a sound's first voice all of its voices are
// rendered, by the firmware's thread and the helpers together, and the calls for the others are answered with what theirs
// gave. So everything else in the engine still runs on the firmware's thread, in the order it always did.
//
// What it promises its caller (Sound::render()):
// - the sound's buffer, each voice's state and each answer are the same whatever the number of lanes, to the bit;
// - the firmware's thread never waits for a helper that hasn't begun: it takes the voices nobody has taken. It waits
//   only for voices already being rendered, and counts how long (Stats::worstWaitUs);
// - a voice that would touch what all voices share (one that reads samples, the inputs or a string's memory, or whose
//   note has locks) is rendered as upstream renders it, on the firmware's thread, at its own call. Synth modes and
//   oscillators this file doesn't name are such, so one that upstream adds is, until somebody has looked at it.
// - helpers cost nothing while a song fits on one core: they sleep until the voices' work, all lanes' together, passes
//   kHelpFrom of the time it is for, and again once it has been under kHelpUntil for kHelpForSamples. That work is the
//   same whether helpers do part of it or not, so helping doesn't switch itself off. The sound doesn't depend on it.
// With one lane (the default) every call goes straight to the engine's function.
#pragma once
#include <cstdint>
#include <string>

namespace voice_lanes {
/// The firmware's thread is lane 0, so `lanes` - 1 helpers are started; 1 stops them. At most kMostLanes. Called on the
/// firmware's thread, between renders. DELUQ_LANES in the environment is the number a program starts with.
constexpr int kMostLanes = 3; // of 4 cores: one is always left to the rest of the board
void set(int lanes);
/// The lanes' way of rendering with no helper: what any number of lanes must match to the bit. DELUQ_LANES=solo.
void solo();

constexpr float kHelpFrom = 0.35F;
constexpr float kHelpUntil = 0.20F;
constexpr uint32_t kHelpForSamples = 2 * 44100;
/// Helpers help however little there is to do: for tests and measurements. DELUQ_LANES_ALWAYS=1.
void helpAlways(bool always);

struct Stats {
	int lanes = 1;
	uint64_t sounds = 0;       ///< Sounds whose voices were shared out
	uint64_t voices = 0;       ///< Their voices
	uint64_t helped = 0;       ///< Of them, those a helper rendered
	uint64_t turnedOn = 0;     ///< Times helping went from off to on
	uint64_t spunUs = 0;       ///< CPU time helpers spent waiting awake
	uint64_t workedUs = 0;     ///< Time spent on shared-out voices, all lanes together
	uint64_t aloneVoices = 0;  ///< Voices rendered as upstream does, with more than one lane set
	uint64_t misfits = 0;      ///< Calls that weren't the one foreseen: the lanes then turn themselves off
	uint64_t longWaits = 0;    ///< Waits over kLongWaitUs; at kLongWaitsAllowed the lanes turn themselves off
	double worstWaitUs = 0;    ///< The longest the firmware's thread waited for voices helpers had begun
	bool realtime = false;     ///< Every helper got the firmware thread's priority
};
constexpr double kLongWaitUs = 300;
constexpr uint64_t kLongWaitsAllowed = 20;
Stats stats();
void resetStats();
/// One line, for a log.
std::string describe();
} // namespace voice_lanes
