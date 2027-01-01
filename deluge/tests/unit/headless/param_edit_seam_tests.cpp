// The parameter-edit seam (engine patch 0002, docs/push2-ux-spec.md section 2.3): View::modEncoderActionForParam()
// turns any parameter the host names by an encoder offset, through the code a gold-knob turn runs
// (View::modEncoderAction_existentParam()), so step locks, step automation, MIDI follow feedback and the stutter
// exclusion behave as they do for a gold knob. Needs the card's song, which opens in clip view on a synth clip.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_song.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/view.h"
#include "hid/encoders.h"
#include "hid/led/indicator_leds.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/output.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "modulation/patch/patch_cable_set.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/sound/sound.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include <array>
#include <cstdlib>

namespace params = deluge::modulation::params;

TEST_GROUP(ParamEditSeam){};

namespace {
// The card's song in clip view, on its synth clip, with the view's active controls the synth's.
void openTheCardsSongInClipView() {
	bootOnce();
	loadHeadlessSong();
	CHECK(getRootUI() == &instrumentClipView);
	CHECK(getCurrentInstrumentClip()->output->type == OutputType::SYNTH);
	CHECK(view.activeModControllableModelStack.modControllable != nullptr);
}

// The active synth's patched parameter paramId, in a model stack of its own (in memory, which must hold
// MODEL_STACK_MAX_SIZE bytes), as the host would name it.
ModelStackWithAutoParam* patchedParam(char* memory, int32_t paramId) {
	copyModelStack(memory, &view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
	auto* stack = reinterpret_cast<ModelStackWithThreeMainThings*>(memory)->getPatchedAutoParamFromId(paramId);
	CHECK(stack->autoParam != nullptr);
	return stack;
}

int32_t knobPosOf(ModelStackWithAutoParam* stack) {
	return stack->paramCollection->paramValueToKnobPos(stack->autoParam->getCurrentValue(), stack);
}

// The song playing from session view with record on, its synth clip active and armed, as the play and record buttons
// leave it (no audio runs: the clock is only marked active). With ARRANGEMENT, as session view's record-while-playing
// starts arrangement recording: each active clip gets its first instance in the arrangement at 0, and the clips play
// from there. Ends it all on leaving scope.
class Recording {
public:
	explicit Recording(RecordingMode mode) {
		InstrumentClip* clip = getCurrentInstrumentClip();
		clip->activeIfNoSolo = true;
		clip->armedForRecording = true;
		clip->lastProcessedPos = 0;
		if (mode == RecordingMode::ARRANGEMENT) {
			CHECK(currentSong->placeFirstInstancesOfActiveClips(0) == Error::NONE);
			arrangement.playbackStartedAtPos = 0;
		}
		currentPlaybackMode = &session;
		playbackHandler.playbackState = PLAYBACK_CLOCK_INTERNAL_ACTIVE;
		playbackHandler.ticksLeftInCountIn = 0;
		playbackHandler.nextTimerTickScheduled = 0; // the clock stands at the start, wherever the last playback left it
		playbackHandler.lastSwungTickActioned = 0;
		playbackHandler.recording = mode;
	}
	~Recording() {
		playbackHandler.recording = RecordingMode::OFF;
		playbackHandler.playbackState = 0;
	}
	Recording(Recording const&) = delete;
	Recording& operator=(Recording const&) = delete;
};

// What a turn of the filter frequency by 3 did while arrangement recording, read before recording ends.
struct ArrangementTurn {
	int32_t takesMade;
	bool takeIsOfTheClip;
	bool viewIsOnTheTake;
	int32_t takeKnobPosMoved;
	int32_t clipKnobPosMoved;
};

// Turns the filter frequency by 3, with turn(), while arrangement recording, and reads what it did.
template <typename Turn>
ArrangementTurn turnWhileArrangementRecording(Turn turn) {
	openTheCardsSongInClipView();
	*view.activeModControllableModelStack.modControllable->getModKnobMode() = 1;
	InstrumentClip* clip = getCurrentInstrumentClip();
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* frequency = patchedParam(memory, params::LOCAL_LPF_FREQ);
	AutoParam* clipFrequency = frequency->autoParam;
	int32_t const start = clipFrequency->getCurrentValue();
	int32_t const startKnobPos = knobPosOf(frequency);
	CHECK(startKnobPos <= 64 - 3);
	int32_t const takesBefore = currentSong->arrangementOnlyClips.getNumElements();

	Recording recording(RecordingMode::ARRANGEMENT);
	turn(frequency);

	ArrangementTurn turned{};
	turned.takesMade = currentSong->arrangementOnlyClips.getNumElements() - takesBefore;
	if (turned.takesMade == 1) {
		auto* take = static_cast<InstrumentClip*>(currentSong->arrangementOnlyClips.getClipAtIndex(0));
		turned.takeIsOfTheClip = take->beingRecordedFromClip == clip;
		turned.viewIsOnTheTake = view.activeModControllableModelStack.getTimelineCounterAllowNull() == take;
		char takeMemory[MODEL_STACK_MAX_SIZE];
		ModelStackWithThreeMainThings* takeStack = setupModelStackWithThreeMainThingsButNoNoteRow(
		    takeMemory, currentSong, clip->output->toModControllable(), take, &take->paramManager);
		ModelStackWithAutoParam* takeFrequency = takeStack->getPatchedAutoParamFromId(params::LOCAL_LPF_FREQ);
		turned.takeKnobPosMoved = knobPosOf(takeFrequency) - startKnobPos;
	}
	turned.clipKnobPosMoved = clipFrequency->getCurrentValue() == start ? 0 : 1;
	return turned;
}
} // namespace

// A sound keeps which of its effects its params have on from one render to the next, and plans the render from that: a turn
// of an encoder is in the next render's plan
TEST(ParamEditSeam, ATurnThatSwitchesAnEffectOnOrOffIsInTheNextRender) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInClipView();
	auto& sound = *static_cast<SoundInstrument*>(getCurrentInstrumentClip()->output);
	char memory[MODEL_STACK_MAX_SIZE];
	auto bitcrush = [&] {
		copyModelStack(memory, &view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
		auto* stack = reinterpret_cast<ModelStackWithThreeMainThings*>(memory);
		auto* named = stack->getUnpatchedAutoParamFromId(params::UNPATCHED_BITCRUSHING);
		CHECK(named->autoParam != nullptr);
		return named;
	};
	auto crushes = [&] {
		std::array<StereoSample, 128> out{};
		std::array<int32_t, 128> reverb{};
		char renderMemory[MODEL_STACK_MAX_SIZE];
		copyModelStack(renderMemory, &view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
		sound.skippingRendering = false;
		sound.render(reinterpret_cast<ModelStackWithThreeMainThings*>(renderMemory), out, reverb.data(), 0);
		return sound.effectsLastTime.has(EffectStage::DISTORTION);
	};
	CHECK_FALSE(crushes());
	CHECK_FALSE(crushes()); // from what it kept
	view.modEncoderActionForParam(bitcrush(), 20);
	CHECK_TRUE(crushes());
	CHECK_TRUE(crushes());
	view.modEncoderActionForParam(bitcrush(), -20);
	CHECK_FALSE(crushes());
}

// The song's synth has the filter frequency (lpfFrequency) on its upper gold knob in knob mode 1 (its modKnobs: the
// second pair is lpfResonance, lpfFrequency). A seam turn of 3 on the filter frequency moves it 3 knob positions, and
// to the very value a turn of 3 on the upper gold knob, from the same start, gives it.
TEST(ParamEditSeam, ASeamTurnMovesTheParameterAsAGoldKnobTurnDoes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	for (bool const linked : {false, true}) { // Track Link: the clip's own value, or the track's
		openTheCardsSongInClipView();
		getCurrentClip()->output->setTrackLink(linked);
		*view.activeModControllableModelStack.modControllable->getModKnobMode() = 1;
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* frequency = patchedParam(memory, params::LOCAL_LPF_FREQ);
		int32_t const start = frequency->autoParam->getCurrentValue();
		int32_t const startKnobPos = knobPosOf(frequency);
		CHECK(startKnobPos <= 64 - 3);
		actionLogger.deleteAllLogs();

		view.modEncoderActionForParam(frequency, 3);
		int32_t const bySeam = frequency->autoParam->getCurrentValue();
		LONGS_EQUAL(startKnobPos + 3, knobPosOf(frequency));

		actionLogger.undo();
		LONGS_EQUAL(start, frequency->autoParam->getCurrentValue());
		view.modEncoderAction(1, 3);
		LONGS_EQUAL(bySeam, frequency->autoParam->getCurrentValue());
	}
}

// A gold knob turned to a parameter's center blinks its indicator and holds the knob there, so leaving the center
// takes an extra edge (View::potentiallyMakeItHarderToTurnKnob()). A seam turn is no gold knob's: turning pan, on
// neither gold knob in knob mode 1, from one knob position left to its center leaves both knobs free: 4 edges on
// either are 4, and neither indicator blinks.
TEST(ParamEditSeam, ASeamTurnToTheCenterLeavesTheGoldKnobsFree) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	namespace encoders = deluge::hid::encoders;
	openTheCardsSongInClipView();
	*view.activeModControllableModelStack.modControllable->getModKnobMode() = 1;
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* pan = patchedParam(memory, params::LOCAL_PAN);
	pan->autoParam->setCurrentValueBasicForSetup(pan->paramCollection->knobPosToParamValue(-1, pan));
	LONGS_EQUAL(-1, knobPosOf(pan));
	for (int knob = 0; knob < 2; knob++) {
		encoders::modEncoderAt(knob).clearCenterHold();
		encoders::modEncoderAt(knob).take();
	}

	view.modEncoderActionForParam(pan, 1);
	LONGS_EQUAL(0, knobPosOf(pan));

	for (int knob = 0; knob < 2; knob++) {
		CHECK_FALSE(indicator_leds::isKnobIndicatorBlinking(knob));
		encoders::modEncoderAt(knob).apply_edges(4);
		LONGS_EQUAL(4, encoders::modEncoderAt(knob).take());
	}
}

// Holding a step and turning a gold knob for a local (per-voice) parameter locks it on the held note instead of
// changing the sound's own value (NoteLockEditor, View::modEncoderAction_existentParam()). A seam turn does the same:
// with the pad of a note of the synth clip held, a seam turn of 3 on the filter frequency gives the held note a lock 3
// knob positions above the frequency, and leaves the frequency itself where it was. The pad is let go after, which
// commits the lock as one undoable change.
TEST(ParamEditSeam, ASeamTurnWithAStepHeldLocksTheParameterOnThatStep) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInClipView();
	InstrumentClip* clip = getCurrentInstrumentClip();
	int padX = -1;
	int padY = -1;
	for (int y = 0; y < kDisplayHeight && padY < 0; y++) {
		NoteRow* row = clip->getNoteRowOnScreen(y, currentSong);
		for (int x = 0; row != nullptr && x < kDisplayWidth && padY < 0; x++) {
			int32_t const pos = instrumentClipView.getPosFromSquare(x);
			for (int i = 0; i < row->notes.getNumElements(); i++) {
				if (row->notes.getElement(i)->pos == pos) {
					padX = x;
					padY = y;
				}
			}
		}
	}
	CHECK(padY >= 0);
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* frequency = patchedParam(memory, params::LOCAL_LPF_FREQ);
	int32_t const start = frequency->autoParam->getCurrentValue();
	int32_t const startKnobPos = knobPosOf(frequency);
	CHECK(startKnobPos <= 64 - 3);

	instrumentClipView.padAction(padX, padY, 64);
	view.modEncoderActionForParam(frequency, 3);
	int32_t locked = 0;
	HeldNoteLock const held = instrumentClipView.noteLocks.getHeldValue(frequency, &locked);
	instrumentClipView.padAction(padX, padY, 0);

	CHECK(held == HeldNoteLock::LOCK);
	LONGS_EQUAL(startKnobPos + 3, frequency->paramCollection->paramValueToKnobPos(locked, frequency));
	LONGS_EQUAL(start, frequency->autoParam->getCurrentValue());
}

// While arrangement recording, a gold-knob turn records into a take of the clip, not into the session clip:
// View::getModelStackWithParam() calls Clip::possiblyCloneForArrangementRecording(), which clones the clip into the
// arrangement, and the view's controls follow the take. A seam turn does the same: one take of the synth clip, the
// view on it, the take's filter frequency 3 knob positions up and the session clip's left as it was.
TEST(ParamEditSeam, ASeamTurnWhileArrangementRecordingTurnsATakeOfTheClipAsAGoldKnobTurnDoes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	ArrangementTurn const byGoldKnob =
	    turnWhileArrangementRecording([](ModelStackWithAutoParam*) { view.modEncoderAction(1, 3); });
	LONGS_EQUAL(1, byGoldKnob.takesMade);
	CHECK(byGoldKnob.takeIsOfTheClip);
	CHECK(byGoldKnob.viewIsOnTheTake);
	LONGS_EQUAL(3, byGoldKnob.takeKnobPosMoved);
	LONGS_EQUAL(0, byGoldKnob.clipKnobPosMoved);

	ArrangementTurn const bySeam = turnWhileArrangementRecording(
	    [](ModelStackWithAutoParam* frequency) { view.modEncoderActionForParam(frequency, 3); });
	LONGS_EQUAL(1, bySeam.takesMade);
	CHECK(bySeam.takeIsOfTheClip);
	CHECK(bySeam.viewIsOnTheTake);
	LONGS_EQUAL(3, bySeam.takeKnobPosMoved);
	LONGS_EQUAL(0, bySeam.clipKnobPosMoved);
}

// Playing with record on, a gold-knob turn records automation on its parameter
// (AutoParam::setCurrentValueInResponseToUserInput()). So does a seam turn: the filter frequency, unautomated before,
// is automated after a seam turn of 3, as it is after a gold-knob turn of 3.
TEST(ParamEditSeam, ASeamTurnWhilePlayingWithRecordOnRecordsAutomation) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	for (bool const seam : {false, true}) {
		openTheCardsSongInClipView();
		*view.activeModControllableModelStack.modControllable->getModKnobMode() = 1;
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* frequency = patchedParam(memory, params::LOCAL_LPF_FREQ);
		CHECK_FALSE(frequency->autoParam->isAutomated());
		CHECK(knobPosOf(frequency) <= 64 - 3);
		bool automated = false;
		{
			Recording recording(RecordingMode::NORMAL);
			if (seam) {
				view.modEncoderActionForParam(frequency, 3);
			}
			else {
				view.modEncoderAction(1, 3);
			}
			automated = frequency->autoParam->isAutomated();
		}
		CHECK_TEXT(automated, seam ? "by the seam" : "by the gold knob");
	}
}

namespace {
// A patch cable the card's synth clip doesn't have: LFO 1 to pan.
int32_t missingCable() {
	ParamDescriptor pan;
	pan.setToHaveParamOnly(params::LOCAL_PAN);
	return PatchCableSet::getParamId(pan, PatchSource::LFO_GLOBAL_1);
}

constexpr int32_t kNoCable = -1000;

// The knob position of the missing cable's strength in clip (a cable's is -64 at no modulation), or kNoCable while the
// clip doesn't have it.
int32_t cableKnobPos(Clip* clip) {
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithThreeMainThings* three = setupModelStackWithThreeMainThingsButNoNoteRow(
	    memory, currentSong, clip->output->toModControllable(), clip, &clip->paramManager);
	ModelStackWithAutoParam* cable = three->getPatchCableAutoParamFromId(missingCable(), false);
	return cable->autoParam != nullptr ? knobPosOf(cable) : kNoCable;
}

// A second session clip of the synth, a copy of clip, after the others.
Clip* addClipOfTheSameSynth(Clip* clip) {
	CHECK(currentSong->sessionClips.ensureEnoughSpaceAllocated(1));
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithTimelineCounter* stack = setupModelStackWithSong(memory, currentSong)->addTimelineCounter(clip);
	CHECK(clip->clone(stack) == Error::NONE);
	auto* copy = static_cast<Clip*>(stack->getTimelineCounter());
	currentSong->sessionClips.insertClipAtIndex(copy, currentSong->sessionClips.getNumElements());
	return copy;
}

// The missing cable's knob position in the clip turned and in the other clip of the same synth.
struct CableInBothClips {
	int32_t turned;
	int32_t other;
};

// What turning the missing cable by 3 does: right after, after an undo, after a redo, and in the song saved after the
// turn and loaded again.
struct CableTurn {
	CableInBothClips after;
	CableInBothClips undone;
	CableInBothClips redone;
	CableInBothClips loaded;
};

void expectCable(int32_t turned, int32_t other, CableInBothClips const& cable, char const* when) {
	LONGS_EQUAL_TEXT(turned, cable.turned, when);
	LONGS_EQUAL_TEXT(other, cable.other, when);
}

enum class TurnedBy { GOLD_KNOB, SEAM };

// Turns the missing cable by 3 in the freshly loaded song's synth clip: with the upper gold knob, assigned to it, or
// with the seam, on a stack the host looked up without creating the cable.
void turnMissingCable(TurnedBy by) {
	if (by == TurnedBy::GOLD_KNOB) {
		auto* sound = static_cast<Sound*>(
		    static_cast<ModControllableAudio*>(view.activeModControllableModelStack.modControllable));
		*sound->getModKnobMode() = 1;
		sound->modKnobs[1][1].paramDescriptor.setToHaveParamAndSource(params::LOCAL_PAN, PatchSource::LFO_GLOBAL_1);
		view.modEncoderAction(1, 3);
		return;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	copyModelStack(memory, &view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
	auto* cable = reinterpret_cast<ModelStackWithThreeMainThings*>(memory)->getPatchCableAutoParamFromId(
	    missingCable(), false);
	CHECK(cable->autoParam == nullptr);
	view.modEncoderActionForParam(cable, 3);
}

// With Track Link on.
CableTurn missingCableTurnedBy(TurnedBy by) {
	openTheCardsSongInClipView();
	Clip* clip = getCurrentInstrumentClip();
	Clip* other = addClipOfTheSameSynth(clip);
	int32_t const clipIndex = currentSong->sessionClips.getIndexForClip(clip);
	int32_t const otherIndex = currentSong->sessionClips.getIndexForClip(other);
	clip->output->setTrackLink(true);
	actionLogger.deleteAllLogs();
	auto read = [&] { return CableInBothClips{cableKnobPos(clip), cableKnobPos(other)}; };
	expectCable(kNoCable, kNoCable, read(), "before");

	CableTurn turn{};
	turnMissingCable(by);
	turn.after = read();

	char const* path = "SONGS/CABLE.XML";
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n",
	                                            "\n</song>\n")
	      == Error::NONE);

	actionLogger.undo();
	turn.undone = read();
	actionLogger.redo();
	turn.redone = read();

	currentSong->setSongFullPath(path);
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
	turn.loaded = {cableKnobPos(currentSong->sessionClips.getClipAtIndex(clipIndex)),
	               cableKnobPos(currentSong->sessionClips.getClipAtIndex(otherIndex))};
	return turn;
}
} // namespace

// With Track Link on, a gold knob turned to a patch cable the clip lacks creates it in every clip of the synth, as one
// undoable change (Output::linkedEditCreatesRoute()). A seam turn does the same: from no cable, 3 up is knob position
// -61 (a cable's -64 is no modulation) in both clips, an undo takes the cable from both, and the saved song has it.
TEST(ParamEditSeam, ASeamTurnWithTrackLinkCreatesAMissingCableInEveryClipAsAGoldKnobTurnDoes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	for (TurnedBy const by : {TurnedBy::GOLD_KNOB, TurnedBy::SEAM}) {
		CableTurn const turn = missingCableTurnedBy(by);
		bool const seam = by == TurnedBy::SEAM;
		expectCable(-61, -61, turn.after, seam ? "seam: after" : "gold knob: after");
		expectCable(kNoCable, kNoCable, turn.undone, seam ? "seam: undone" : "gold knob: undone");
		expectCable(-61, -61, turn.redone, seam ? "seam: redone" : "gold knob: redone");
		expectCable(-61, -61, turn.loaded, seam ? "seam: loaded" : "gold knob: loaded");
	}
}

namespace {
// The missing cable's knob position in the take a turn while arrangement recording made of the synth clip, in the
// session clip itself and in the other session clip of the synth, read before recording ends.
struct CableInATake {
	int32_t takesMade;
	int32_t take;
	int32_t clip;
	int32_t other;
};

// With Track Link on, turns the missing cable by 3 while arrangement recording, and reads what it did.
CableInATake missingCableTurnedWhileArrangementRecordingBy(TurnedBy by) {
	openTheCardsSongInClipView();
	Clip* clip = getCurrentInstrumentClip();
	Clip* other = addClipOfTheSameSynth(clip);
	clip->output->setTrackLink(true);
	int32_t const takesBefore = currentSong->arrangementOnlyClips.getNumElements();

	Recording recording(RecordingMode::ARRANGEMENT);
	turnMissingCable(by);

	CableInATake turned{currentSong->arrangementOnlyClips.getNumElements() - takesBefore, kNoCable, kNoCable, kNoCable};
	for (int32_t i = 0; i < currentSong->arrangementOnlyClips.getNumElements(); i++) {
		Clip* take = currentSong->arrangementOnlyClips.getClipAtIndex(i);
		if (take->beingRecordedFromClip == clip) {
			turned.take = cableKnobPos(take);
		}
	}
	turned.clip = cableKnobPos(clip);
	turned.other = cableKnobPos(other);
	return turned;
}
} // namespace

// While arrangement recording with Track Link on, a gold knob turned to a patch cable the clip lacks creates it in the
// take of the clip alone: the take records automation, and an edit that records automation isn't linked
// (ParamCollection::getLinkedOutput() is null, so Output::linkedEditCreatesRoute() is false). A seam turn does the
// same: one take, the cable 3 up from none (-61) in it, and neither session clip of the synth given the cable. (A
// characterization test: passes on the seam as fixed for pr6zmkyu, whose take lookup creates the cable.)
TEST(ParamEditSeam, ASeamTurnWithTrackLinkWhileArrangementRecordingCreatesAMissingCableAsAGoldKnobTurnDoes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	CableInATake const byGoldKnob = missingCableTurnedWhileArrangementRecordingBy(TurnedBy::GOLD_KNOB);
	CHECK(byGoldKnob.takesMade >= 1);
	LONGS_EQUAL_TEXT(-61, byGoldKnob.take, "gold knob: take");
	LONGS_EQUAL_TEXT(kNoCable, byGoldKnob.clip, "gold knob: clip");
	LONGS_EQUAL_TEXT(kNoCable, byGoldKnob.other, "gold knob: other clip");
	LONGS_EQUAL_TEXT(1, byGoldKnob.takesMade, "gold knob: takes made");
	CableInATake const bySeam = missingCableTurnedWhileArrangementRecordingBy(TurnedBy::SEAM);
	LONGS_EQUAL_TEXT(byGoldKnob.takesMade, bySeam.takesMade, "seam: takes made");
	LONGS_EQUAL_TEXT(byGoldKnob.take, bySeam.take, "seam: take");
	LONGS_EQUAL_TEXT(byGoldKnob.clip, bySeam.clip, "seam: clip");
	LONGS_EQUAL_TEXT(byGoldKnob.other, bySeam.other, "seam: other clip");
}

// A hosted engine's controls (engine patch 0020) are ordinary unpatched params, so a turn of one does what a turn of
// any unpatched param does. The card's synth is given FM1-8P for these.
namespace {
ModelStackWithAutoParam* hostedControl(char* memory, int32_t control) {
	auto* sound = static_cast<Sound*>(view.activeModControllableModelStack.modControllable);
	if (!sound->hosted_) {
		sound->hosted_.set(hosted::Kind::FM1_8P);
	}
	CHECK_TRUE(sound->hosted_);
	copyModelStack(memory, &view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
	auto* stack = reinterpret_cast<ModelStackWithThreeMainThings*>(memory)->getUnpatchedAutoParamFromId(
	    params::UNPATCHED_HOSTED_1 + control);
	CHECK(stack->autoParam != nullptr);
	return stack;
}
} // namespace

// Playing with record on, a turn of a hosted control records automation, and undo takes it back
TEST(ParamEditSeam, ATurnOfAHostedControlWhileRecordingRecordsAutomationAndUndoTakesItBack) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInClipView();
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* cutoff = hostedControl(memory, 0);
	CHECK_FALSE(cutoff->autoParam->isAutomated());
	LONGS_EQUAL(hosted::Slot::kUnset, cutoff->autoParam->getCurrentValue());
	LONGS_EQUAL(0, knobPosOf(cutoff)); // unset, a knob starts from the middle
	{
		Recording recording(RecordingMode::NORMAL);
		view.modEncoderActionForParam(cutoff, 3);
		CHECK(cutoff->autoParam->isAutomated());
		LONGS_EQUAL(3, knobPosOf(cutoff));
	}
	actionLogger.undo();
	CHECK_FALSE(cutoff->autoParam->isAutomated());
	LONGS_EQUAL(hosted::Slot::kUnset, cutoff->autoParam->getCurrentValue());
}

// With a step held, a turn of a hosted control writes automation over that step and makes no note lock: a lock is
// played by a Deluge voice, which a hosted sound doesn't have. The automation moves every sounding note, since the
// engine's settings are the whole sound's
TEST(ParamEditSeam, ATurnOfAHostedControlWithAStepHeldAutomatesThatStepAndLocksNothing) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInClipView();
	InstrumentClip* clip = getCurrentInstrumentClip();
	int padX = -1;
	int padY = -1;
	for (int y = 0; y < kDisplayHeight && padY < 0; y++) {
		NoteRow* row = clip->getNoteRowOnScreen(y, currentSong);
		for (int x = 0; row != nullptr && x < kDisplayWidth && padY < 0; x++) {
			int32_t const pos = instrumentClipView.getPosFromSquare(x);
			for (int i = 0; i < row->notes.getNumElements(); i++) {
				if (row->notes.getElement(i)->pos == pos) {
					padX = x;
					padY = y;
				}
			}
		}
	}
	CHECK(padY >= 0);
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* cutoff = hostedControl(memory, 0);
	CHECK_FALSE(cutoff->autoParam->isAutomated());

	instrumentClipView.padAction(padX, padY, 64);
	view.modEncoderActionForParam(cutoff, 3);
	int32_t locked = 0;
	HeldNoteLock const held = instrumentClipView.noteLocks.getHeldValue(cutoff, &locked);
	instrumentClipView.padAction(padX, padY, 0);

	CHECK(held == HeldNoteLock::NONE);
	CHECK(cutoff->autoParam->isAutomated());
	int32_t const stepPos = instrumentClipView.getPosFromSquare(padX);
	int32_t const elsewhere = instrumentClipView.getPosFromSquare(padX == 0 ? kDisplayWidth - 1 : 0);
	LONGS_EQUAL(3, cutoff->paramCollection->paramValueToKnobPos(cutoff->autoParam->getValueAtPos(stepPos, cutoff), cutoff));
	LONGS_EQUAL(0,
	            cutoff->paramCollection->paramValueToKnobPos(cutoff->autoParam->getValueAtPos(elsewhere, cutoff), cutoff));
}
