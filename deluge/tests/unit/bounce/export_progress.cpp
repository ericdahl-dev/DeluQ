#include "export_progress.h"
#include "bounce.h"

namespace bounce::progress {
using export_lines::Kind;
using export_lines::nameAlone;

void end(Result const& result) {
	auto const wrong = [](Kind kind, std::string const& name) { say(line(export_lines::Thing{kind, name})); };
	if (result.failed) {
		say(line(*result.failed));
		return;
	}
	if (!result.lacks.empty()) {
		wrong(Kind::missing, result.lacks);
	}
	for (TrackFile const& track : result.tracks) {
		if (!track.missing.empty()) {
			wrong(Kind::missing, track.name);
		}
		if (track.clipped && !track.file.empty()) {
			wrong(Kind::clipped, nameAlone(track.file));
		}
		if (track.cutOff) {
			wrong(Kind::cutOff, nameAlone(track.file));
		}
	}
	if (result.loops) {
		for (auto const* loops : {&result.loops->clips, &result.loops->returns}) {
			for (ClipLoop const& loop : *loops) {
				if (!loop.missing.empty()) {
					wrong(Kind::missing, nameOf(loop) + " - SECTION " + std::to_string(loop.section));
				}
				if (loop.clipped) {
					wrong(Kind::clipped, nameAlone(loop.file));
				}
			}
		}
	}
	for (std::string const& sample : result.lostSamples) {
		wrong(Kind::silent, nameAlone(sample));
	}
}
} // namespace bounce::progress
