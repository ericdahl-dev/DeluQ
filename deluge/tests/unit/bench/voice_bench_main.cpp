// VoiceBench (Dex hfb41yd4): ramps the voices of each scenario up and prints a row a step (voice_bench.h), as a
// Markdown table on stdout and, with --csv, a CSV file. docs/benchmarks/voices.md says what the figures mean.
//
//   VoiceBench [--scenario raw,filtered,fm | all] [--from 8] [--to 128] [--step 8] [--seconds 3] [--settle 2]
//              [--mode realtime|offline] [--block 32|128] [--limits asis|lifted|both] [--cpu N] [--csv FILE]
//              [--keep-going]
//
// No card or sound card needed. The firmware's thread runs pinned to --cpu (default: the last CPU), real-time where
// the host allows (ADR 0009), with every page locked (mlockall). A ramp of one scenario and limits stops two steps after
// the first that started fewer voices than asked or underran, unless --keep-going.
#include "host_stop.h"
#include "voice_bench.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

using namespace voice_bench;

namespace {
[[noreturn]] void usage(char const* why) {
	std::fprintf(stderr,
	             "VoiceBench: %s\nusage: VoiceBench [--scenario LIST|all] [--from N] [--to N] [--step N] [--seconds S] "
	             "[--settle S] [--mode realtime|offline] [--block 32|128] [--limits asis|lifted|both] [--cpu N] "
	             "[--csv FILE] [--keep-going]\n",
	             why);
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
} // namespace

int main(int argc, char** argv) {
	host_stop::install();
	std::setvbuf(stdout, nullptr, _IOLBF, 0);
	std::vector<Scenario> scenarios = allScenarios();
	int from = 8, to = 128, step = 8;
	double seconds = 3, settle = 2;
	Mode mode = Mode::Realtime;
	size_t block = 128;
	std::vector<Limits> limits = {Limits::AsIs, Limits::Lifted};
	int cpu = (int)sysconf(_SC_NPROCESSORS_ONLN) - 1;
	std::string csvFile;
	bool keepGoing = false;

	for (int i = 1; i < argc; i++) {
		std::string const arg = argv[i];
		auto value = [&]() -> std::string {
			if (i + 1 >= argc) {
				usage(("no value after " + arg).c_str());
			}
			return argv[++i];
		};
		if (arg == "--scenario") {
			std::string const list = value();
			if (list != "all") {
				scenarios.clear();
				for (auto const& name : split(list)) {
					auto s = scenarioNamed(name);
					if (!s) {
						usage(("no scenario " + name).c_str());
					}
					scenarios.push_back(*s);
				}
			}
		}
		else if (arg == "--from") {
			from = std::atoi(value().c_str());
		}
		else if (arg == "--to") {
			to = std::atoi(value().c_str());
		}
		else if (arg == "--step") {
			step = std::atoi(value().c_str());
		}
		else if (arg == "--seconds") {
			seconds = std::atof(value().c_str());
		}
		else if (arg == "--settle") {
			settle = std::atof(value().c_str());
		}
		else if (arg == "--mode") {
			std::string const m = value();
			if (m == "realtime") {
				mode = Mode::Realtime;
			}
			else if (m == "offline") {
				mode = Mode::Offline;
			}
			else {
				usage("--mode is realtime or offline");
			}
		}
		else if (arg == "--block") {
			block = (size_t)std::atoi(value().c_str());
		}
		else if (arg == "--limits") {
			std::string const l = value();
			if (l == "asis") {
				limits = {Limits::AsIs};
			}
			else if (l == "lifted") {
				limits = {Limits::Lifted};
			}
			else if (l == "both") {
				limits = {Limits::AsIs, Limits::Lifted};
			}
			else {
				usage("--limits is asis, lifted or both");
			}
		}
		else if (arg == "--cpu") {
			cpu = std::atoi(value().c_str());
		}
		else if (arg == "--csv") {
			csvFile = value();
		}
		else if (arg == "--keep-going") {
			keepGoing = true;
		}
		else {
			usage(("no option " + arg).c_str());
		}
	}
	if (from < 1 || step < 1 || to < from || seconds <= 0 || settle <= 0) {
		usage("--from, --step, --seconds and --settle must be positive, --to at least --from");
	}
	if (mode == Mode::Offline) {
		limits = {Limits::Lifted}; // offline renders don't cull: one ramp
	}

	bool const locked = mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
	Bench bench;
	if (!bench.why().empty()) {
		std::fprintf(stderr, "VoiceBench: %s\n", bench.why().c_str());
		std::_Exit(1);
	}
	// Pinned after the null codec's and the clock's threads have started, so only the firmware's thread is (threads it
	// starts later take every CPU).
	bool const pinned = pinTo(cpu);
	StepOptions base;
	base.measureSeconds = seconds;
	base.settleSeconds = settle;
	base.mode = mode;
	base.block = block;
	std::printf("VoiceBench on %s; firmware thread on CPU %d (%s), memory %s; %s, %s s a step after up to %s s to "
	            "start\n\n",
	            Bench::hostDescription().c_str(), cpu, pinned ? "pinned" : "NOT pinned", locked ? "locked" : "NOT locked",
	            mode == Mode::Realtime ? "real time, null codec in 32-frame periods" : "offline", std::to_string(seconds).c_str(),
	            std::to_string(settle).c_str());
	std::printf("%s\n", markdownHeader().c_str());
	std::FILE* csv = csvFile.empty() ? nullptr : std::fopen(csvFile.c_str(), "w");
	if (!csvFile.empty() && csv == nullptr) {
		std::fprintf(stderr, "VoiceBench: can't write %s\n", csvFile.c_str());
		std::_Exit(1);
	}
	if (csv) {
		std::fprintf(csv, "%s\n", csvHeader().c_str());
	}
	int status = 0;
	for (Scenario s : scenarios) {
		for (Limits l : limits) {
			int sinceTrouble = -1;
			for (int n = from; n <= to && !host_stop::requested(); n += step) {
				StepOptions o = base;
				o.scenario = s;
				o.limits = l;
				o.voices = n;
				Row const row = bench.run(o);
				std::printf("%s\n", markdownRow(row).c_str());
				if (csv) {
					std::fprintf(csv, "%s\n", csvRow(row).c_str());
					std::fflush(csv);
				}
				if (row.started == 0) {
					status = 1; // couldn't set it up
					break;
				}
				bool const trouble = row.started < n || row.codecUnderruns > 0 || row.worstRatio > 4;
				if (sinceTrouble < 0 && trouble) {
					sinceTrouble = 0;
				}
				else if (sinceTrouble >= 0 && ++sinceTrouble >= 2 && !keepGoing) {
					break;
				}
			}
		}
	}
	if (csv) {
		std::fclose(csv);
	}
	std::fflush(nullptr);
	std::_Exit(status);
}
