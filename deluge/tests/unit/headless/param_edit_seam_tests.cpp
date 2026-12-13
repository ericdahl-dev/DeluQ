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
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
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
} // namespace

// The song's synth has the filter frequency (lpfFrequency) on its upper gold knob in knob mode 1 (its modKnobs: the
// second pair is lpfResonance, lpfFrequency). A seam turn of 3 on the filter frequency moves it 3 knob positions, and
// to the very value a turn of 3 on the upper gold knob, from the same start, gives it.
TEST(ParamEditSeam, ASeamTurnMovesTheParameterAsAGoldKnobTurnDoes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	openTheCardsSongInClipView();
	*view.activeModControllableModelStack.modControllable->getModKnobMode() = 1;
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* frequency = patchedParam(memory, params::LOCAL_LPF_FREQ);
	int32_t const start = frequency->autoParam->getCurrentValue();
	int32_t const startKnobPos = knobPosOf(frequency);
	CHECK(startKnobPos <= 64 - 3);

	view.modEncoderActionForParam(frequency, 3);
	int32_t const bySeam = frequency->autoParam->getCurrentValue();
	LONGS_EQUAL(startKnobPos + 3, knobPosOf(frequency));

	frequency->autoParam->setCurrentValueBasicForSetup(start);
	view.modEncoderAction(1, 3);
	LONGS_EQUAL(bySeam, frequency->autoParam->getCurrentValue());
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
