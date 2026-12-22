// The Push 2's Mix page sets the tracks' volumes (mix_command.h, Dex 8sy351of): the surface asks for a turn of a
// strip's encoder, and the firmware's task (mix_command_engine.h) turns the volume of the track in that strip as the
// Deluge's volume gold knob turns it. Read back through the gold knob's own binding (knob mode 0, the upper knob), so
// these tests don't name the parameter the code turns. On the instrument tests' song (a synth, a kit, an audio output).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "engine_status.h"
#include "instruments.h"
#include "mix_command.h"
#include "mix_command_engine.h"
#include "gui/views/view.h"
#include "model/action/action_logger.h"
#include "model/model_stack.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param_collection.h"
#include "playback/mode/arrangement.h"
#include "processing/engines/audio_engine.h"

namespace {
// The instrument tests' song, the booted one set aside with what the view's controls were on, and the mix task
// installed.
struct MixWorld {
	Song* const booted;
	TimelineCounter* const controlsOn;
	MixWorld()
	    : booted((bootOnce(), currentSong)),
	      controlsOn(view.activeModControllableModelStack.getTimelineCounterAllowNull()) {
		AudioEngine::audioRoutineLocked = true;
		mix_command::install();
	}
	~MixWorld() {
		mix_command::uninstall();
		currentSong = booted;
		view.setActiveModControllableTimelineCounter(controlsOn);
		AudioEngine::audioRoutineLocked = false;
	}
	MixWorld(MixWorld const&) = delete;
	MixWorld& operator=(MixWorld const&) = delete;
};

engine_status::Status collected() {
	engine_status::Status status{};
	engine_status::collect(status);
	return status;
}

/// The Mix page's strip, in window 0, that shows the first track of this kind (push_mix_page.cpp, Model::column()).
int stripOf(engine_status::Kind kind) {
	engine_status::Status const status = collected();
	for (int g = status.gridScroll; g < status.gridCount; g++) {
		if (status.tracks[status.grid[g]].kind == kind) {
			return g - status.gridScroll;
		}
	}
	FAIL("no such track in the grid");
	return -1;
}

/// The clip's output's volume as its volume gold knob sees it: the clip the current one and the view's controls on it,
/// knob mode 0, the upper knob.
int32_t goldKnobVolume(Clip* clip) {
	currentSong->setCurrentClip(clip);
	view.setActiveModControllableTimelineCounter(clip);
	*view.activeModControllableModelStack.modControllable->getModKnobMode() = 0;
	ModelStackWithAutoParam* stack = view.activeModControllableModelStack.modControllable->getParamFromModEncoder(
	    1, &view.activeModControllableModelStack, false);
	CHECK(stack != nullptr && stack->autoParam != nullptr);
	return stack->paramCollection->paramValueToKnobPos(stack->paramCollection->getValueForControl(stack), stack);
}

void runTheTask() {
	mix_command::poll();
}
} // namespace

TEST_GROUP(MixCommand){};

// Nine steps down on the synth's strip are six knob positions down (two every three steps): its volume, as its volume
// gold knob sees it, is six lower.
TEST(MixCommand, AStripsTurnMovesTheSynthsVolumeAsItsGoldKnobSeesIt) {
	MixWorld mix;
	Instruments world;
	int32_t const start = goldKnobVolume(world.synth_clip);
	CHECK(start > -64 + 6);
	CHECK(mix_command::askTurn(0, stripOf(engine_status::Kind::synth), -9));
	runTheTask();
	CHECK_EQUAL(start - 6, goldKnobVolume(world.synth_clip));
}
