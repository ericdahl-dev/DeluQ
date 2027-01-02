#include "track_tap.h"
#include "definitions.h"
#include "haze/haze.h"
#include "model/clip/audio_clip.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "model/output.h"
#include "model/song/song.h"
#include "model/voice/voice.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "track_outputs.h"
#include "track_wav.h"
#include "util/functions.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <span>
#include <utility>

extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace AudioEngine {
/// The reverb's sound of the last render, if it ran (audio_engine.cpp's own, which its header doesn't declare).
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> reverbOutputMemory;
} // namespace AudioEngine
extern Song* currentSong;

namespace bounce {
namespace {
constexpr size_t kMostFrames = SSI_TX_BUFFER_NUM_SAMPLES; ///< Of a render
/// A track's level in the mix, up to a file's: as on the tracks' own outputs (track_outputs.cpp, which says why).
constexpr uint8_t kGainDoublings = 4;
constexpr StereoSample kNothing[kMostFrames]{};

/// after less before: what was added to a mix, in 32 bits, wrapping as the mix itself does.
StereoSample added(StereoSample const& before, StereoSample const& after) {
	StereoSample frame;
	frame.l = int32_t(uint32_t(after.l) - uint32_t(before.l));
	frame.r = int32_t(uint32_t(after.r) - uint32_t(before.r));
	return frame;
}

struct Tapped {
	TrackTap::Source source; ///< Neither: a return
	std::array<StereoSample, kMostFrames> window; ///< What it added in this render, if it did
	bool rendered = false;
	bool inItsKit = false; ///< A drum's window is what it added to its kit, which still has to put its volume on it

	TrackTap::Samples samples;
	void begin();
	void add(StereoSample const* before, StereoSample const* after, size_t frames) {
		for (size_t i = 0; i < frames; i++) {
			StereoSample const frame = added(before[i], after[i]);
			window[i].l = lshiftAndSaturate<kGainDoublings>(frame.l);
			window[i].r = lshiftAndSaturate<kGainDoublings>(frame.r);
		}
		rendered = true;
	}
};

void Tapped::begin() {
	rendered = false;
	inItsKit = false;
	samples.files.clear();
	if (source.output == nullptr) {
		return;
	}
	// A short sample can end and lose its voice within this render.
	auto const hear = [&](AudioFileHolder const* holder) {
		if (holder != nullptr && holder->audioFile != nullptr) {
			samples.files.push_back(holder->filePath.get());
		}
	};
	if (source.output->type == OutputType::AUDIO) {
		auto const* clip = static_cast<AudioClip const*>(source.output->getActiveClip());
		if (clip != nullptr && clip->voiceSample != nullptr) {
			hear(&clip->sampleHolder);
		}
		return;
	}
	Sound const* sound = source.drum;
	if (source.output->type == OutputType::SYNTH) {
		sound = static_cast<SoundInstrument const*>(source.output);
	}
	if (sound != nullptr) {
		for (auto const& voice : sound->voices()) {
			for (auto const& guide : voice->guides) {
				hear(guide.audioFileHolder);
			}
		}
	}
}

} // namespace

struct TrackTap::State {
	std::vector<Tapped> all; ///< The sources, then the reverb and HAZE
	double songsVolume = 1;  ///< In this render: what is still to be put on the tracks, and is on the reverb already
	Sink sink;
	uint64_t skip = 0; ///< Frames to come that aren't the sink's
	uint64_t left = 0; ///< Frames still to come after them

	Tapped& reverb() { return all[all.size() - 2]; }
	Tapped& haze() { return all[all.size() - 1]; }
	Tapped* of(Output const& output) {
		auto const at = std::find_if(all.begin(), all.end(), [&](auto const& track) { return track.source.output == &output && track.source.drum == nullptr; });
		return at == all.end() ? nullptr : &*at;
	}
	Tapped* of(Sound const& sound) {
		auto const at = std::find_if(all.begin(), all.end(), [&](auto const& track) { return track.source.drum != nullptr && static_cast<Sound const*>(track.source.drum) == &sound; });
		return at == all.end() ? nullptr : &*at;
	}
	void addTheReverb(std::span<StereoSample const> returned) {
		if (songsVolume <= 0) {
			return; // Nothing was sent
		}
		auto const inAFile = [&](int32_t sample) {
			constexpr double kMost = 2147483647.0;
			return int32_t(std::clamp(std::nearbyint(sample * double(1 << kGainDoublings) / songsVolume), -kMost - 1, kMost));
		};
		for (size_t i = 0; i < returned.size(); i++) {
			reverb().window[i].l = inAFile(returned[i].l);
			reverb().window[i].r = inAFile(returned[i].r);
		}
		reverb().rendered = true;
	}
	void sent(size_t frames, size_t offset) {
		size_t const skipped = size_t(std::min<uint64_t>(frames, skip));
		skip -= skipped;
		offset += skipped;
		frames -= skipped;
		frames = size_t(std::min<uint64_t>(frames, left));
		left -= frames;
		for (size_t i = 0; frames > 0 && i < all.size(); i++) {
			auto& track = all[i];
			if (!track.rendered) {
				track.samples.files.clear();
			}
			sink(i, (track.rendered ? track.window.data() : kNothing) + offset, frames, track.samples);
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

void TrackTap::Samples::addTo(std::set<std::string, std::less<>>& played) const {
	for (char const* file : files) {
		if (!played.contains(file)) {
			played.emplace(file);
		}
	}
}

TrackTap::TrackTap(std::vector<Source> const& sources, Sink sink) : state_(std::make_unique<State>()) {
	state_->sink = std::move(sink);
	state_->all.resize(sources.size() + 2);
	for (size_t i = 0; i < sources.size(); i++) {
		state_->all[i].source = sources[i];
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

int32_t TrackTap::reverbsQuiet() const {
	return int32_t(std::clamp(kQuiet / std::max(state_->songsVolume, 1e-6), double(kQuiet), double(INT32_MAX)));
}

KitChecks::KitChecks(std::vector<TrackTap::Source> sources) : sources_(std::move(sources)), hasEffects_(sources_.size()) {
}
bool KitChecks::isAKit(size_t which) const {
	return which + 1 < sources_.size() && sources_[which].drum == nullptr && sources_[which + 1].drum != nullptr;
}
void KitChecks::hear(size_t which, StereoSample const* frames, size_t count) {
	if (which < sources_.size() && sources_[which].drum != nullptr) {
		for (size_t i = 0; i < count; i++) {
			drums_[i].l += frames[i].l;
			drums_[i].r += frames[i].r;
		}
		return;
	}
	// The last kit's drums have been by: the returns come after all tracks.
	compare();
	if (which < sources_.size() && isAKit(which)) {
		kit_ = which;
		whole_.assign(frames, frames + count);
		drums_.assign(count, {});
	}
}
void KitChecks::compare() {
	if (kit_ == SIZE_MAX) {
		return;
	}
	// A kit too loud for its file is cut off there, and its drums by themselves may not be.
	auto const off = [](int64_t drums, int32_t kit) { return std::abs(std::clamp<int64_t>(drums, INT32_MIN, INT32_MAX - 15) - kit) > kMostOff; };
	for (size_t i = 0; i < whole_.size() && !hasEffects_[kit_]; i++) {
		hasEffects_[kit_] = off(drums_[i].l, whole_[i].l) || off(drums_[i].r, whole_[i].r);
	}
	kit_ = SIZE_MAX;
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
			track.begin();
		}
		// The engine clears it only when the reverb runs.
		AudioEngine::reverbOutputMemory.fill(StereoSample{});
	}
}
void sent(size_t frames, size_t renderOffset) {
	if (bounce::running != nullptr) {
		if (renderOffset == 0) {
			bounce::running->addTheReverb(AudioEngine::reverbOutputMemory);
		}
		bounce::running->sent(frames, renderOffset);
	}
}
} // namespace track_outputs

// HAZE's return: what this call of the engine's adds to the mix (../firmware/CMakeLists.txt, --wrap). A drum: what its render adds to its kit's buffer,
// and then the kit's volume, pan and ducking on that. The song's volume: the same call for the song's own mix.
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

void __real__ZN5Sound6renderEP29ModelStackWithThreeMainThingsSt4spanI12StereoSampleLj4294967295EEPiiibiP14SampleRecorder(
    Sound* self, ModelStackWithThreeMainThings* modelStack, std::span<StereoSample> output, int32_t* reverb, int32_t sidechain, int32_t reverbAmount,
    bool limitDelay, int32_t pitch, SampleRecorder* recorder);
void __wrap__ZN5Sound6renderEP29ModelStackWithThreeMainThingsSt4spanI12StereoSampleLj4294967295EEPiiibiP14SampleRecorder(
    Sound* self, ModelStackWithThreeMainThings* modelStack, std::span<StereoSample> output, int32_t* reverb, int32_t sidechain, int32_t reverbAmount,
    bool limitDelay, int32_t pitch, SampleRecorder* recorder) {
	bounce::Tapped* const drum = bounce::running != nullptr && output.size() <= bounce::kMostFrames ? bounce::running->of(*self) : nullptr;
	std::array<StereoSample, bounce::kMostFrames> before;
	if (drum != nullptr) {
		std::copy(output.begin(), output.end(), before.begin());
	}
	__real__ZN5Sound6renderEP29ModelStackWithThreeMainThingsSt4spanI12StereoSampleLj4294967295EEPiiibiP14SampleRecorder(
	    self, modelStack, output, reverb, sidechain, reverbAmount, limitDelay, pitch, recorder);
	if (drum != nullptr) {
		for (size_t i = 0; i < output.size(); i++) {
			drum->window[i] = bounce::added(before[i], output[i]);
		}
		drum->inItsKit = true;
	}
}

void __real__ZN20ModControllableAudio26processReverbSendAndVolumeESt4spanI12StereoSampleLj4294967295EEPiiiiib(
    ModControllableAudio* self, std::span<StereoSample> buffer, int32_t* reverb, int32_t volume, int32_t ducking, int32_t reverbAmount, int32_t pan, bool ramp);
void __wrap__ZN20ModControllableAudio26processReverbSendAndVolumeESt4spanI12StereoSampleLj4294967295EEPiiiiib(
    ModControllableAudio* self, std::span<StereoSample> buffer, int32_t* reverb, int32_t volume, int32_t ducking, int32_t reverbAmount, int32_t pan, bool ramp) {
	if (bounce::running != nullptr && currentSong != nullptr && self == &currentSong->globalEffectable) {
		// As the call works it out: 2^27 is a gain of 1.
		bounce::running->songsVolume = double(multiply_32x32_rshift32(ducking, volume) << 5) / (1 << 27);
	}
	else if (bounce::running != nullptr) {
		// Drums that wait for their kit are this one's: a kit makes this call before the next track renders.
		int32_t const lastTime = self->postReverbVolumeLastTime;
		for (auto& drum : bounce::running->all) {
			if (std::exchange(drum.inItsKit, false)) {
				__real__ZN20ModControllableAudio26processReverbSendAndVolumeESt4spanI12StereoSampleLj4294967295EEPiiiiib(
				    self, {drum.window.data(), buffer.size()}, reverb, volume, ducking, 0, pan, ramp);
				self->postReverbVolumeLastTime = lastTime;
				drum.add(bounce::kNothing, drum.window.data(), buffer.size());
			}
		}
	}
	__real__ZN20ModControllableAudio26processReverbSendAndVolumeESt4spanI12StereoSampleLj4294967295EEPiiiiib(self, buffer, reverb, volume, ducking,
	                                                                                                       reverbAmount, pan, ramp);
}
}
// NOLINTEND(readability-identifier-naming,bugprone-reserved-identifier)
