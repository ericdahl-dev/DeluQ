// The voice benchmark (Dex hfb41yd4): how many synth voices the firmware's own engine keeps up with on this host, by
// scenario, as N goes up. Sample voices streaming off the card, and a kit of sample rows, aren't here: the hosted
// engine can't load a sample yet (docs/benchmarks/voices.md, "Blocked"). The bench profile (../firmware: headless, the
// Codec ring on the null card) runs it; docs/benchmarks/voices.md says what each figure means and why it is measured so.
//
// One step: N voices of a scenario, all held, started fresh; then the figures. In real time, the firmware's own main
// loop runs (its scheduler and the audio routine) against the null card; offline, the engine's
// render (AudioEngine::renderAudio()) is timed alone at a fixed block, paced to real time. The timing is the host's own
// (CLOCK_MONOTONIC around each call), never the engine's estimate of its load.
#pragma once
#include "model/mod_controllable/filters/filter_config.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host_audio {
class NullCard;
}

namespace voice_bench {

enum class Scenario {
	Raw,             ///< (a) subtractive synth, two saw oscillators, both filters off
	Filtered,        ///< (b) the same with the LPF and the HPF both running
	Fm,              ///< (c) FM synth, both modulators on
	Dx7Modern,       ///< (f) DX7 synth, dx7Patch() on the Modern engine (NEON on ARM), filters off
	Dx7Mki,          ///< (g) the same patch on the MkI engine (plain C everywhere), filters off
	Wavetable,       ///< (h) one wavetable oscillator between two of its waves, filters off
	// (i) raw with one filter running, so that its cost is this one's less raw's. Each ladder does its work in one of
	// several ways, by its resonance, so it is here at more than one
	Lp12,            ///< the 12 dB low-pass, a little resonance
	Lp24,            ///< the 24 dB low-pass, a little resonance (it doesn't saturate)
	Lp24Resonant,    ///< the same, a lot of resonance (it does)
	LpDrive,         ///< the 24 dB low-pass with drive, a little resonance
	LpDriveResonant, ///< the same, a lot of resonance and a high cutoff, where it runs at twice the rate
	Svf,             ///< the state variable filter as the low-pass (band), its morph at the bottom
	Hp,              ///< the high-pass ladder, a little resonance (it doesn't saturate)
	HpResonant,      ///< the same, a lot of resonance (it does)
};
/// The DX7 scenarios' patch (156 bytes, Dexed's unpacked voice), made here: algorithm 5, three pairs of a modulator on a
/// carrier, feedback 6 on operator 6, every operator heard and held level for as long as the note is.
std::array<uint8_t, 156> dx7Patch();
std::optional<Scenario> scenarioNamed(std::string_view name);
char const* nameOf(Scenario scenario);
/// raw, filtered, fm, dx7-modern, dx7-mki, wavetable
std::vector<Scenario> allScenarios();
/// raw, and it with each filter by itself: lp12, lp24, lp24-res, lpdrive, lpdrive-res, svf, hp, hp-res
std::vector<Scenario> filterScenarios();

/// A change of filter in held notes: the voice's low-pass and high-pass before and after.
struct FilterSwitch {
	char const* name;
	FilterMode lpfFrom, hpfFrom;
	FilterMode lpfTo, hpfTo;
	int32_t resonance; ///< on the knob, 0 to 50
};
std::vector<FilterSwitch> filterSwitches();

enum class Mode { Realtime, Offline };
enum class Limits {
	AsIs,   ///< the engine's culling as it is
	Lifted, ///< culling off for every render (AudioEngine::bypassCulling); direness still on
};

struct StepOptions {
	Scenario scenario = Scenario::Raw;
	int voices = 8;
	Mode mode = Mode::Realtime;
	size_t block = 128;          ///< Offline: the render block, in frames
	Limits limits = Limits::AsIs;
	/// Warm-up: the note-ons go in a few at a time (as many as a render may start, kMaxVoiceStartsPerRender), then the
	/// engine runs this long from the first before anything is measured; its direness and headroom count are reset at the
	/// end of it, and the ring's counts taken from there.
	double settleSeconds = 2.5;
	double measureSeconds = 10;  ///< Measured for this long after the warm-up
};

/// One step's figures. "Engine view": what the firmware's own state says (its direness, its voices, its headroom
/// count), which rests on its load estimate (renderCost, on the host clock). "Host view": the host's own clock and the
/// Codec ring's late periods, which don't.
struct Row {
	StepOptions options;
	std::string phase;      ///< The ramp's phase (coarse, bisect, confirm, hold), or offline / smoke: set by the caller
	int started = 0;        ///< Voices held at the end of the warm-up (engine view)
	int culledAtStart = 0;  ///< N - started: notes the engine let go of (or never started) in the warm-up
	int heldAtEnd = 0;      ///< Voices still held at the end
	int heldMin = 0;        ///< The fewest held at any 0.1 s slice of the measuring
	int culled = 0;         ///< started - heldMin: notes the engine let go of while measured (engine view)
	int lpfOn = 0;          ///< Held voices whose LPF ran in their last render (filterSet), at the end
	int hpfOn = 0;          ///< ... and HPF
	/// Held voices sounding from what the scenario is about, at the end: its oscillator or FM mode; for a DX7 one, a
	/// DX7 voice whose patch renders on the scenario's engine; for the wavetable, the bench's table. A step where any
	/// held voice isn't is invalid.
	int onEngine = 0;
	int direnessMax = 0;    ///< The highest AudioEngine::cpuDireness of the step (engine view)
	double direnessFirst = -1; ///< Seconds after the note-ons that it first went above 0, or -1
	/// Host view: late periods over the measuring (engine_late.h), the ones the card took before the engine had rendered
	/// them, as deluq counts them.
	uint64_t latePeriods = 0;
	uint64_t engineUnderruns = 0; ///< Engine view: renderHeadroom.underruns over the measuring
	uint64_t engineNearMisses = 0; ///< Engine view: renderHeadroom.nearMisses (renders started with < 16 queued)
	uint32_t engineMinQueued = 0; ///< Engine view: renderHeadroom.minQueued
	/// The engine-late counters' (engine_late.h, patch 0009) culls over the measuring, by path, and the direness rises.
	bool lateCountsRead = false;  ///< engine_late::read() answered, before and after
	uint64_t cullsHard = 0;
	uint64_t cullsSoft = 0;
	uint64_t cullsUnderMin = 0;
	uint64_t cullsSkipped = 0;    ///< Over the limit with culling bypassed (lifted): no voice culled
	uint64_t direnessRises = 0;
	uint64_t lateWakeUps = 0;     ///< The null card's own over the measuring: the machine's lateness, not the engine's
	size_t calls = 0;             ///< Audio routine calls (realtime) or blocks (offline) timed
	size_t rendering = 0;         ///< Of them, those that rendered anything
	double meanUs = 0, p99Us = 0, p999Us = 0, worstUs = 0; ///< Host clock, each call / block
	double p999Ratio = 0, worstRatio = 0; ///< Each rendering call's time over its budget: what it rendered, in time
	double budgetUs = 0;          ///< Offline: the block's time. Realtime: a full ring, 128 frames
	double loadPercent = 0;       ///< Time in calls (or renders) over the measured time
	double peak = 0;              ///< The loudest sample played over the measuring, 0 to 1 (realtime)
	uint32_t guardGivenUp = 0;    ///< Times the spin guard made the firmware's thread ordinary in the step (ADR 0009)
	/// Slices of the measuring after which the firmware's thread was an ordinary one, though the main loop runs it
	/// real-time (realtime): another thread could have held it up, which deluq's own, real-time all along, never sees.
	uint32_t ordinarySlices = 0;
	/// False when the step's timing can't be trusted: the spin guard gave up the firmware thread's real-time priority,
	/// it was ordinary between slices, or the null card woke late (realtime). Such a step neither passes nor fails a ramp: it is run again.
	bool valid = true;
	std::string note;             ///< Why the step stopped short, or isn't valid
};

/// Whether a step holds N. Limits as is: all N started and none culled, no late period ("sustained").
/// Lifted: all N started and no late period (the "lifted ceiling"). Near misses don't decide it; they are
/// reported. An invalid step doesn't pass.
bool passed(Row const& row);

class Bench {
public:
	/// Boots the firmware (once) and starts the Codec ring on card, which outlives the bench; runs the main loop a moment
	/// so the start-up song's task is done. Then why() is empty, or says what failed.
	explicit Bench(host_audio::NullCard& card);
	~Bench();
	std::string const& why() const { return why_; }

	/// A stop asked for (host_stop.h) ends the step early: its row is of no use then.
	Row run(StepOptions const& options);

	/// What a chord's start costs: `voices` notes on at the start of one render of `block` frames, over silence, then
	/// the renders after it. The engine starts as many as one render may (kMaxVoiceStartsPerRender) and the rest in the
	/// next ones; in a song it starts fewer when it reckons it has no time for them, so this is the worst case. Each render's time, its voice starts included, over `chords` chords.
	struct NoteOnCost {
		static constexpr size_t kRenders = 8; ///< timed, from the one the notes start in
		std::array<double, kRenders> medianUs{};
		std::array<double, kRenders> p99Us{};
		std::array<int, kRenders> started{}; ///< voices started by the end of it (the fewest of any chord)
		double steadyUs = 0;                 ///< the median render once all of them sound
		double budgetUs = 0;                 ///< a render's own time
		int held = 0;                        ///< voices held at the end (the fewest of any chord)
		std::string note;                    ///< why it stopped short
	};
	/// soundsAtOnce: Voice::soundsAtOnce (engine patch 0018) while it is measured, put back after.
	NoteOnCost noteOnCost(Scenario scenario, int voices, size_t block, bool soundsAtOnce, int chords = 200);

	/// What a change of filter in held notes costs: `voices` two-saw voices held on one filter, then on another, `times`
	/// times over, at this resonance (0 to 50). The first render after a change sets the filter up and fades it in.
	struct SwitchCost {
		double firstUs = 0, firstP99Us = 0, firstWorstUs = 0; ///< the first render after the change
		double secondUs = 0;                                  ///< the median of the next one
		double steadyUs = 0;                                  ///< and of those from 1024 frames on, the fade over
		double budgetUs = 0;                                  ///< a render's own time
		int running = 0;  ///< voices on the filter changed to, at the end (the fewest after any change)
		std::string note; ///< why it stopped short
	};
	SwitchCost switchCost(FilterSwitch const& change, int voices, size_t block, int times = 60);

	/// For the CPU the firmware's thread is pinned to (the bench's own: the caller pins), the host's description.
	static std::string hostDescription();

private:
	struct Impl;
	host_audio::NullCard& card_;
	Impl* impl_;
	std::string why_;
};

/// The ramp's plan (realtime): which N to run next, from each step's pass or fail. Coarse steps from `from` up by
/// `step`; a failed N is run again, and fails if it fails 2 of 3 (pass, or fail-pass-pass, passes). Then, from the last
/// N that passed and the first that failed, halves the gap down to `resolution`; then confirms the edge with
/// `confirmRuns` long runs, 2 of which must pass, moving down while it doesn't: by `resolution`, then twice as far each
/// time, since a long run takes a minute and one stray underrun in it fails it.
struct RampOptions {
	int from = 8;
	int step = 8;
	int to = 0;          ///< The highest N the coarse ramp tries; 0: no limit (stop it with stopCoarse())
	int resolution = 2;
	bool bisect = true;  ///< Halve the gap between the last pass and the first fail
	int confirmRuns = 3; ///< 0: no confirming
};
enum class Phase { Coarse, Bisect, Confirm };
struct Probe {
	int voices = 0;
	Phase phase = Phase::Coarse;
};
class Ramp {
public:
	explicit Ramp(RampOptions options);
	/// The next N to run, or nothing when the plan is done.
	std::optional<Probe> next() const;
	/// That N's result.
	void record(bool passed);
	/// Ends the coarse ramp (a time cap) as if it had reached `to`; not while a failed N waits to be run again, which
	/// decides it first.
	void stopCoarse();
	/// The largest N that held (confirmed, when confirming), or 0.
	int edge() const { return lastGood_; }
	/// The smallest N that failed, or 0 if none did.
	int firstBad() const { return firstBad_; }
	bool confirmed() const { return confirmed_; }
	/// How it ended, in words: "a limit" (the N that held and the one that failed), or "only a floor" (nothing failed)
	/// and what stopped it: the real limit is higher.
	std::string ending() const;

private:
	void decided(bool held);
	void startConfirm();
	bool startBisect();
	RampOptions options_;
	Phase phase_ = Phase::Coarse;
	int current_ = 0;
	int lastGood_ = 0;
	int firstBad_ = 0;
	int passes_ = 0, fails_ = 0; ///< This N's runs so far
	bool done_ = false;
	int confirmDrop_ = 0; ///< How far the last failed confirm moved down
	bool confirmed_ = false;
	bool capped_ = false; ///< The time cap ended the coarse ramp
};
char const* nameOf(Phase phase);

/// How long a ramp's steps run, for its time estimate.
struct RampTiming {
	double settleSeconds = 2.5;
	double stepSeconds = 10;     ///< Each coarse and halving step's measuring
	double confirmSeconds = 60;  ///< Each confirm's
	double timeCapSeconds = 0;   ///< The coarse ramp stops once it has run this long; 0: no cap
	double holdSeconds = 0;      ///< A hold at the edge after it, if any
};
constexpr double kStepOverheadSeconds = 0.3; ///< Each step's own: the voices let go of before and after, the note-ons
constexpr double kStartSeconds = 1.5;        ///< A VoiceBench process's start: the firmware's boot and first second
/// The longest the ramp takes, retries aside (each adds a step); the time cap bounds the coarse ramp.
double estimateRampSeconds(RampOptions const& ramp, RampTiming const& timing);
/// An offline curve: `points` N values at each of `blocks` block sizes.
double estimateOfflineSeconds(int points, int blocks, double settleSeconds, double stepSeconds);

/// The offline cost curve's straight-line fit (least squares) of microseconds a block against N, and the N it predicts
/// fills the block's budget.
struct CostFit {
	double slopeUs = 0;     ///< Each voice's cost a block
	double interceptUs = 0; ///< The block's cost with no voices
	int predictedMax = 0;   ///< (budget - intercept) / slope, rounded down; 0 if the fit can't say
};
CostFit fitCost(std::vector<std::pair<int, double>> const& points, double budgetUs);

/// The table's header and a row, as Markdown, and as CSV.
std::string markdownHeader();
std::string markdownRow(Row const& row);
std::string csvHeader();
std::string csvRow(Row const& row);

} // namespace voice_bench
