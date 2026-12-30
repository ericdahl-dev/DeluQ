// VoiceBench (Dex hfb41yd4): how many voices of each synth scenario the engine holds, on this host
// (docs/benchmarks/voices.md says what each figure means). Prints a Markdown row a step and, with --csv, a CSV row.
//
// Realtime (the default): a ramp per scenario and limits (voice_bench.h, Ramp): coarse steps up from --from by --step
// (to --to, or until --time-cap seconds have gone, if --to is 0), a failed N run again (2 of 3), the gap to the first
// failure halved down to --resolution, then the edge confirmed with --confirm-runs runs of --confirm-seconds; then,
// with --hold-seconds, one more run at the edge for that long (a thermal hold).
// Offline (--mode offline): the engine's render alone, timed at each block size in --block for each N in --voices, and
// a straight-line fit of its cost per block.
// Note-on (--mode note-on): what a chord's start costs, for each N in --voices and block in --block, with voices
// sounding from the render after their note's (upstream's way) and from the note's own (engine patch 0018).
// Switch (--mode switch, with --scenario raw): what the first renders after a change of filter in held notes cost, for
// each change (filterSwitches()), each N in --voices and block in --block.
//
//   VoiceBench [--scenario raw,filtered,fm,dx7-modern,dx7-mki,wavetable|all|filters] [--limits asis|lifted|both]
//              [--mode realtime|offline|note-on|switch]
//              [--from 8] [--step 8] [--to 0] [--time-cap 600] [--resolution 2] [--no-bisect] [--confirm-runs 3]
//              [--confirm-seconds 60] [--hold-seconds 0] [--seconds 10] [--settle 2.5]
//              [--voices 8,16,32,64] [--block 32,128] [--cpu N] [--pacer-cpu N]
//              [--allow-ordinary]
//              [--csv FILE] [--env FILE] [--estimate]
//
// --scenario filters: raw, and it with each filter by itself (lp12, lp24, lp24-res, lpdrive, lpdrive-res, svf, hp, hp-res),
// which may also be named singly; all leaves them out.
//
// Each scenario and limits runs in a process of its own (this program again, with --child), so no scenario's synths
// are in the song while another's are measured. The firmware's thread runs pinned to --cpu (default the last CPU),
// SCHED_FIFO (ADR 0009); the Codec ring's player, which the null card paces, on --pacer-cpu (default the one before).
// Without real-time priority for both it stops, unless --allow-ordinary. --estimate prints how long the run will take at most, and stops.
#include "host_realtime.h"
#include "host_stop.h"
#include "null_card.h"
#include "voice_bench.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <sched.h>
#include <spawn.h>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#ifndef VOICE_BENCH_BUILD
#define VOICE_BENCH_BUILD "unknown"
#endif

extern char** environ;
using namespace voice_bench;

namespace {
[[noreturn]] void usage(std::string const& why) {
	std::fprintf(stderr, "VoiceBench: %s (the options are listed at the top of voice_bench_main.cpp)\n", why.c_str());
	std::_Exit(2);
}

std::vector<std::string> split(std::string const& list) {
	std::vector<std::string> out;
	size_t at = 0;
	while (at <= list.size()) {
		size_t const comma = list.find(',', at);
		out.push_back(list.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
		if (comma == std::string::npos) {
			break;
		}
		at = comma + 1;
	}
	return out;
}

bool pinTo(int cpu) {
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	return pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0;
}

double now() {
	timespec t{};
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

struct Options {
	std::vector<Scenario> scenarios = allScenarios();
	std::vector<Limits> limits = {Limits::AsIs, Limits::Lifted};
	Mode mode = Mode::Realtime;
	bool noteOn = false; ///< --mode note-on
	bool switching = false; ///< --mode switch
	RampOptions ramp;
	RampTiming timing;
	std::vector<int> voices = {8, 16, 32, 64};
	std::vector<size_t> blocks = {32, 128};
	int cpu = (int)sysconf(_SC_NPROCESSORS_ONLN) - 1;
	int pacerCpu = -1;
	bool allowOrdinary = false;
	bool child = false;
	bool estimateOnly = false;
	std::string csv;
	std::string env;
};

double estimate(Options const& o) {
	if (o.switching) {
		constexpr double kEach = 1.0; // 60 changes of some 1100 frames each, and the notes' start
		return kStartSeconds + kEach * (double)(filterSwitches().size() * o.voices.size() * o.blocks.size());
	}
	if (o.noteOn) {
		constexpr double kEach = 30; // The chords themselves take a few seconds
		return kEach * (double)(o.scenarios.size() * o.limits.size());
	}
	if (o.mode == Mode::Offline) {
		return (double)o.scenarios.size()
		       * estimateOfflineSeconds((int)o.voices.size(), (int)o.blocks.size(), o.timing.settleSeconds,
		                                o.timing.stepSeconds);
	}
	return (double)(o.scenarios.size() * o.limits.size()) * estimateRampSeconds(o.ramp, o.timing);
}

std::FILE* openCsv(std::string const& path) {
	if (path.empty()) {
		return nullptr;
	}
	std::FILE* f = std::fopen(path.c_str(), "a");
	if (f == nullptr) {
		std::fprintf(stderr, "VoiceBench: can't write %s\n", path.c_str());
		std::_Exit(1);
	}
	return f;
}

void emit(std::FILE* csv, Row const& row) {
	std::printf("%s\n", markdownRow(row).c_str());
	if (csv != nullptr) {
		std::fprintf(csv, "%s\n", csvRow(row).c_str());
		std::fflush(csv);
	}
}

// A row for each chord, block and way of starting: the first four renders and the held one, in % of the render's time.
void noteOnTable(Bench& bench, Options const& o) {
	std::printf("| scenario | notes | block | sounds | 1st %% (p99) | 2nd %% (p99) | 3rd %% (p99) | 4th %% (p99) | held %% | "
	            "started by 1st, 2nd, 3rd, 4th |\n|---|---|---|---|---|---|---|---|---|---|\n");
	for (int const n : o.voices) {
		for (size_t const block : o.blocks) {
			for (bool const atOnce : {false, true}) {
				if (host_stop::requested()) {
					return;
				}
				auto const cost = bench.noteOnCost(o.scenarios[0], n, block, atOnce);
				if (!cost.note.empty() || cost.held < n) {
					std::printf("<!-- %s, %d notes: %s, %d held -->\n", nameOf(o.scenarios[0]), n, cost.note.c_str(),
					            cost.held);
				}
				std::printf("| %s | %d | %zu | %s ", nameOf(o.scenarios[0]), n, block, atOnce ? "at once" : "next render");
				for (size_t k = 0; k < 4; k++) {
					std::printf("| %.1f (%.1f) ", 100 * cost.medianUs[k] / cost.budgetUs, 100 * cost.p99Us[k] / cost.budgetUs);
				}
				std::printf("| %.1f | %d, %d, %d, %d |\n", 100 * cost.steadyUs / cost.budgetUs, cost.started[0],
				            cost.started[1], cost.started[2], cost.started[3]);
			}
		}
	}
}

// A row for each change of filter and block: the renders after it, and the held ones, in microseconds.
void switchTable(Bench& bench, Options const& o) {
	std::printf("| change | resonance | voices | block | budget us | 1st us (p99, worst) | 2nd us | held us |\n"
	            "|---|---|---|---|---|---|---|---|\n");
	for (FilterSwitch const& change : filterSwitches()) {
		for (int const n : o.voices) {
			for (size_t const block : o.blocks) {
				if (host_stop::requested()) {
					return;
				}
				auto const cost = bench.switchCost(change, n, block);
				if (!cost.note.empty() || cost.running < n) {
					std::printf("<!-- %s: %s, %d of %d changed -->\n", change.name, cost.note.c_str(), cost.running, n);
				}
				std::printf("| %s | %d | %d | %zu | %.1f | %.1f (%.1f, %.1f) | %.1f | %.1f |\n", change.name,
				            (int)change.resonance, n, block, cost.budgetUs, cost.firstUs, cost.firstP99Us,
				            cost.firstWorstUs, cost.secondUs, cost.steadyUs);
				std::fflush(stdout);
			}
		}
	}
}

// One scenario and limits (realtime) or one scenario (offline, note-on), in this process.
int runChild(Options const& o) {
	bool const locked = mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
	host_audio::NullCard card(o.pacerCpu);
	Bench bench(card);
	if (!bench.why().empty()) {
		std::fprintf(stderr, "VoiceBench: %s\n", bench.why().c_str());
		return 1;
	}
	bool const firmwareRealtime = host_realtime::stats().realtime;
	bool const pacerRealtime = host_audio::getStats().realtime;
	bool const pinned = pinTo(o.cpu);
	bool const pacerPinned = card.pinned();
	std::printf("<!-- %s: firmware thread %s, CPU %d %s; pacer %s, CPU %d %s; memory %s -->\n", nameOf(o.scenarios[0]),
	            firmwareRealtime ? "SCHED_FIFO" : "ORDINARY", o.cpu, pinned ? "pinned" : "NOT pinned",
	            pacerRealtime ? "SCHED_FIFO" : "ORDINARY", o.pacerCpu, pacerPinned ? "pinned" : "NOT pinned",
	            locked ? "locked" : "NOT locked");
	if ((!firmwareRealtime || !pacerRealtime) && !o.allowOrdinary) {
		std::fprintf(stderr, "VoiceBench: no real-time priority (the firmware thread %s, the pacer %s): the timing "
		                     "wouldn't mean anything. Grant rtprio (limits.d, or docker --cap-add SYS_NICE --ulimit "
		                     "rtprio=95), or pass --allow-ordinary to run anyway.\n",
		             firmwareRealtime ? "has it" : "hasn't", pacerRealtime ? "has it" : "hasn't");
		return 3;
	}
	std::FILE* csv = openCsv(o.csv);
	Scenario const scenario = o.scenarios[0];
	if (o.noteOn) {
		noteOnTable(bench, o);
		return 0;
	}
	if (o.switching) {
		switchTable(bench, o);
		return 0;
	}
	if (o.mode == Mode::Offline) {
		for (size_t block : o.blocks) {
			std::vector<std::pair<int, double>> points;
			double budget = 0;
			for (int n : o.voices) {
				if (host_stop::requested()) {
					break;
				}
				StepOptions s{.scenario = scenario, .voices = n, .mode = Mode::Offline, .block = block,
				              .limits = Limits::Lifted, .settleSeconds = o.timing.settleSeconds,
				              .measureSeconds = o.timing.stepSeconds};
				Row row = bench.run(s);
				if (host_stop::requested()) {
					break; // cut short: no row
				}
				row.phase = "offline";
				emit(csv, row);
				points.emplace_back(n, row.meanUs);
				budget = row.budgetUs;
			}
			CostFit const fit = fitCost(points, budget);
			std::printf("<!-- FIT %s block %zu: %.2f us a voice + %.1f us, budget %.1f us: predicted N_max %d -->\n",
			            nameOf(scenario), block, fit.slopeUs, fit.interceptUs, budget, fit.predictedMax);
		}
		return 0;
	}
	Limits const limits = o.limits[0];
	Ramp ramp(o.ramp);
	double const start = now();
	int invalidInARow = 0;
	while (auto probe = ramp.next()) {
		if (host_stop::requested()) {
			break;
		}
		if (probe->phase == Phase::Coarse && o.timing.timeCapSeconds > 0 && now() - start > o.timing.timeCapSeconds) {
			// Not while a failed step waits for its retry: then the loop runs it, and comes back here after.
			ramp.stopCoarse();
			auto const after = ramp.next();
			if (!after || after->phase != Phase::Coarse) {
				continue;
			}
		}
		StepOptions s{.scenario = scenario, .voices = probe->voices, .mode = Mode::Realtime, .limits = limits,
		              .settleSeconds = o.timing.settleSeconds,
		              .measureSeconds = probe->phase == Phase::Confirm ? o.timing.confirmSeconds : o.timing.stepSeconds};
		Row row = bench.run(s);
		if (host_stop::requested()) {
			break; // cut short: neither a pass nor a failure, and no row
		}
		row.phase = nameOf(probe->phase);
		emit(csv, row);
		// An invalid step says nothing either way: it runs again, three times at most, then counts as a failure.
		if (!row.valid && ++invalidInARow < 3) {
			continue;
		}
		invalidInARow = 0;
		ramp.record(passed(row));
	}
	std::printf("<!-- EDGE %s %s: %d%s; %s -->\n", nameOf(scenario), limits == Limits::AsIs ? "asis" : "lifted",
	            ramp.edge(), ramp.confirmed() ? " (confirmed)" : "", ramp.ending().c_str());
	if (o.timing.holdSeconds > 0 && ramp.edge() > 0 && !host_stop::requested()) {
		StepOptions s{.scenario = scenario, .voices = ramp.edge(), .mode = Mode::Realtime, .limits = limits,
		              .settleSeconds = o.timing.settleSeconds, .measureSeconds = o.timing.holdSeconds};
		Row row = bench.run(s);
		row.phase = "hold";
		if (!host_stop::requested()) {
			emit(csv, row);
		}
	}
	if (csv != nullptr) {
		std::fclose(csv);
	}
	return 0;
}

// This program again for one scenario and limits; its status.
int spawnChild(std::vector<std::string> args) {
	std::vector<char*> argv;
	for (auto& a : args) {
		argv.push_back(a.data());
	}
	argv.push_back(nullptr);
	pid_t pid = 0;
	if (posix_spawn(&pid, "/proc/self/exe", nullptr, nullptr, argv.data(), environ) != 0) {
		std::fprintf(stderr, "VoiceBench: couldn't start itself again\n");
		return 1;
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0) {}
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
} // namespace

int main(int argc, char** argv) {
	host_stop::install();
	std::setvbuf(stdout, nullptr, _IOLBF, 0);
	Options o;
	o.ramp.to = 0;
	o.timing.timeCapSeconds = 600;
	std::vector<std::string> passOn = {argv[0]}; // what each child gets, but its scenario and limits
	for (int i = 1; i < argc; i++) {
		std::string const arg = argv[i];
		auto value = [&]() -> std::string {
			if (i + 1 >= argc) {
				usage("no value after " + arg);
			}
			return argv[++i];
		};
		auto number = [&]() { return std::atof(value().c_str()); };
		size_t const before = (size_t)i;
		if (arg == "--scenario") {
			std::string const list = value();
			if (list == "filters") {
				o.scenarios = filterScenarios();
			}
			else if (list != "all") {
				o.scenarios.clear();
				for (auto const& name : split(list)) {
					auto s = scenarioNamed(name);
					if (!s) {
						usage("no scenario " + name);
					}
					o.scenarios.push_back(*s);
				}
			}
			continue;
		}
		if (arg == "--limits") {
			std::string const l = value();
			o.limits = l == "asis" ? std::vector{Limits::AsIs}
			           : l == "lifted" ? std::vector{Limits::Lifted}
			           : l == "both" ? std::vector{Limits::AsIs, Limits::Lifted}
			                         : (usage("--limits is asis, lifted or both"), std::vector<Limits>{});
			continue;
		}
		if (arg == "--child") {
			o.child = true;
			continue;
		}
		if (arg == "--estimate") {
			o.estimateOnly = true;
			continue;
		}
		if (arg == "--csv") {
			o.csv = value();
		}
		else if (arg == "--env") {
			o.env = value();
			continue; // the parent's only
		}
		else if (arg == "--mode") {
			std::string const m = value();
			if (m != "realtime" && m != "offline" && m != "note-on" && m != "switch") {
				usage("--mode is realtime, offline, note-on or switch");
			}
			o.noteOn = m == "note-on";
			o.switching = m == "switch";
			o.mode = m == "realtime" ? Mode::Realtime : Mode::Offline;
		}
		else if (arg == "--from") {
			o.ramp.from = (int)number();
		}
		else if (arg == "--step") {
			o.ramp.step = (int)number();
		}
		else if (arg == "--to") {
			o.ramp.to = (int)number();
		}
		else if (arg == "--resolution") {
			o.ramp.resolution = (int)number();
		}
		else if (arg == "--no-bisect") {
			o.ramp.bisect = false;
		}
		else if (arg == "--confirm-runs") {
			o.ramp.confirmRuns = (int)number();
		}
		else if (arg == "--confirm-seconds") {
			o.timing.confirmSeconds = number();
		}
		else if (arg == "--time-cap") {
			o.timing.timeCapSeconds = number();
		}
		else if (arg == "--hold-seconds") {
			o.timing.holdSeconds = number();
		}
		else if (arg == "--seconds") {
			o.timing.stepSeconds = number();
		}
		else if (arg == "--settle") {
			o.timing.settleSeconds = number();
		}
		else if (arg == "--voices") {
			o.voices.clear();
			for (auto const& v : split(value())) {
				o.voices.push_back(std::atoi(v.c_str()));
			}
		}
		else if (arg == "--block") {
			o.blocks.clear();
			for (auto const& b : split(value())) {
				o.blocks.push_back((size_t)std::atoi(b.c_str()));
			}
		}
		else if (arg == "--cpu") {
			o.cpu = (int)number();
		}
		else if (arg == "--pacer-cpu") {
			o.pacerCpu = (int)number();
		}
		else if (arg == "--allow-ordinary") {
			o.allowOrdinary = true;
		}
		else {
			usage("no option " + arg);
		}
		for (size_t k = before; k <= (size_t)i; k++) {
			passOn.push_back(argv[k]);
		}
	}
	if (o.pacerCpu < 0) {
		o.pacerCpu = o.cpu > 0 ? o.cpu - 1 : 1;
	}
	if (o.ramp.from < 1 || o.ramp.step < 1 || o.timing.stepSeconds <= 0 || o.timing.settleSeconds < 0
	    || (o.ramp.to == 0 && o.timing.timeCapSeconds <= 0 && o.mode == Mode::Realtime)) {
		usage("--from and --step must be positive, and an open ramp (--to 0) needs a --time-cap");
	}
	for (size_t b : o.blocks) {
		if (b < 1 || b > 128) {
			usage("--block sizes are 1 to 128 frames");
		}
	}
	if (o.mode == Mode::Offline) {
		o.limits = {Limits::Lifted};
	}
	if (o.child) {
		std::_Exit(runChild(o));
	}

	double const most = estimate(o);
	std::printf("<!-- VoiceBench (%s): %s, %s; at most %.0f s (%.1f min), retries aside -->\n", VOICE_BENCH_BUILD,
	            Bench::hostDescription().c_str(), o.mode == Mode::Realtime ? "realtime" : "offline", most,
	            most / 60);
	if (o.estimateOnly) {
		std::_Exit(0);
	}
	if (!o.env.empty()) {
		if (std::FILE* env = std::fopen(o.env.c_str(), "a")) {
			std::fprintf(env, "voicebench_build: %s\ncpu: %s\nfirmware_cpu: %d\npacer_cpu: %d\n", VOICE_BENCH_BUILD,
			             Bench::hostDescription().c_str(), o.cpu, o.pacerCpu);
			std::fclose(env);
		}
	}
	if (!o.csv.empty()) {
		std::FILE* csv = std::fopen(o.csv.c_str(), "w");
		if (csv == nullptr) {
			usage("can't write " + o.csv);
		}
		std::fprintf(csv, "%s\n", csvHeader().c_str());
		std::fclose(csv);
	}
	std::printf("%s\n", markdownHeader().c_str());
	int status = 0;
	for (Scenario s : o.scenarios) {
		for (Limits l : o.limits) {
			if (host_stop::requested()) {
				break;
			}
			std::vector<std::string> args = passOn;
			args.insert(args.end(), {"--child", "--scenario", nameOf(s), "--limits", l == Limits::AsIs ? "asis" : "lifted"});
			int const rc = spawnChild(args);
			if (rc != 0) {
				std::fprintf(stderr, "VoiceBench: %s %s ended with status %d\n", nameOf(s),
				             l == Limits::AsIs ? "asis" : "lifted", rc);
				status = rc;
				if (rc == 3) {
					break; // no real-time priority: the rest would stop the same way
				}
			}
		}
	}
	std::fflush(nullptr);
	std::_Exit(status);
}
