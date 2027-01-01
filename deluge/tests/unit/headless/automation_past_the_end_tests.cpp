// What a MIDI keyboard's pitch bend records into a clip in the moment after the clip was made shorter. What plays is worked out
// from the last tick, and no tick was due before the old end, so until the next one the playing position was past the new
// end, and the bend was written there: freeze iiii (engine patch 0094). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "definitions_cxx.hpp"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/melodic_instrument.h"
#include "model/note/note_row.h"
#include "modulation/params/param_set.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"

using namespace sampled_song;

namespace {
/// Two bars of a synth, playing and recording for 1.2 s: to tick 230 or so, the last tick processed long before.
struct Recording {
	explicit Recording(std::string const& notes = "", bool reversed = false) {
		loadSong(SongFile(120).synth("type=\"sine\"", "", notes, 768));
		clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
		if (reversed) {
			clip->sequenceDirectionMode = SequenceDirection::REVERSE;
		}
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		loop.run(1.2);
		CHECK(playbackHandler.isCurrentlyRecording());
		at = int32_t(clip->getLivePos());
	}
	ModelStackWithTimelineCounter* stack() {
		return setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip);
	}
	/// A pitch bend, as MIDI Follow gives one to the current clip's synth.
	void bend(int32_t value) {
		static_cast<MelodicInstrument*>(clip->output)->processParamFromInputMIDIChannel(CC_NUMBER_PITCH_BEND, value, stack());
	}
	/// The clip's recorded bend, all of it within its length.
	AutoParam const& bendRecorded() const { return within(clip->paramManager, clip->loopLength); }
	static AutoParam const& within(ParamManager& params, int32_t length) {
		ExpressionParamSet* const expression = params.getExpressionParamSet();
		CHECK(expression != nullptr);
		AutoParam const& pitch = expression->params[0];
		CHECK(pitch.nodeCount() > 0);
		for (int32_t i = 0; i < pitch.nodeCount(); i++) {
			CHECK(pitch.nodeAt(i)->pos >= 0 && pitch.nodeAt(i)->pos < length);
		}
		return pitch;
	}
	static bool hasNodeAt(AutoParam const& param, int32_t pos) {
		for (int32_t i = 0; i < param.nodeCount(); i++) {
			if (param.nodeAt(i)->pos == pos) {
				return true;
			}
		}
		return false;
	}
	MainLoop loop;
	InstrumentClip* clip = nullptr;
	int32_t at = 0; ///< where it played
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
};
} // namespace

TEST_GROUP(AutomationPastTheEnd) {
	void teardown() override {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
	}
};

// Cut to half a bar, the clip goes on from 230 - 192, and that is where the bend belongs.
TEST(AutomationPastTheEnd, ABendAsItsClipIsShortenedGoesWhereTheClipGoesOn) {
	if (noRealCard()) {
		return;
	}
	Recording one;
	CHECK(one.at > 220 && one.at < 240);
	currentSong->setClipLength(one.clip, 192, nullptr);
	one.bend(1 << 30);
	CHECK(Recording::hasNodeAt(one.bendRecorded(), one.at - 192));
	one.loop.run(2);
	one.bendRecorded();
}

// Cut to a quarter of a beat, the next tick takes it back by one loop only, so it is past the end for a few ticks more.
TEST(AutomationPastTheEnd, AndWhenItIsManyLoopsPastTheEnd) {
	if (noRealCard()) {
		return;
	}
	Recording one;
	currentSong->setClipLength(one.clip, 48, nullptr);
	for (int i = 0; i < 30; i++) {
		one.bend((i + 1) << 24);
		one.bendRecorded();
		one.loop.run(0.002);
	}
}

// Backwards it was before the start: freeze E437.
TEST(AutomationPastTheEnd, AndInAClipThatPlaysBackwards) {
	if (noRealCard()) {
		return;
	}
	Recording one("", true);
	CHECK(one.at > 528 && one.at < 548); // 768 - 230
	currentSong->setClipLength(one.clip, 192, nullptr);
	one.bend(1 << 30);
	CHECK(Recording::hasNodeAt(one.bendRecorded(), one.at - 2 * 192));
}

// A row with a length of its own, bent by an MPE keyboard's finger: freeze llll.
TEST(AutomationPastTheEnd, AndInARowWithALengthOfItsOwn) {
	if (noRealCard()) {
		return;
	}
	Recording one(SongFile::row(60, {{0, 24}}));
	NoteRow* const row = one.clip->noteRows.getElement(0);
	auto* const stack = one.stack()->addNoteRow(one.clip->getNoteRowId(row, 0), row);
	row->setLength(stack, 96, nullptr, stack->getLastProcessedPos(), false);
	LONGS_EQUAL(96, stack->getLoopLength());
	CHECK(row->recordPolyphonicExpressionEvent(stack, 1 << 30, 0, false));
	CHECK(Recording::hasNodeAt(Recording::within(row->paramManager, 96), one.at % 96));
}

// In an arrangement, a clip put in and taken out again as it plays, by an undo or by hand, stayed marked as playing, though no
// tick moved it any more, and its synth's bends were still recorded into it (freeze iiii, until engine patch 0094 kept them within
// its length). It ends as at the end of its place in the arrangement (engine patch 0151), and plays again with a redo.
TEST(AutomationPastTheEnd, AClipTakenOutOfThePlayingArrangementIsRecordedIntoNoMore) {
	if (noRealCard()) {
		return;
	}
	enum class Way { undone, byHand, undoneAndRedone };
	for (Way const way : {Way::undone, Way::byHand, Way::undoneAndRedone}) {
		loadSong(SongFile(120).synth("type=\"sine\"", "", "").synth("type=\"sine\"", "", "", 3840));
		auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
		Clip* const other = currentSong->sessionClips.getClipAtIndex(1); // plays on throughout
		for (Clip* const one : {static_cast<Clip*>(clip), other}) {
			CHECK(one->output->clipInstances.insertAtIndex(0) == Error::NONE);
			ClipInstance* const instance = one->output->clipInstances.getElement(0);
			instance->pos = 0;
			instance->length = one->loopLength * (one == clip ? 8 : 1);
			instance->clip = one;
		}
		currentSong->lastClipInstanceEnteredStartPos = 0;
		MainLoop loop;
		Action* const action = actionLogger.getNewAction(ActionType::CLIP_INSTANCE_EDIT, ActionAddition::NOT_ALLOWED);
		CHECK(action != nullptr);
		action->recordClipInstanceExistenceChange(clip->output, clip->output->clipInstances.getElement(0),
		                                          ExistenceChangeType::CREATE);
		playbackHandler.recording = RecordingMode::NORMAL;
		playbackHandler.playButtonPressed(0);
		loop.run(0.8);
		CHECK(currentPlaybackMode == &arrangement);
		CHECK(currentSong->isClipActive(clip));
		if (way == Way::byHand) { // as the arranger does with a clip's pad pressed and let go
			ClipInstance const taken = *clip->output->clipInstances.getElement(0);
			clip->output->clipInstances.deleteAtIndex(0);
			arrangement.rowEdited(clip->output, taken.pos, taken.pos + taken.length, clip, nullptr);
		}
		else {
			actionLogger.undo();
		}
		LONGS_EQUAL(0, clip->output->clipInstances.getNumElements());
		CHECK_FALSE(currentSong->isClipActive(clip));
		loop.run(0.5);
		CHECK(playbackHandler.isEitherClockActive());
		CHECK(currentSong->isClipActive(other));

		if (way == Way::undoneAndRedone) {
			actionLogger.redo();
			LONGS_EQUAL(1, clip->output->clipInstances.getNumElements());
			CHECK(currentSong->isClipActive(clip));
			int32_t const at = clip->lastProcessedPos;
			loop.run(0.5);
			CHECK(clip->lastProcessedPos != at);
		}
		else {
			alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
			auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip);
			static_cast<MelodicInstrument*>(clip->output)->processParamFromInputMIDIChannel(CC_NUMBER_PITCH_BEND, 1 << 30, stack);
			ExpressionParamSet* const expression = clip->paramManager.getExpressionParamSet();
			LONGS_EQUAL(0, expression == nullptr ? 0 : expression->params[0].nodeCount());
		}
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
	}
}
