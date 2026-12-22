// deluq-bounce: the offline bounce as a program (bounce.h), which scripts/bounce.sh runs.
//   deluq-bounce --card <card.img> (--song <SONGS/NAME.XML> | --song-file <file>) --out <file.wav>
//                [--bars <n>] [--tail <seconds>] [--temp <dir>]
// Prints one line on success: "bounced <song>: <frames> frames (<seconds> s; <length rule>), peak <dBFS>, rendered in
// <seconds> s (<x> real time) -> <out>". Exit status: 0 bounced; 1 it failed (the reason on stderr, no WAV left);
// 2 bad arguments.
#include "bounce.h"
#include "host_stop.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {
int usage(char const* why) {
	std::fprintf(stderr,
	             "deluq-bounce: %s\nusage: deluq-bounce --card <card.img> (--song <SONGS/NAME.XML> | --song-file <file>) "
	             "--out <file.wav> [--bars <n>] [--tail <seconds>] [--temp <dir>]\n",
	             why);
	return 2;
}

bool number(char const* text, double& value) {
	char* end = nullptr;
	value = std::strtod(text, &end);
	return end != text && *end == '\0' && std::isfinite(value) && value >= 0;
}
} // namespace

int main(int argc, char** argv) {
	host_stop::install();
	std::setvbuf(stdout, nullptr, _IOLBF, 0);
	bounce::Options options;
	for (int i = 1; i < argc; i++) {
		std::string const arg = argv[i];
		if (i + 1 >= argc) {
			return usage(("no value for " + arg).c_str());
		}
		char const* value = argv[++i];
		if (arg == "--card") {
			options.card = value;
		}
		else if (arg == "--song") {
			options.song = value;
		}
		else if (arg == "--song-file") {
			options.songFile = value;
		}
		else if (arg == "--out") {
			options.out = value;
		}
		else if (arg == "--temp") {
			options.tempDir = value;
		}
		else if (arg == "--bars") {
			if (!number(value, options.bars)) {
				return usage("--bars takes a number of bars, 0 or more");
			}
		}
		else if (arg == "--tail") {
			if (!number(value, options.tailSeconds)) {
				return usage("--tail takes seconds, 0 or more");
			}
		}
		else {
			return usage(("unknown option " + arg).c_str());
		}
	}
	if (options.card.empty() || options.out.empty() || options.song.empty() == options.songFile.empty()) {
		return usage("--card, --out and one of --song or --song-file are needed");
	}
	if (std::string const bad = bounce::badNumbers(options); !bad.empty()) {
		return usage(bad.c_str());
	}
	auto const result = bounce::run(options);
	int status = 0;
	if (!result.ok) {
		std::fprintf(stderr, "deluq-bounce: %s\n", result.error.c_str());
		status = 1;
	}
	else {
		double const seconds = (double)result.frames / 44100;
		double const peak = result.peak > 0 ? 20 * std::log10((double)result.peak / 2147483647.0) : -INFINITY;
		std::printf("bounced %s: %llu frames (%.3f s; %s%s), peak %.1f dBFS, rendered in %.2f s (%.1fx real time) -> %s\n",
		            options.songFile.empty() ? options.song.c_str() : options.songFile.c_str(),
		            (unsigned long long)result.frames, seconds, result.lengthRule.c_str(),
		            result.frames > result.songFrames ? ", with the tail" : "", peak, result.wallSeconds,
		            result.wallSeconds > 0 ? seconds / result.wallSeconds : 0.0, options.out.c_str());
	}
	std::fflush(nullptr);
	std::_Exit(status); // the firmware's global objects are never destroyed (as deluq_main.cpp)
}
