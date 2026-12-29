// What a player records into a clip as the song view is recorded into the arranger, in the moment before the clip's first
// tick: the arranger gets a clip of its own for that, a take, whose length is worked out from how often the clip has come
// round. Before its first tick that count is -1, and the take was 0 ticks long (engine patch 0097). That is so for up to a tick
// after a clip's pad is pressed a little late, and as recording starts for a clip that plays backwards.
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "definitions_cxx.hpp"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "modulation/automation/auto_param.h"
#include "playback/mode/session.h"

using namespace sampled_song;

extern int32_t wrapLivePos(int32_t pos, int32_t loopLength, bool reversed); // clip.cpp

namespace {
constexpr int kLoop = 384; ///< Ticks, two seconds

enum class Kind { synth, audio };

/// Another synth's clip of four seconds, which plays throughout, and the one the player plays with.
struct Player {
	/// The last tick of anything is as the other clip's note ends.
	Player(Kind kind, bool on, SequenceDirection direction = SequenceDirection::FORWARD, int lastTick = 0) {
		SongFile song(120);
		song.synth("type=\"sine\"", "", lastTick == 0 ? "" : SongFile::row(48, {{0, lastTick}}), 2 * kLoop);
		if (kind == Kind::synth) {
			song.synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}), kLoop);
		}
		else {
			song.audioClip(putWav("TAKELATE", 2, sine(300)), 0, 88200, kLoop);
		}
		loadSong(song);
		clip = currentSong->sessionClips.getClipAtIndex(1);
		clip->activeIfNoSolo = on;
		clip->sequenceDirectionMode = direction;
		changeRootUI(&sessionView);
		view.setActiveModControllableTimelineCounter(clip);
		*view.activeModControllableModelStack.modControllable->getModKnobMode() = 1; // its upper gold knob: the filter's
	}
	~Player() {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
	}
	/// Song pressed with Record held.
	void recordIntoTheArranger() {
		using namespace deluge::hid::button;
		for (bool const on : {true, false}) {
			Buttons::buttonAction(RECORD, on, false);
			if (on) {
				sessionView.buttonAction(SESSION_VIEW, true, false);
				sessionView.buttonAction(SESSION_VIEW, false, false);
			}
		}
		CHECK(playbackHandler.recording == RecordingMode::ARRANGEMENT);
		CHECK(playbackHandler.isEitherClockActive());
	}
	/// Its pad, just past the middle of the other one's loop: it starts late, from where it would be by now.
	void pressItsPadLate() {
		loop.run(2.015);
		int const late = playbackHandler.getActualArrangementRecordPos() - kLoop;
		CHECK_COMPARE(late, >, 0);
		CHECK_COMPARE(late, <, 6);
		session.toggleClipStatus(clip, nullptr, false, 0);
		CHECK(currentSong->isClipActive(clip));
	}
	void turnTheKnob() {
		at = playbackHandler.getActualArrangementRecordPos();
		view.modEncoderAction(1, -5); // down: it is all the way up
	}
	Clip* take() {
		Clip* const active = clip->output->getActiveClip();
		CHECK(active != clip);
		CHECK(active->isArrangementOnlyClip());
		return active;
	}
	/// Every clip and instance of its track has a length, and they follow one another from the start, with nothing between.
	void allHaveALength(int start) {
		auto& instances = clip->output->clipInstances;
		CHECK(instances.getNumElements() > 0);
		int end = start;
		for (int i = 0; i < instances.getNumElements(); i++) {
			ClipInstance const* const instance = instances.getElement(i);
			LONGS_EQUAL(end, instance->pos);
			CHECK_COMPARE(instance->length, >, 0);
			CHECK_COMPARE(instance->clip->loopLength, >, 0);
			end = instance->pos + instance->length;
		}
	}
	/// Where in the arrangement the take's filter first moves.
	int filterMovesAt(ClipInstance const& instance) {
		alignas(8) char memory[MODEL_STACK_MAX_SIZE];
		Clip* const recorded = instance.clip;
		auto* const stack = setupModelStackWithSong(memory, currentSong)
		                        ->addTimelineCounter(recorded)
		                        ->addOtherTwoThingsButNoNoteRow(recorded->output->toModControllable(), &recorded->paramManager);
		AutoParam* const filter =
		    recorded->output->toModControllable()->getParamFromModEncoder(1, stack, false)->autoParam;
		CHECK(filter != nullptr);
		CHECK_COMPARE(filter->nodeCount(), >, 0);
		return instance.pos + filter->nodeAt(0)->pos;
	}
	/// Played on for so long, and Record pressed: what is in the arranger.
	void playOnAndStop(double seconds, int start) {
		loop.run(seconds);
		int const end = playbackHandler.getActualArrangementRecordPos();
		playbackHandler.recordButtonPressed();
		allHaveALength(start);
		auto& instances = clip->output->clipInstances;
		ClipInstance const* const last = instances.getElement(instances.getNumElements() - 1);
		LONGS_EQUAL(end, last->pos + last->length);
		int const moved = filterMovesAt(*instances.getElement(0));
		CHECK_COMPARE(moved, >=, at - 1);
		CHECK_COMPARE(moved, <=, at + 1);
		// As long as the loops played into it, the last not at its end yet; an audio track has a clip for each
		Clip const* const recorded = instances.getElement(0)->clip;
		LONGS_EQUAL(recorded->type == ClipType::AUDIO ? 1 : 3, recorded->loopLength / kLoop);
		LONGS_EQUAL(recorded->type == ClipType::AUDIO ? 3 : 1, instances.getNumElements());
		loop.run(0.5);
		CHECK(playbackHandler.isEitherClockActive());
	}
	MainLoop loop;
	Clip* clip = nullptr;
	int at = 0; ///< When the knob was turned, in the arrangement
};
} // namespace

TEST_GROUP(ArrangementTake){};

// Within the tick that its pad was pressed in, late: it stands a little before its start, not come round once.
TEST(ArrangementTake, AKnobTurnedAsAClipStartsLate) {
	if (noRealCard()) {
		return;
	}
	for (SequenceDirection const direction :
	     {SequenceDirection::FORWARD, SequenceDirection::REVERSE, SequenceDirection::PINGPONG}) {
		for (int const lastTick : {0, kLoop - 4}) { // a loop before its start, or a few ticks
			Player player(Kind::synth, false, direction, lastTick);
			player.recordIntoTheArranger();
			player.pressItsPadLate();
			CHECK_COMPARE(player.clip->repeatCount, <, 0);
			player.turnTheKnob();
			LONGS_EQUAL(kLoop, player.take()->loopLength);
			player.playOnAndStop(4.5, kLoop); // two loops and a bit
		}
	}
}

// An audio clip's take is always one loop long, so this passes without the patch.
TEST(ArrangementTake, AnAudioClipsKnobTurnedAsItStartsLate) {
	if (noRealCard()) {
		return;
	}
	for (int const lastTick : {0, kLoop - 4}) {
		Player player(Kind::audio, false, SequenceDirection::FORWARD, lastTick);
		player.recordIntoTheArranger();
		player.pressItsPadLate();
		CHECK_COMPARE(player.clip->repeatCount, <, 0);
		player.turnTheKnob();
		LONGS_EQUAL(kLoop, player.take()->loopLength);
		player.playOnAndStop(4.5, kLoop);
	}
}

// Backwards, a clip stands at its start before the first tick, not come round once.
TEST(ArrangementTake, AKnobTurnedAsRecordingStartsOnAClipThatPlaysBackwards) {
	if (noRealCard()) {
		return;
	}
	Player player(Kind::synth, true, SequenceDirection::REVERSE);
	player.recordIntoTheArranger();
	LONGS_EQUAL(-1, player.clip->repeatCount);
	player.turnTheKnob();
	LONGS_EQUAL(kLoop, player.take()->loopLength);
	player.playOnAndStop(4.5, 0);
}

// A clip with no length, wherever one came from, has nowhere to play but its start. (A PC's processor stops at the division.)
TEST(ArrangementTake, NoLengthHasNoPositionButTheStart) {
	for (int const pos : {-kLoop, -1, 0, 1, kLoop}) {
		for (bool const reversed : {false, true}) {
			LONGS_EQUAL(0, wrapLivePos(pos, 0, reversed));
			LONGS_EQUAL(0, wrapLivePos(pos, -kLoop, reversed));
		}
	}
	LONGS_EQUAL(kLoop - 1, wrapLivePos(-1, kLoop, false));
}
