// Each output's level in the song's mix (output_meters.h), fed by the engine's own render: engine patch 0007's tap in
// Song::renderAudio(). Here, not in InstrumentTests, because rendering needs the audio engine (voices start only where
// it runs), which the headless profile has. The firmware's own synth, kit and audio output (instruments.h) render
// while the booted song is set aside, as RenderSpike renders them.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "readout.h"
#include "instruments.h"
#include "output_meters.h"
#include "processing/engines/audio_engine.h"
#include "processing/source.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <span>

// audio_engine.cpp's own, which its header doesn't declare.
namespace AudioEngine {
void renderAudio(size_t numSamples);
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> renderingMemory;
extern StereoSample* renderingBufferOutputPos; // what of the last render the codec hasn't been given yet
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

namespace {
/// The booted song, set aside while a test's own instruments render, and put back after. What the engine rendered
/// meanwhile with no sound card playing (AudioEngine::renderAudio(), or a routine() while the instruments are set up)
/// is dropped: left waiting for the codec, the next audio routine would play it first, ahead of anything it renders
/// (doSomeOutputting() before renderAudio()), and the next test to play through a card would hear this test's note.
struct BootedSongAside {
	Song* booted;
	BootedSongAside() : booted((bootOnce(), currentSong)) { AudioEngine::audioRoutineLocked = true; }
	~BootedSongAside() {
		currentSong = booted;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
	}
};

// The firmware's own synth, kit and audio output (instruments.h), with the synth's oscillators made sines: the blank
// synth's supersaw renders only on ARM.
struct Rendering {
	BootedSongAside aside;
	Instruments world;
	ModelStackWithThreeMainThings* stack;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	// Aligned as the engine's own are: on ARM, at -O2, the model stack and the buffers are read with instructions that
	// fault on a misaligned address (a bare char array here follows the 6 bytes of mpe).
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix{};
	alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb{};

	Rendering() {
		// Setting the instruments up calls AudioEngine::routine(): locked meanwhile, as RenderSpike does.
		AudioEngine::audioRoutineLocked = false;
		world.synth->sources[0].setOscType(OscType::SINE);
		world.synth->sources[1].setOscType(OscType::SINE);
		stack = setupModelStackWithSong(memory.data(), currentSong)
		            ->addTimelineCounter(world.synth_clip)
		            ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
	}
	/// Plays a note on the synth, released (and its release played out) when the test ends, however it ends: a voice
	/// still sounding when the synth is torn down crashes the teardown.
	void play(int32_t note) {
		world.synth->sendNote(stack, true, note, mpe.data(), 0, 100, 0, 0, 0);
		playing = note;
	}
	~Rendering() {
		deluq::outputRenderedTap = nullptr;
		if (playing >= 0) {
			world.synth->sendNote(stack, false, playing, mpe.data(), 0, 64, 0, 0, 0);
			for (int block = 0; block < 200; block++) {
				render();
			}
		}
	}
	int32_t playing = -1;
	/// Renders a block of the song's mix, from silence, as the audio engine does.
	void render() {
		mix.fill({});
		reverb.fill(0);
		currentSong->renderAudio(mix, reverb.data(), 0);
	}
	/// The output's place in the song's list, as the meters number it.
	static int32_t indexOf(Output const* wanted) {
		int32_t index = 0;
		for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next, index++) {
			if (output == wanted) {
				return index;
			}
		}
		FAIL("not in the song");
		return -1;
	}
};
} // namespace

TEST_GROUP(OutputMetersInTheSong) {
	void setup() override { output_meters::install(); }
	void teardown() override {
		output_meters::uninstall();
		// Each test leaves the engine as it found it: nothing it rendered still waiting for the codec, which the next
		// audio routine would play first (doSomeOutputting() before it renders), and no tail in the engine's own
		// effects, so a render of the booted song, stopped, is silent.
		CHECK_EQUAL(0, AudioEngine::renderingBufferOutputEnd - AudioEngine::renderingBufferOutputPos);
		AudioEngine::renderAudio(128);
		int32_t loudest = 0;
		for (int i = 0; i < 128; i++) {
			loudest = std::max({loudest, std::abs(AudioEngine::renderingMemory[i].l),
			                    std::abs(AudioEngine::renderingMemory[i].r)});
		}
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd; // this check's own render
		CHECK_EQUAL(0, loudest);
	}
};

// With a note held on the synth, the synth's meter rises; the kit's and the audio output's, which play nothing, read
// silence; and there are as many meters as outputs.
TEST(OutputMetersInTheSong, APlayingSynthsMeterRisesAndTheSilentOutputsStayAtZero) {
	Rendering song;
	song.play(60);
	for (int32_t output = 0; output < 3; output++) {
		output_meters::meters().take(output); // what they had read before
	}
	for (int block = 0; block < 40; block++) {
		song.render();
	}
	int32_t const synth = Rendering::indexOf(song.world.synth);
	auto const level = output_meters::meters().take(synth);
	CHECK(level.peak > 0);
	CHECK(level.level > 0);
	CHECK_EQUAL(0, output_meters::meters().take(Rendering::indexOf(song.world.kit)).peak);
	CHECK_EQUAL(0, output_meters::meters().take(Rendering::indexOf(song.world.audio)).peak);
	CHECK_EQUAL(3, output_meters::meters().outputs());
}

namespace {
/// What each output added to the mix, summed, as the tap gives it; and the mix after the last output, before the song's
/// effects and volume (Song::renderAudio() applies those after its outputs), summed over each render.
std::array<int64_t, 2> added{};
std::array<int64_t, 2> mixed{};
std::array<int64_t, 2> mixSoFar{};
void sumWhatEachOutputAdded(int32_t index, Output const& /*output*/, std::span<StereoSample const> before,
                            std::span<StereoSample const> after) {
	if (index == 0) { // a new render: the last one's mix is final
		mixed[0] += mixSoFar[0];
		mixed[1] += mixSoFar[1];
	}
	mixSoFar = {};
	for (auto const& sample : after) {
		mixSoFar[0] += sample.l;
		mixSoFar[1] += sample.r;
	}
	if (before.empty()) {
		return;
	}
	for (size_t i = 0; i < after.size(); i++) {
		added[0] += (int64_t)after[i].l - before[i].l;
		added[1] += (int64_t)after[i].r - before[i].r;
	}
}
} // namespace

// The tap sees exactly what the outputs add: rendered from silence, their contributions sum to the outputs' mix, before
// the song's effects.
TEST(OutputMetersInTheSong, TheContributionsTheTapSeesSumToTheOutputsMix) {
	Rendering song;
	song.play(64);
	deluq::outputRenderedTap = sumWhatEachOutputAdded;
	added = {};
	mixed = {};
	mixSoFar = {};
	for (int block = 0; block < 20; block++) {
		song.render();
	}
	mixed[0] += mixSoFar[0];
	mixed[1] += mixSoFar[1];
	CHECK(mixed[0] != 0);
	CHECK_EQUAL(mixed[0], added[0]);
	CHECK_EQUAL(mixed[1], added[1]);
}

// What the meters cost the audio routine, per output and render of 128 frames: the tap's copy of the mix plus the
// meters' pass over it, timed on the synth playing a note. Printed, for the board check to compare; it fails only if
// over 20 us, a gross regression (an output's render of 128 frames is about 2.9 ms of audio). In the thread's own CPU
// time, and between the quickest of many short batches with the meters and without, taken in turn: other work on the
// machine slows some batches, and the figure is the meters', not the machine's.
TEST(OutputMetersInTheSong, TheMetersCostPerOutputAndRender) {
	Rendering song;
	song.play(60);
	constexpr int kBatches = 80;
	constexpr int kRenders = 25; // a batch
	output_meters::install();
	auto* const meters = deluq::outputRenderedTap;
	CHECK(meters != nullptr);
	auto const batch = [&song] {
		auto const seconds = [] {
			timespec at{};
			clock_gettime(CLOCK_THREAD_CPUTIME_ID, &at);
			return (double)at.tv_sec + (double)at.tv_nsec / 1e9;
		};
		double const start = seconds();
		for (int block = 0; block < kRenders; block++) {
			song.render();
		}
		return (seconds() - start) / kRenders;
	};
	double plain = 1;
	double metered = 1;
	for (int i = 0; i < kBatches; i++) {
		deluq::outputRenderedTap = nullptr;
		plain = std::min(plain, batch());
		deluq::outputRenderedTap = meters;
		metered = std::min(metered, batch());
	}
	double const perOutput = (metered - plain) / output_meters::meters().outputs() * 1e6;
	printf("meters: %.2f us per output and render of 128 frames (render %.1f us plain, %.1f us metered, %d outputs)\n",
	       perOutput, plain * 1e6, metered * 1e6, (int)output_meters::meters().outputs());
	CHECK(perOutput < 20);
}

// The kiosk's meters put 0 dB where an output on its own, with the song's volume at its default, reaches full scale at
// the codec (readout::kMixFullScale). Measured through the engine's own render (AudioEngine::renderAudio(): the
// song's volume, its compressor at rest), then its output stage (AudioEngine's doSomeOutputting()): times ONE_Q31 over
// 2^32, then up AUDIO_OUTPUT_GAIN_DOUBLINGS (8), so 2^24 in its rendering buffer is full scale.
TEST(OutputMetersInTheSong, MixFullScaleIsWhereTheCodecClips) {
	Rendering song;
	currentSong->paramManager.getUnpatchedParamSet()
	    ->params[deluge::modulation::params::UNPATCHED_VOLUME]
	    .setCurrentValueBasicForSetup(0);
	int32_t const synth = Rendering::indexOf(song.world.synth);
	song.play(60);
	int32_t output = 0;
	for (int block = 0; block < 400; block++) { // over a second: the compressor's volume eases in
		if (block == 300) {
			output_meters::meters().take(synth);
			output = 0;
		}
		AudioEngine::renderAudio(128);
		for (int i = 0; i < 128; i++) {
			output = std::max(output, std::abs(AudioEngine::renderingMemory[i].l));
		}
	}
	int32_t const mix = output_meters::meters().take(synth).peak;
	CHECK(mix > 0);
	CHECK(output > 0);
	double const fullScale = double(mix) * (1 << 24) / output;
	double const offDb = 20 * std::log10(fullScale / readout::kMixFullScale);
	printf("\nthe mix at full scale: %.0f (2^%.2f), %.2f dB from kMixFullScale, at %.1f dBFS\n", fullScale,
	       std::log2(fullScale), offDb, 20 * std::log10(output / double(1 << 24)));
	DOUBLES_EQUAL(0, offDb, 1);
}
