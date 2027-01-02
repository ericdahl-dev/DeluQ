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
	int column = 0;
	int drum = 0;
	std::set<std::string, std::less<>> samples;
	size_t drums = 0; ///< A kit's: so many tracks after it
};
} // namespace

struct TrackFiles::State {
	std::vector<Track> all; ///< As the tap has them: a kit and then its drums; after the song's tracks REVERB and HAZE
	std::vector<TrackFile> told;
	std::optional<KitChecks> kits;
	std::optional<TrackTap> tap;
};

TrackFiles::TrackFiles(ExportFolder& folder) : state_(std::make_unique<State>()) {
	State& state = *state_;
	auto const add = [&](std::string const& name, std::string const& file, int column = 0, int drum = 0) {
		state.all.push_back({name, file + ".WAV", std::make_unique<TrackWav>(folder.files(), folder.pathOf(file + ".WAV")), column, drum});
	};
	std::vector<TrackTap::Source> sources;
	for (Column const& column : columns()) {
		if (!column.sounds()) {
			continue;
		}
		std::string const name = column.output->name.get();
		std::vector<DrumOfKit> const drums = column.drums();
		sources.push_back({column.output});
		add(name, column.fileName(), column.number);
		state.all.back().drums = drums.size();
		for (DrumOfKit const& drum : drums) {
			sources.push_back({column.output, drum.drum});
			add(name + ", " + drum.name, column.fileName() + " " + drum.fileName(), column.number, drum.number);
		}
	}
	state.kits.emplace(sources);
	add("REVERB", "REVERB");
	add("HAZE", "HAZE");
	state.tap.emplace(sources, [&state](size_t which, StereoSample const* frames, size_t count, TrackTap::Samples const& samples) {
		state.all[which].wav->write(frames, count);
		samples.addTo(state.all[which].samples);
		state.kits->hear(which, frames, count);
	});
}
TrackFiles::~TrackFiles() = default;

void TrackFiles::take(uint64_t skipped, uint64_t frames) {
	state_->tap->take(skipped, frames);
}

uint64_t TrackFiles::soundsUntil() {
	uint64_t until = 0;
	state_->all[state_->all.size() - 2].wav->setQuiet(state_->tap->reverbsQuiet());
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
	}
	std::vector<bool> wanted(state.all.size(), true);
	for (size_t i = 0; i < state.all.size(); i++) {
		Track& track = state.all[i];
		auto const drums = state.all.begin() + ptrdiff_t(i) + 1;
		if (track.drums > 0 && std::all_of(drums, drums + ptrdiff_t(track.drums), [](Track const& drum) { return drum.wav->peak() == 0; })) {
			std::fill_n(wanted.begin() + ptrdiff_t(i) + 1, track.drums, false);
		}
		else if (track.drums > 0 && !state.kits->hasEffects(i)) {
			track.wav->remove();
			wanted[i] = false;
		}
		track.wav->close(frames);
	}
	int files = 0;
	for (size_t i = 0; i < state.all.size(); i++) {
		if (!wanted[i]) {
			continue;
		}
		Track const& track = state.all[i];
		TrackWav& wav = *track.wav;
		wav.sync();
		bool const sounded = wav.peak() > 0;
		bool const there = sounded && wav.failed().empty();
		files += there;
		state.told.push_back({.name = track.name, .file = there ? track.file : "", .stereo = wav.stereo(), .peak = wav.peak(),
		                      .clipped = wav.clipped(), .missing = wav.failed(),
		                      .cutOff = !diedAway && there && wav.soundsUntil() + TrackWav::kBlock >= frames,
		                      .wholeKit = there && track.drums > 0, .column = track.column, .drum = track.drum, .samples = track.samples});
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
