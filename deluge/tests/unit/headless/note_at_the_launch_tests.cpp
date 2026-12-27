// Notes recorded just before a clip is stopped by a launch: quantized later, they go to where the clip stops, or past it
// (engine patch 0075). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/mode/session.h"

using namespace sampled_song;

TEST_GROUP(NoteAtTheLaunch) {
	void teardown() override {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
	}
};

namespace {
/// Two bars of a synth and one of another play. The second is to be soloed, which it is at the end of the bar, and just
/// before that a note is recorded into the first, as an MPE keyboard's is. Where the note went, in ticks, or -1.
int32_t recordedBeforeTheOtherIsSoloed(bool reversed) {
	loadSong(SongFile(120)
	             .synth("type=\"sine\"", "", SongFile::row(60, {{0, 24}, {600, 24}}), 768)
	             .synth("type=\"sine\"", "", SongFile::row(64, {{0, 24}})));
	auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
	LONGS_EQUAL(768, clip->loopLength);
	if (reversed) {
		clip->sequenceDirectionMode = SequenceDirection::REVERSE;
	}
	MainLoop loop;
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(1);
	session.soloClipAction(currentSong->sessionClips.getClipAtIndex(1), false, 0);
	loop.run(0.98); // 4 ticks before the end of the bar, at 2 s: nearer to it than to the step of 12 ticks before
	CHECK(currentSong->isClipActive(clip));

	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip);
	NoteRow* const row = clip->noteRows.getElement(0);
	int16_t const pressed[kNumExpressionDimensions] = {100, 200, 300};
	clip->recordNoteOn(stack->addNoteRow(clip->getNoteRowId(row, 0), row), 100, false, pressed);
	int32_t found = -1;
	for (int32_t i = 0; i < row->notes.getNumElements(); i++) {
		int32_t const pos = row->notes.getElement(i)->pos;
		found = pos != 0 && pos != 600 ? pos : found;
	}
	loop.run(0.5);
	CHECK_FALSE(currentSong->isClipActive(clip));
	ParamCollectionSummary* const summary = row->paramManager.getExpressionParamSetSummary();
	CHECK(summary->paramCollection != nullptr);
	auto* const params = static_cast<ExpressionParamSet*>(summary->paramCollection);
	auto* const ofTheRow = stack->addNoteRow(clip->getNoteRowId(row, 0), row)->addOtherTwoThingsAutomaticallyGivenNoteRow();
	int32_t const noteOn = found + (reversed ? 1 : 0); // backwards, a note begins at its end
	for (int32_t m = 0; m < kNumExpressionDimensions; m++) { // what was pressed, from the note on
		auto* const one = ofTheRow->addParamCollection(params, summary)->addAutoParam(m, &params->params[m]);
		CHECK(params->params[m].isAutomated());
		LONGS_EQUAL(pressed[m] << 16, params->params[m].getValueAtPos(noteOn, one, reversed));
	}
	return found;
}
} // namespace

// The place in the clip where its playing ends was taken for the end of what the note's finger does too: nothing was left to
// write it to, freeze E428.
TEST(NoteAtTheLaunch, QuantizedToWhereItsClipStopsItIsRecorded) {
	if (noRealCard()) {
		return;
	}
	LONGS_EQUAL(384, recordedBeforeTheOtherIsSoloed(false));
}

// Played backwards, the clip gets there from the other side: freeze HHHH.
TEST(NoteAtTheLaunch, AndSoInAClipThatPlaysBackwards) {
	if (noRealCard()) {
		return;
	}
	CHECK(recordedBeforeTheOtherIsSoloed(true) > 0);
}
