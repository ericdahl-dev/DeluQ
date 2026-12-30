#include "track_files.h"
#include "definitions.h"
#include "export_folder.h"
#include "model/output.h"
#include "track_tap.h"
#include "track_wav.h"
#include <algorithm>
#include <optional>
#include <utility>

namespace bounce {
namespace {
struct Track {
	std::string name;
	std::string file;
	std::unique_ptr<TrackWav> wav;
};
} // namespace

struct TrackFiles::State {
	std::vector<Track> all; ///< The song's tracks, then REVERB and HAZE
	std::vector<TrackFile> told;
	std::optional<TrackTap> tap;
};

TrackFiles::TrackFiles(ExportFolder& folder) : state_(std::make_unique<State>()) {
	State& state = *state_;
	auto const add = [&](std::string const& name, std::string const& file) {
		state.all.push_back({name, file + ".WAV", std::make_unique<TrackWav>(folder.files(), folder.pathOf(file + ".WAV"))});
	};
	std::vector<Output const*> outputs;
	for (Column const& column : columns()) {
		if (column.sounds()) {
			outputs.push_back(column.output);
			add(column.output->name.get(), column.fileName());
		}
	}
	add("REVERB", "REVERB");
	add("HAZE", "HAZE");
	state.tap.emplace(outputs, [&state](size_t which, StereoSample const* frames, size_t count) { state.all[which].wav->write(frames, count); });
}
TrackFiles::~TrackFiles() = default;

void TrackFiles::take(uint64_t skipped, uint64_t frames) {
	state_->tap->take(skipped, frames);
}

uint64_t TrackFiles::soundsUntil() {
	uint64_t until = 0;
	for (auto& track : state_->all) {
		track.wav->flush();
		until = std::max(until, track.wav->soundsUntil());
	}
	return until;
}

std::string TrackFiles::finish(uint64_t frames, bool diedAway) {
	State& state = *state_;
	state.tap.reset();
	for (auto& track : state.all) {
		track.wav->flush();
		track.wav->close(frames);
	}
	int files = 0;
	for (auto& track : state.all) {
		TrackWav& wav = *track.wav;
		wav.sync();
		bool const sounded = wav.peak() > 0;
		bool const there = sounded && wav.failed().empty();
		files += there;
		state.told.push_back({.name = track.name, .file = there ? track.file : "", .stereo = wav.stereo(), .peak = wav.peak(),
		                      .clipped = wav.clipped(), .missing = wav.failed(),
		                      .cutOff = !diedAway && there && wav.soundsUntil() + TrackWav::kBlock >= frames});
	}
	if (files == 0) {
		auto const failed = std::find_if(state.told.begin(), state.told.end(), [](auto const& track) { return !track.missing.empty(); });
		return failed == state.told.end() ? kSilent : "no track could be written: " + failed->missing;
	}
	return "";
}

std::vector<TrackFile> const& TrackFiles::tracks() const {
	return state_->told;
}
} // namespace bounce
