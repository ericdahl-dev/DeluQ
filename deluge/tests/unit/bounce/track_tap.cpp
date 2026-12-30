#include "track_tap.h"
#include "definitions.h"
#include "haze/haze.h"
#include "model/output.h"
#include "model/song/song.h"
#include "track_outputs.h"
#include "util/functions.h"
#include <algorithm>
#include <array>
#include <span>
#include <utility>

extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace AudioEngine {
/// The reverb's sound of the last render, if it ran (audio_engine.cpp's own, which its header doesn't declare).
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> reverbOutputMemory;
} // namespace AudioEngine

namespace bounce {
namespace {
constexpr size_t kMostFrames = SSI_TX_BUFFER_NUM_SAMPLES; ///< Of a render
/// A track's level in the mix, up to a file's: as on the tracks' own outputs (track_outputs.cpp, which says why).
constexpr uint8_t kGainDoublings = 4;
constexpr StereoSample kNothing[kMostFrames]{};

struct Tapped {
	Output const* output; ///< Null: a return
	std::array<StereoSample, kMostFrames> window; ///< What it added in this render, if it did
	bool rendered = false;

	/// after less before: what was added to the mix, in 32 bits, wrapping as the mix itself does.
	void add(StereoSample const* before, StereoSample const* after, size_t frames) {
		for (size_t i = 0; i < frames; i++) {
			window[i].l = lshiftAndSaturate<kGainDoublings>(int32_t(uint32_t(after[i].l) - uint32_t(before[i].l)));
			window[i].r = lshiftAndSaturate<kGainDoublings>(int32_t(uint32_t(after[i].r) - uint32_t(before[i].r)));
		}
		rendered = true;
	}
};

} // namespace

struct TrackTap::State {
	std::vector<Tapped> all; ///< The outputs, then the reverb and HAZE
	Sink sink;
	uint64_t skip = 0; ///< Frames to come that aren't the sink's
	uint64_t left = 0; ///< Frames still to come after them

	Tapped& reverb() { return all[all.size() - 2]; }
	Tapped& haze() { return all[all.size() - 1]; }
	Tapped* of(Output const& output) {
		auto const at = std::find_if(all.begin(), all.end(), [&](auto const& track) { return track.output == &output; });
		return at == all.end() ? nullptr : &*at;
	}
	void sent(size_t frames, size_t offset) {
		size_t const skipped = size_t(std::min<uint64_t>(frames, skip));
		skip -= skipped;
		offset += skipped;
		frames -= skipped;
		frames = size_t(std::min<uint64_t>(frames, left));
		left -= frames;
		for (size_t i = 0; frames > 0 && i < all.size(); i++) {
			sink(i, (all[i].rendered ? all[i].window.data() : kNothing) + offset, frames);
		}
	}
};

namespace {
TrackTap::State* running = nullptr; ///< The one there is, for the engine's calls
deluq::OutputRenderedTap tapBefore = nullptr;

void tap(int32_t index, Output const& output, std::span<StereoSample const> before, std::span<StereoSample const> after) {
	if (tapBefore != nullptr) {
		tapBefore(index, output, before, after);
	}
	if (before.empty()) {
		return;
	}
	if (Tapped* const track = running->of(output); track != nullptr) {
		track->add(before.data(), after.data(), after.size());
	}
}
} // namespace

TrackTap::TrackTap(std::vector<Output const*> const& outputs, Sink sink) : state_(std::make_unique<State>()) {
	state_->sink = std::move(sink);
	state_->all.resize(outputs.size() + 2);
	for (size_t i = 0; i < outputs.size(); i++) {
		state_->all[i].output = outputs[i];
	}
	running = state_.get();
	tapBefore = std::exchange(deluq::outputRenderedTap, tap);
}
TrackTap::~TrackTap() {
	running = nullptr;
	deluq::outputRenderedTap = std::exchange(tapBefore, nullptr);
}

void TrackTap::take(uint64_t skipped, uint64_t frames) {
	state_->skip += skipped;
	state_->left += frames;
}
} // namespace bounce

// What the engine tells of its renders (track_outputs.h), in the bounce profile: there is no sound card, so no pairs of it.
namespace track_outputs {
void follow(unsigned /*pairs*/) {
}
void songGone() {
}
bool wanted() {
	return bounce::running != nullptr;
}
void renderStarts(bool /*heard*/) {
	if (bounce::running != nullptr) {
		for (auto& track : bounce::running->all) {
			track.rendered = false;
		}
		// The engine clears it only when the reverb runs.
		AudioEngine::reverbOutputMemory.fill(StereoSample{});
	}
}
void sent(size_t frames, size_t renderOffset) {
	if (bounce::running != nullptr) {
		if (renderOffset == 0) {
			bounce::running->reverb().add(bounce::kNothing, AudioEngine::reverbOutputMemory.data(), bounce::kMostFrames);
		}
		bounce::running->sent(frames, renderOffset);
	}
}
} // namespace track_outputs

// HAZE's return: what this call of the engine's adds to the mix (CMakeLists.txt, --wrap).
// NOLINTBEGIN(readability-identifier-naming,bugprone-reserved-identifier): the linker's names
extern "C" {
void __real__ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE(hosted::haze::Part& part, int32_t* mix, size_t frames,
                                                                 hosted::haze::Moment const& moment);
void __wrap__ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE(hosted::haze::Part& part, int32_t* mix, size_t frames,
                                                                 hosted::haze::Moment const& moment) {
	std::array<StereoSample, bounce::kMostFrames> before;
	auto const* const mixed = reinterpret_cast<StereoSample const*>(mix);
	bool const wanted = bounce::running != nullptr && frames <= before.size();
	if (wanted) {
		std::copy_n(mixed, frames, before.begin());
	}
	__real__ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE(part, mix, frames, moment);
	if (wanted) {
		bounce::running->haze().add(before.data(), mixed, frames);
	}
}
}
// NOLINTEND(readability-identifier-naming,bugprone-reserved-identifier)
