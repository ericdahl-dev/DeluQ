// The voice benchmark (Dex hfb41yd4): how many synth voices the firmware's own engine keeps up with on this host, by
// scenario, as N goes up. Sample voices streaming off the card, and a kit of sample rows, aren't here: the hosted
// engine can't load a sample yet (docs/benchmarks/voices.md, "Blocked"). The bench profile (../firmware: headless, with the paced null codec in place of
// ALSA) runs it; docs/benchmarks/voices.md says what each figure means and why it is measured so.
//
// One step: N voices of a scenario, all held, started fresh; then the figures. In real time, the firmware's own main
// loop runs (its scheduler and the audio routine) against the null codec; offline, the engine's
// render (AudioEngine::renderAudio()) is timed alone at a fixed block, paced to real time. The timing is the host's own
// (CLOCK_MONOTONIC around each call), never the engine's estimate of its load.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace voice_bench {

enum class Scenario {
	Raw,             ///< (a) subtractive synth, two saw oscillators, both filters off
	Filtered,        ///< (b) the same with the LPF and the HPF both running
	Fm,              ///< (c) FM synth, both modulators on
};
std::optional<Scenario> scenarioNamed(std::string_view name);
char const* nameOf(Scenario scenario);
/// raw, filtered, fm
std::vector<Scenario> allScenarios();

enum class Mode { Realtime, Offline };
enum class Limits {
	AsIs,   ///< the engine's culling as it is
	Lifted, ///< culling off for every render (the null codec sets AudioEngine::bypassCulling); direness still on
};

struct StepOptions {
	Scenario scenario = Scenario::Raw;
	int voices = 8;
	Mode mode = Mode::Realtime;
	size_t block = 128;          ///< Offline: the render block, in frames
	Limits limits = Limits::AsIs;
	double settleSeconds = 2;    ///< At most this long for all N voices to start
	double measureSeconds = 3;   ///< Timed for this long once they have
};

/// One step's figures. "Engine view": what the firmware's own state says (its direness, its voices, its headroom
/// count), which rests on its load estimate (renderCost, on the host clock). "Host view": the host's own clock and the
/// null codec's count, which don't.
struct Row {
	StepOptions options;
	int started = 0;        ///< Voices held when the measuring began (engine view)
	int heldAtEnd = 0;      ///< Voices still held at the end
	int heldMin = 0;        ///< The fewest held at any slice of the step after all had started, or since note-on
	int culled = 0;         ///< N - heldMin: notes the engine let go of while held (engine view)
	int lpfOn = 0;          ///< Held voices whose LPF ran in their last render (filterSet), at the end
	int hpfOn = 0;          ///< ... and HPF
	int direnessMax = 0;    ///< The highest AudioEngine::cpuDireness of the step (engine view)
	double direnessFirst = -1; ///< Seconds after the note-ons that it first went above 0, or -1
	uint64_t codecUnderruns = 0;  ///< Host view: periods the null codec took before the engine had rendered them
	uint64_t engineUnderruns = 0; ///< Engine view: renderHeadroom.underruns over the measuring
	uint64_t latePeriods = 0;     ///< The null codec's own late wake-ups over the measuring
	size_t calls = 0;             ///< Audio routine calls (realtime) or blocks (offline) timed
	size_t rendering = 0;         ///< Of them, those that rendered anything
	double meanUs = 0, p99Us = 0, p999Us = 0, worstUs = 0; ///< Host clock, each call / block
	double p999Ratio = 0, worstRatio = 0; ///< Each rendering call's time over its budget: what it rendered, in time
	double budgetUs = 0;          ///< Offline: the block's time. Realtime: a full ring, 128 frames
	double loadPercent = 0;       ///< Time in calls (or renders) over the measured time
	double peak = 0;              ///< The null codec's loudest sample over the measuring, 0 to 1 (realtime)
	uint32_t guardGivenUp = 0;    ///< Times the spin guard made the firmware's thread ordinary in the step (ADR 0009)
	std::string note;             ///< Why the step stopped short, if it did
};

class Bench {
public:
	/// Boots the firmware (once) and the paced null codec; runs the main loop a moment so the
	/// start-up song's task is done. Then why() is empty, or says what failed.
	Bench();
	~Bench();
	std::string const& why() const { return why_; }

	Row run(StepOptions const& options);

	/// For the CPU the firmware's thread is pinned to (the bench's own: the caller pins), the host's description.
	static std::string hostDescription();

private:
	struct Impl;
	Impl* impl_;
	std::string why_;
};

/// The table's header and a row, as Markdown, and as CSV.
std::string markdownHeader();
std::string markdownRow(Row const& row);
std::string csvHeader();
std::string csvRow(Row const& row);

} // namespace voice_bench
