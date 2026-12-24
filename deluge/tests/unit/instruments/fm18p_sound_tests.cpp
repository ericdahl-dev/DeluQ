// A Sound in the hosted mode FM1-8P (engine patch 0019): its notes go to the hosted engine, and wherever the firmware
// ends a Sound's voices the engine falls silent too. The firmware's paths, by the Sound function they come through:
//   note-off, clip stopped, track muted, clip deleted while it plays  -> the notes' note-offs: release, the tail rings
//   song stop                                                        -> all notes off: release, the tail rings
//   song swap (AudioEngine::killAllVoices), sample and DX7 loads      -> killAllVoices: cut at once
//   preset change, track removed, clip detached, hibernation          -> wontBeRenderedForAWhile: cut, rendering skipped
// These tests call those Sound functions; the clip and song paths above them are the firmware's own.
#include "CppUTest/TestHarness.h"
#include "fm18p_hosted.h"
#include "instruments.h"
#include "model/model_stack.h"
#include <array>
#include <vector>

namespace {
int16_t const kMpe[kNumExpressionDimensions] = {0, 0, 0};

struct Fm18pTrack {
	Instruments world;
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	uint32_t refusedBefore = hosted::Slot::refusedSets();

	Fm18pTrack() { world.synth->setSynthMode(SynthMode::FM1_8P, world.song); }
	// The trap never fired: no engine was made or freed in the audio routine or while rendering
	~Fm18pTrack() { LONGS_EQUAL(refusedBefore, hosted::Slot::refusedSets()); }

	ModelStackWithThreeMainThings* stack() {
		return world.stack(memory)
		    ->addTimelineCounter(world.synth_clip)
		    ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
	}
	void note(bool on, int32_t code) { world.synth->sendNote(stack(), on, code, kMpe, 0, 100, 0, 0, 0); }
	// The engine's output for @p frames, as Sound::render takes it
	int32_t loudest(size_t frames) {
		std::vector<int32_t> out(2 * frames, 0);
		for (size_t at = 0; at < frames; at += 32) {
			world.synth->hosted_.renderAdd(&out[2 * at], 32);
		}
		int32_t most = 0;
		for (int32_t sample : out) {
			most = std::max(most, sample < 0 ? -sample : sample);
		}
		return most;
	}
};
} // namespace

TEST_GROUP(Fm18pSound){};

TEST(Fm18pSound, ANoteGoesToTheEngineAndMakesNoVoice) {
	Fm18pTrack track;
	CHECK_FALSE(track.world.synth->hasActiveVoices());
	track.note(true, 60);
	CHECK_TRUE(track.world.synth->hasActiveVoices());
	LONGS_EQUAL(0, track.world.synth->numActiveVoices()); // no Deluge Voice
	CHECK_TRUE(track.world.synth->anyNoteIsOn());
	CHECK_TRUE(track.loudest(22050) > 0);
}

TEST(Fm18pSound, ANoteOffReleasesAndTheTailRingsOutToSilence) {
	Fm18pTrack track;
	track.note(true, 60);
	track.loudest(22050);
	track.note(false, 60);
	CHECK_TRUE(track.world.synth->hasActiveVoices()); // the release
	CHECK_TRUE(track.loudest(4410) > 0);
	for (int second = 0; second < 30 && track.world.synth->hasActiveVoices(); second++) {
		track.loudest(44100);
	}
	CHECK_FALSE(track.world.synth->hasActiveVoices());
	LONGS_EQUAL(0, track.loudest(4410));
}

TEST(Fm18pSound, AllNotesOffReleasesEveryNote) {
	Fm18pTrack track;
	for (int32_t code : {48, 55, 60, 64}) {
		track.note(true, code);
	}
	track.loudest(22050);
	track.world.synth->allNotesOff(track.stack(), track.world.synth->getArp());
	CHECK_TRUE(track.world.synth->hasActiveVoices()); // rings
	for (int second = 0; second < 30 && track.world.synth->hasActiveVoices(); second++) {
		track.loudest(44100);
	}
	CHECK_FALSE(track.world.synth->hasActiveVoices());
}

// A song swap, and the loads that kill a sound's voices: silent at once, while it plays and while it rings
TEST(Fm18pSound, KillAllVoicesCutsTheEngineWhilePlayingAndWhileRinging) {
	for (bool ringing : {false, true}) {
		Fm18pTrack track;
		track.note(true, 60);
		track.loudest(22050);
		if (ringing) {
			track.note(false, 60);
			track.loudest(2205);
		}
		CHECK_TRUE(track.world.synth->hasActiveVoices());
		track.world.synth->killAllVoices();
		CHECK_FALSE(track.world.synth->hasActiveVoices());
		LONGS_EQUAL(0, track.loudest(4410));
	}
}

// A preset change, a removed track, a detached clip: cut, and the Sound agrees that it can stop rendering (the
// firmware freezes with E322 here if it doesn't)
TEST(Fm18pSound, WontBeRenderedForAWhileCutsTheEngineWhilePlayingAndWhileRinging) {
	for (bool ringing : {false, true}) {
		Fm18pTrack track;
		track.note(true, 60);
		track.note(true, 67);
		track.loudest(22050);
		if (ringing) {
			track.note(false, 60);
			track.note(false, 67);
			track.loudest(2205);
		}
		track.world.synth->wontBeRenderedForAWhile();
		CHECK_FALSE(track.world.synth->hasActiveVoices());
		CHECK_TRUE(track.world.synth->skippingRendering);
		LONGS_EQUAL(0, track.loudest(4410));
	}
}

// Leaving the mode, or the Sound going away, with notes still on: the engine is freed, outside the audio routine
TEST(Fm18pSound, LeavingTheModeWithNotesOnFreesTheEngine) {
	Fm18pTrack track;
	track.note(true, 60);
	track.loudest(4410);
	track.world.synth->setSynthMode(SynthMode::SUBTRACTIVE, track.world.song);
	CHECK_FALSE(track.world.synth->hosted_);
	CHECK_FALSE(track.world.synth->hasActiveVoices());
	track.world.synth->setSynthMode(SynthMode::FM1_8P, track.world.song);
	track.note(true, 60); // and the Sound is destroyed with it on, when the test ends
}

// The trap: inside the audio routine no engine is made or freed; the call is refused and counted
TEST(Fm18pSound, InsideTheAudioRoutineNoEngineIsMadeOrFreed) {
	hosted::Slot slot;
	const uint32_t before = hosted::Slot::refusedSets();
	{
		hosted::InAudioRoutine inRoutine;
		slot.set(hosted::Kind::FM1_8P);
		CHECK_FALSE(slot);
		LONGS_EQUAL(before + 1, hosted::Slot::refusedSets());
	}
	slot.set(hosted::Kind::FM1_8P);
	CHECK_TRUE(slot);
	{
		hosted::InAudioRoutine inRoutine;
		slot.set(hosted::Kind::NONE);
		CHECK_TRUE(slot); // still there
		LONGS_EQUAL(before + 2, hosted::Slot::refusedSets());
	}
	slot.set(hosted::Kind::NONE);
	CHECK_FALSE(slot);
}
