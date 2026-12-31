// Each track on outputs of its own (track_outputs.h), from the engine's own render to what the sound card's player takes:
// the firmware's synth, kit and audio output (instruments.h), the audio engine's render and output stage, the Codec ring
// and the track ring. The card is the test's (card_by_hand.h), so nothing here goes by the clock.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "card_by_hand.h"
#include "engine_status.h"
#include "host_audio.h"
#include "instruments.h"
#include "output_meters.h"
#include "processing/engines/audio_engine.h"
#include "processing/source.h"
#include "processing/stem_export/stem_export.h"
#include "track_outputs.h"
#include "track_ring.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

// audio_engine.cpp's own, which its header doesn't declare.
namespace AudioEngine {
void renderAudio(size_t numSamples);
extern volatile int voices_started_this_render;
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine
extern uint32_t jcong; // the firmware's random numbers' state (util/waves.cpp)

namespace {
using host_audio::TrackRing;
/// The ring's clock: a period's time passes with each the card takes, so the engine sees the room at once.
uint64_t ticks = 1;
uint64_t ticksNow() {
	return ticks;
}

/// The booted song set aside, and the audio engine's routine locked, while a test renders.
struct BootedSongAside {
	Song* booted;
	BootedSongAside() : booted((bootOnce(), currentSong)) { AudioEngine::audioRoutineLocked = true; }
	~BootedSongAside() {
		currentSong = booted;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
		AudioEngine::audioRoutineLocked = false;
	}
};

/// A song playing a note on its synth, through the engine to a card with this many pairs for tracks.
struct Playing {
	BootedSongAside aside;
	Instruments world;
	std::array<int16_t, kNumExpressionDimensions> mpe{};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	std::vector<StereoSample> mix;                                  ///< What the card took, on outputs 1 and 2
	std::array<std::vector<StereoSample>, TrackRing::kMaxPairs> tracks; ///< And on each pair after them
	std::unique_ptr<CardByHand> card;

	explicit Playing(unsigned pairs) {
		AudioEngine::audioRoutineLocked = false; // setting the instruments up calls it
		world.synth->sources[0].setOscType(OscType::SINE); // the blank synth's supersaw renders only on ARM
		world.synth->sources[1].setOscType(OscType::SINE);
		world.synth_clip->paramManager.getPatchedParamSet()
		    ->params[params::GLOBAL_REVERB_AMOUNT]
		    .setCurrentValueBasicForSetup(std::numeric_limits<int32_t>::min());
		AudioEngine::audioRoutineLocked = true;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
		host_audio::setClock(&ticksNow);
		plug(pairs);
		// Every test from the same place: the ring full but for the rest of a period, and the next window at a period's start.
		play(256);
		length_ = 31 - (AudioEngine::i2sTXBufferPos - uint32_t(uintptr_t(getTxBufferStart()))) / sizeof(StereoSample) % 32;
		play(1);
		length_ = 0;
		mix.clear();
		tracks = {};
		jcong = 380116160; // its value at start-up: a new song seeds it from a running timer
		note(true);
	}
	~Playing() {
		note(false);
		play(200 * 128); // its release, out
		card.reset();
		track_outputs::follow(0);
		host_audio::trackRing().start(0, 0);
		host_audio::setClock(nullptr);
	}
	void note(bool on) {
		AudioEngine::voices_started_this_render = 0; // as each audio routine's render does: it limits how many may start
		auto* const stack = world.stack(memory)
		                        ->addTimelineCounter(world.synth_clip)
		                        ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
		world.synth->sendNote(stack, on, 60, mpe.data(), 0, on ? 100 : 64, 0, 0, 0);
	}
	/// Another card in place of the one there, as host_audio::start() opens one and the instance follows it.
	void plug(unsigned pairs) {
		card.reset();
		uint32_t const place = uint32_t((int32_t*)getTxBufferCurrentPlace() - getTxBufferStart()) / 2;
		host_audio::trackRing().start(pairs, place);
		track_outputs::follow(pairs);
		card = std::make_unique<CardByHand>([this](host_audio::Period& period) {
			auto const* const frames = period.frames();
			for (uint32_t i = 0; i < host_audio::Period::kFrames; i++) {
				mix.push_back({frames[i * 4], frames[i * 4 + 1]});
			}
			TrackRing& ring = host_audio::trackRing();
			bool const whole = ring.pairs() > 0 && ring.take(period.place());
			for (unsigned pair = 0; pair < TrackRing::kMaxPairs; pair++) {
				int32_t const* const samples = ring.pair(pair, period.place());
				for (uint32_t i = 0; i < host_audio::Period::kFrames; i++) {
					tracks[pair].push_back(whole && pair < ring.pairs() ? StereoSample{samples[i * 2], samples[i * 2 + 1]}
					                                                    : StereoSample{0, 0});
				}
			}
		});
	}
	/// The engine renders this many frames, in windows of every length, and the card plays as it gives room.
	void play(size_t frames) {
		for (size_t done = 0; done < frames;) {
			size_t const n = length_ = length_ % 128 + 1;
			AudioEngine::renderAudio(n);
			while (!AudioEngine::doSomeOutputting()) {
				ticks += 33330000ull * 32 / 44100;
				card->takePeriod();
			}
			done += n;
		}
	}
	/// What was heard until now, forgotten: the ring's 128 frames that are still to come go with it.
	void forget() {
		play(256);
		mix.clear();
		for (auto& track : tracks) {
			track.clear();
		}
	}
	static bool silent(std::vector<StereoSample> const& samples) {
		return std::ranges::all_of(samples, [](StereoSample const& s) { return s.l == 0 && s.r == 0; });
	}
	/// The track beside the mix, moved by this many frames, and put through what the song's compressor does to the mix even
	/// at rest: its saturation (getTanHAntialiased()) goes by the mean of each sample and the one before, so the mix comes
	/// out half a sample behind its tracks. How much of the mix's power is left when the track is taken
	/// from it, at the level that leaves the least; and that level.
	struct Left {
		double power;
		double gain;
	};
	Left mixLess(unsigned pair, int moved) const {
		double mm = 0;
		double mt = 0;
		double tt = 0;
		for (size_t i = 2; i + 1 < mix.size(); i++) {
			double const m = mix[i].l;
			size_t const at = size_t(ptrdiff_t(i) + moved);
			double const t = (double(tracks[pair][at].l) + double(tracks[pair][at - 1].l)) / 2;
			mm += m * m;
			mt += m * t;
			tt += t * t;
		}
		return {.power = (mm - mt * mt / tt) / mm, .gain = mt / tt};
	}

private:
	size_t length_ = 0;
};
} // namespace

TEST_GROUP(TrackOutputs) {
	void setup() override { output_meters::install(); }
	void teardown() override { output_meters::uninstall(); }
};

// A song of one dry track: its pair is the mix, at the same places. Take one from the other and next to nothing is left;
// a sample to either side, thousands of times that is. (Not zero: the mix goes through the song's volume and its
// compressor's saturation, and gets a random number under its last bit, audio_engine.cpp, doSomeOutputting().)
TEST(TrackOutputs, ATracksPairIsInStepWithTheMixToTheSample) {
	Playing song(8);
	song.play(60000); // the master compressor's volume eases in
	song.forget();
	song.play(20000);
	CHECK_FALSE(Playing::silent(song.tracks[0]));
	auto const inStep = song.mixLess(0, 0);
	auto const early = song.mixLess(0, -1);
	auto const late = song.mixLess(0, 1);
	double const db = 20 * std::log10(inStep.gain);
	printf("\nthe mix less its one track: %.1f dB in step, %.1f and %.1f dB a sample off; the mix is %.2f dB over the track\n",
	       10 * std::log10(std::max(inStep.power, 1e-30)), 10 * std::log10(early.power), 10 * std::log10(late.power), db);
	CHECK(inStep.power * 1000 < early.power);
	CHECK(inStep.power * 1000 < late.power);
	DOUBLES_EQUAL(1.4, db, 1); // as loud as in the mix, near enough, and never louder
	CHECK_EQUAL(0u, host_audio::trackRing().late());
	// The kit and the audio track have the next pairs, and play nothing; past them there is no track.
	for (unsigned pair = 1; pair < TrackRing::kMaxPairs; pair++) {
		CHECK(Playing::silent(song.tracks[pair]));
	}
}

// Tracks added while it plays, one that sounds and one that doesn't: the synth stays on its pair.
TEST(TrackOutputs, ATrackAddedDoesNotMoveTheOthers) {
	Playing song(8);
	song.play(4000);
	song.world.addMidiClip();
	currentSong->createNewAudioOutput(nullptr);
	song.forget();
	song.play(4000);
	CHECK_FALSE(Playing::silent(song.tracks[0]));
	for (unsigned pair = 1; pair < TrackRing::kMaxPairs; pair++) {
		CHECK(Playing::silent(song.tracks[pair]));
	}
}

// Unplugged, then a card with fewer outputs, then one with two: the tracks follow, and with two outputs nothing of this
// is left in the engine's way: the tap is the meters' own, and the engine sends nothing here.
TEST(TrackOutputs, AnotherCardIsFollowedAndOneWithTwoOutputsCostsNothing) {
	auto* const meters = deluq::outputRenderedTap;
	{
		Playing song(8);
		CHECK(deluq::outputRenderedTap != meters);
		CHECK(track_outputs::wanted());
		song.play(4000);
		song.plug(1);
		song.forget();
		song.play(4000);
		CHECK_FALSE(Playing::silent(song.tracks[0]));
		CHECK_EQUAL(0u, host_audio::trackRing().late());
		song.plug(0);
		CHECK(deluq::outputRenderedTap == meters);
		CHECK_FALSE(track_outputs::wanted());
		song.forget();
		song.play(4000);
		CHECK_FALSE(Playing::silent(song.mix));
		CHECK(Playing::silent(song.tracks[0]));
		CHECK(output_meters::meters().take(2).peak > 0); // the synth, the song's last output: metered all along
	}
	CHECK(deluq::outputRenderedTap == meters);
}

// What the screens are told (engine_status::Status::trackOutput), as the instance wires it: with the mix and eight pairs
// the song's three tracks that sound are on 3/4, 5/6 and 7/8, the synth first, and a MIDI track on none; with one pair
// only the synth has outputs; with an interface of two outputs, or unplugged, nobody has, as with no card at all.
TEST(TrackOutputs, TheScreensAreToldEachTracksOutputs) {
	engine_status::trackOutputOf = track_outputs::firstOutputOf;
	{
		Playing song(8);
		song.world.addMidiClip();
		song.play(4000);
		auto const status = std::make_unique<engine_status::Status>();
		engine_status::collect(*status);
		std::array<int, 4> counts{};
		int synthOutput = -1;
		for (int32_t i = 0; i < status->trackCount; i++) {
			int const first = status->trackOutput[i];
			if (status->tracks[i].kind == engine_status::Kind::midi) {
				CHECK_EQUAL(0, first);
				continue;
			}
			CHECK(first == 3 || first == 5 || first == 7);
			counts[size_t(first / 2)]++;
			if (status->tracks[i].kind == engine_status::Kind::synth) {
				synthOutput = first;
			}
		}
		CHECK_EQUAL(1, counts[1]);
		CHECK_EQUAL(1, counts[2]);
		CHECK_EQUAL(1, counts[3]);
		CHECK_EQUAL(3, synthOutput); // the one that is heard on the first pair (ATracksPairIsInStepWithTheMixToTheSample)
		STRCMP_EQUAL("3/4", engine_status::outputsText(uint8_t(synthOutput)).text);

		song.plug(1);
		song.play(4000);
		engine_status::collect(*status);
		int with = 0;
		for (int32_t i = 0; i < status->trackCount; i++) {
			with += status->trackOutput[i] != 0;
			CHECK(status->trackOutput[i] == 0 || status->tracks[i].kind == engine_status::Kind::synth);
		}
		CHECK_EQUAL(1, with);

		song.plug(0);
		song.play(4000);
		engine_status::collect(*status);
		for (int32_t i = 0; i < status->trackCount; i++) {
			CHECK_EQUAL(0, status->trackOutput[i]);
		}
	}
	engine_status::trackOutputOf = nullptr;
	STRCMP_EQUAL("", engine_status::outputsText(0).text);
	STRCMP_EQUAL("9/10", engine_status::outputsText(9).text);
	STRCMP_EQUAL("17/18", engine_status::outputsText(17).text);
}

// While stems are exported in real time the pairs are silent, as upstream's track buses are.
TEST(TrackOutputs, StemsLeaveThePairsSilent) {
	Playing song(8);
	song.play(4000);
	bool const was = stemExport.processStarted;
	stemExport.processStarted = true;
	song.forget();
	song.play(4000);
	bool const mixHeard = !Playing::silent(song.mix);
	bool const trackHeard = !Playing::silent(song.tracks[0]);
	stemExport.processStarted = was;
	CHECK(mixHeard);
	CHECK_FALSE(trackHeard);
}

// The mix is the same to the bit, whether the tracks play beside it or not.
TEST(TrackOutputs, TheMixIsTheSameWithTheTracksOnOutputsOrNot) {
	auto const mixWith = [](unsigned pairs) {
		Playing song(pairs);
		song.forget();
		song.play(20000);
		return song.mix;
	};
	auto const with = mixWith(8);
	auto const without = mixWith(0);
	CHECK_EQUAL(without.size(), with.size());
	size_t differing = 0;
	for (size_t i = 0; i < with.size(); i++) {
		differing += with[i].l != without[i].l || with[i].r != without[i].r ? 1 : 0;
	}
	CHECK_EQUAL(0u, differing);
	CHECK_FALSE(Playing::silent(with));
}
