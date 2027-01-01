// deluq-bounce: the offline bounce as a program (bounce.h), which scripts/bounce.sh runs.
//   deluq-bounce --card <card.img> (--song <SONGS/NAME.XML> | --song-file <file>) --out <file.wav>
//                [--bars <n>] [--tail <seconds>] [--temp <dir>]
//   deluq-bounce ... --tracks <folder> ...   in place of --out: a WAV a track, in a folder it makes (track_files.h)
//   deluq-bounce ... --tracks <folder> --clips   every clip of the song view as a loop as well (clip_loops.h), and a set for Ableton
//                                              Live with them (live_set.h). With --notes as well: with notes and the DeluQ plugin where
//                                              that plays them as DeluQ does
//   deluq-bounce ... --tracks <folder> --progress   how far it is as well, and what isn't right, for a program (firmware/export_lines.h).
//                                              SIGTERM ends it, and nothing is left of the folder
//   deluq-bounce ... --tracks <folder> --of arrangement | song-view | nothing   what the tracks' files are of, in place of the
//                                              arrangement if there is one, else the song view; nothing: with --clips, the loops alone
// Tracks print a line each first: its file, channels and peak, or why there is none. With one missing the others are there,
// and the exit status is 1. With no room for the lists or the set, the WAVs are in <folder> INCOMPLETE, and the status is 1.
// Prints one line on success: "bounced <song>: <frames> frames (<seconds> s; <length rule>), peak <dBFS>, rendered in
// <seconds> s (<x> real time) -> <out>". Exit status: 0 bounced; 1 it failed (the reason on stderr, no WAV left);
// 2 bad arguments.
#include "bounce.h"
#include "export_progress.h"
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
	             "(--out <file.wav> | --tracks <folder> [--clips [--notes]] [--of <what>] [--progress]) [--bars <n>] [--tail <seconds>] [--temp <dir>]\n",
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
		if (arg == "--clips") {
			options.clips = true;
			continue;
		}
		if (arg == "--notes") {
			options.withNotes = true;
			continue;
		}
		if (arg == "--progress") {
			bounce::progress::tell = [](std::string const& line) { std::printf("%s\n", line.c_str()); };
			continue;
		}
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
		else if (arg == "--tracks") {
			options.tracks = value;
		}
		else if (arg == "--temp") {
			options.tempDir = value;
		}
		else if (arg == "--of") {
			std::string const of = value;
			if (of != "arrangement" && of != "song-view" && of != "nothing") {
				return usage("--of takes arrangement, song-view or nothing");
			}
			options.tracksOf = of == "arrangement" ? bounce::Of::arrangement : of == "song-view" ? bounce::Of::songView : bounce::Of::nothing;
		}
		else if (arg == "--bars") {
			if (!number(value, options.bars)) {
				return usage("--bars takes a number of bars, 0 or more");
			}
		}
		else if (arg == "--tail") {
			double seconds = 0;
			if (!number(value, seconds)) {
				return usage("--tail takes seconds, 0 or more");
			}
			options.tailSeconds = seconds;
		}
		else {
			return usage(("unknown option " + arg).c_str());
		}
	}
	if (options.card.empty() || options.out.empty() == options.tracks.empty() || options.song.empty() == options.songFile.empty()) {
		return usage("--card, one of --out or --tracks, and one of --song or --song-file are needed");
	}
	if (options.clips && options.tracks.empty()) {
		return usage("--clips goes with --tracks");
	}
	if (options.withNotes && !options.clips) {
		return usage("--notes goes with --clips");
	}
	if (std::string const bad = bounce::badNumbers(options); !bad.empty()) {
		return usage(bad.c_str());
	}
	auto const result = bounce::run(options);
	if (!options.tracks.empty()) {
		bounce::progress::end(result);
	}
	for (auto const& track : result.tracks) {
		if (track.file.empty()) {
			std::printf("  %s: %s\n", track.name.c_str(), track.missing.empty() ? "silent, no file" : ("MISSING, " + track.missing).c_str());
			continue;
		}
		std::printf("  %s: %s, peak %.1f dBFS%s%s%s\n", track.file.c_str(), track.stereo ? "stereo" : "mono",
		            20 * std::log10((double)track.peak / 2147483647.0), track.clipped ? ", CLIPPED: too loud for a file" : "",
		            track.cutOff ? ", CUT OFF: it still sounds at the end" : "",
		            track.wholeKit ? ", the whole kit with its own effects, which its drums' files are without: use it or them" : "");
	}
	if (!result.loopsMeet) {
		std::printf("  the loops don't meet within %d bars: the files end there\n", (int)bounce::kMostBarsToMeet);
	}
	if (!result.noTracks.empty()) {
		std::printf("  no tracks: %s\n", result.noTracks.c_str());
	}
	if (result.loops) {
		std::fputs(bounce::loopsAsText(*result.loops).c_str(), stdout);
	}
	for (auto const& sample : result.lostSamples) {
		std::printf("  not on the card, or can't be played, so silent: %s\n", sample.c_str());
	}
	int status = 0;
	if (!result.ok) {
		std::fprintf(stderr, "deluq-bounce: %s\n", result.error.c_str());
		status = 1;
	}
	else if (result.loops) {
		std::printf("exported %s in %.2f s: %llu frames a track (%.3f s), the loops above, and REPORT.TXT, which says what the set for Live has of them -> %s\n",
		            options.songFile.empty() ? options.song.c_str() : options.songFile.c_str(), result.wallSeconds,
		            (unsigned long long)result.frames, (double)result.frames / 44100, options.tracks.c_str());
	}
	else {
		double const seconds = (double)result.frames / 44100;
		double const peak = result.peak > 0 ? 20 * std::log10((double)result.peak / 2147483647.0) : -INFINITY;
		std::printf("bounced %s: %llu frames (%.3f s; %s%s), peak %.1f dBFS, rendered in %.2f s (%.1fx real time) -> %s\n",
		            options.songFile.empty() ? options.song.c_str() : options.songFile.c_str(),
		            (unsigned long long)result.frames, seconds, result.lengthRule.c_str(),
		            result.frames > result.songFrames ? ", with the tail" : "", peak, result.wallSeconds,
		            result.wallSeconds > 0 ? seconds / result.wallSeconds : 0.0,
		            (options.tracks.empty() ? options.out : options.tracks).c_str());
	}
	std::fflush(nullptr);
	std::_Exit(status); // the firmware's global objects are never destroyed (as deluq_main.cpp)
}
