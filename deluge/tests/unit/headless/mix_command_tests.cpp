// The Push 2's Mix page sets the tracks' volumes (mix_command.h, Dex 8sy351of): the surface asks for a turn of a
// strip's encoder with a command (command.h, TurnParam), which the Command path's task (command_path_engine.h) does: it turns the volume of the track in that strip as the
// Deluge's volume gold knob turns it. Read back through the gold knob's own binding (knob mode 0, the upper knob), so
// these tests don't name the parameter the code turns. On the instrument tests' song (a synth, a kit, an audio output).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "command_times.h"
#include "engine_status.h"
#include "hid/display/display.h"
#include "hosted_command_engine.h"
#include "control_curves.h"
#include "fm18p_hosted.h"
#include "drum/drum_hosted.h"
#include "m24/m24_labels.h"
#include "hosted_slot.h"
#include "settings_test_engine.h"
#include "processing/sound/sound_instrument.h"
#include "instruments.h"
#include "mix_command.h"
#include "mix_command_engine.h"
#include "popup_text.h"
#include "serial_ports.h"
#include "song_changes.h"
#include "push_on_link.h"
#include "gui/ui_timer_manager.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "model/action/action_logger.h"
#include "model/global_effectable/global_effectable_for_clip.h"
#include "model/instrument/instrument.h"
#include "model/model_stack.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param_collection.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "model/instrument/kit.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "processing/sound/sound_drum.h"
#include "processing/engines/audio_engine.h"
#include "extern.h"
#include <array>
#include <chrono>
#include <cstdlib>
#include <vector>
#include <cmath>
#include <cstring>
#include <optional>
#include <string_view>
#include <thread>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
}

namespace params = deluge::modulation::params;

namespace {
// The instrument tests' song, the booted one set aside, and the Command path's task installed and run once on the song, as it runs
// all the time on the board.
struct MixWorld {
	Song* const booted;
	std::optional<Instruments> instruments;
	MixWorld() : booted((bootOnce(), currentSong)) {
		AudioEngine::audioRoutineLocked = true;
		instruments.emplace();
		command_path::install();
		command_path::poll();
	}
	~MixWorld() {
		// A turn recorded while the song plays asks the view to show the automation, 25 ms on
		// (View::notifyParamAutomationOccurred()): not after this world's song is gone, when the timer would find the
		// gold knobs still on a sound of it, in whatever test runs next
		uiTimerManager.unsetTimer(TimerName::DISPLAY_AUTOMATION);
		// And the gold knobs let go of what was this song's, as the firmware has them do when a song is deleted
		// (deleteOldSongBeforeLoadingNew(), deluge.cpp)
		if (view.activeModControllableModelStack.song == currentSong) {
			view.activeModControllableModelStack.modControllable = nullptr;
			view.activeModControllableModelStack.setTimelineCounter(nullptr);
			view.activeModControllableModelStack.paramManager = nullptr;
		}
		instruments.reset();
		command_path::uninstall();
		currentSong = booted;
		AudioEngine::audioRoutineLocked = false;
	}
	Instruments& world() { return *instruments; }
	MixWorld(MixWorld const&) = delete;
	MixWorld& operator=(MixWorld const&) = delete;
};

engine_status::Status collected() {
	engine_status::Status status{};
	engine_status::collect(status);
	return status;
}

/// The Session grid's column of the first track of this kind, as the engine's status has it, which the Mix page shows
/// (push_mix_page.cpp, Model::column(): strip i of window w is column gridScroll + w + i).
int columnOf(engine_status::Kind kind) {
	engine_status::Status const status = collected();
	for (int g = 0; g < status.gridCount; g++) {
		if (status.tracks[status.grid[g]].kind == kind) {
			return g;
		}
	}
	FAIL("no such track in the grid");
	return -1;
}

/// The Mix page's strip, in window 0, that shows the first track of this kind.
int stripOf(engine_status::Kind kind) {
	return columnOf(kind) - collected().gridScroll;
}

/// A MIDI track with its clip, at the end of the song's outputs: the Session grid's column 0, the others one right.
void addMidiTrackAtTheEnd(Instruments& world) {
	world.addMidiClip(); // at the start of the outputs
	Output* const midi = currentSong->firstOutput;
	currentSong->firstOutput = midi->next;
	Output** last = &currentSong->firstOutput;
	while (*last != nullptr) {
		last = &(*last)->next;
	}
	*last = midi;
	midi->next = nullptr;
}

/// The clip's output's volume as its volume gold knob sees it: the clip's controls as the view takes them
/// (Clip::getActiveModControllable()), knob mode 0, the upper knob.
int32_t goldKnobVolume(Clip* clip) {
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithTimelineCounter* withClip = setupModelStackWithSong(memory, currentSong)->addTimelineCounter(clip);
	clip->getActiveModControllable(withClip);
	auto* controls = reinterpret_cast<ModelStackWithThreeMainThings*>(withClip);
	CHECK(controls->modControllable != nullptr);
	*controls->modControllable->getModKnobMode() = 0;
	ModelStackWithAutoParam* stack = controls->modControllable->getParamFromModEncoder(1, controls, false);
	CHECK(stack != nullptr && stack->autoParam != nullptr);
	return stack->paramCollection->paramValueToKnobPos(stack->paramCollection->getValueForControl(stack), stack);
}

/// The three tracks' volumes as their gold knobs see them.
struct Volumes {
	int32_t synth;
	int32_t kit;
	int32_t audio;
	bool operator==(Volumes const&) const = default;
};
Volumes volumesOf(Instruments& world) {
	world.kit_clip->affectEntire = true; // the gold knobs on the whole kit, not a drum
	return {goldKnobVolume(world.synth_clip), goldKnobVolume(world.kit_clip), goldKnobVolume(world.audio_clip)};
}

/// The view as the clip view leaves it with a step held in a clip: the gold knobs on that clip's controls
/// (View::activeModControllableModelStack), and the held step's region (modPos, modLength), which a gold knob's turn
/// step-automates (none, with a length of 0). Put back as it was after.
struct StepHeldIn {
	char saved[sizeof(ModelStackWithThreeMainThings)];
	uint32_t const pos = view.modPos;
	uint32_t const length = view.modLength;
	uint32_t const rowLength = view.modRowLength;
	RootUI* const root = getRootUI();
	explicit StepHeldIn(Clip* clip, uint32_t stepLength = 24) {
		// In the song view a kit's clip gives the gold knobs the kit, not the selected drum
		deluge::gui::setRootUILowLevel(&instrumentClipView);
		copyModelStack(saved, &view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithTimelineCounter* withClip = setupModelStackWithSong(memory, currentSong)->addTimelineCounter(clip);
		clip->getActiveModControllable(withClip);
		copyModelStack(&view.activeModControllableModelStack, withClip, sizeof(ModelStackWithThreeMainThings));
		view.modPos = 24;
		view.modLength = stepLength;
		view.modRowLength = clip->loopLength;
	}
	~StepHeldIn() {
		copyModelStack(&view.activeModControllableModelStack, saved, sizeof(ModelStackWithThreeMainThings));
		view.modPos = pos;
		view.modLength = length;
		view.modRowLength = rowLength;
		deluge::gui::setRootUILowLevel(root);
	}
	StepHeldIn(StepHeldIn const&) = delete;
	StepHeldIn& operator=(StepHeldIn const&) = delete;
};

/// Whether the track's volume has automation (the parameter the Mix page turns: mix_command::parameterOf(command_path::Param::volume, )).
bool volumeAutomated(Output* output) {
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* const volume = mix_command::parameterOf(command_path::Param::volume, memory, output);
	CHECK(volume != nullptr);
	return volume->autoParam->isAutomated();
}

/// Until there is nothing left for it to do: a run starts no further command once it has taken 0.2 ms
/// (command_path::kLongestRun), which on a slow machine one does.
void runTheTask() {
	uint32_t const& runs = command_times::times[size_t(command_times::What::run)].count;
	for (uint32_t before = runs + 1; before != runs;) {
		before = runs;
		command_path::poll();
	}
}

/// A command asked for on the song now playing, with nothing pressed before that the firmware hasn't read.
void ask(command_path::Command const& command) {
	auto& commands = command_path::queue();
	CHECK(commands.post(command, commands.song(), serial_ports::picBytesRead()));
}
/// A strip's volume turned, or another of its knobs.
void askTurn(int window, int strip, int steps, command_path::Param param = command_path::Param::volume) {
	ask(command_path::TurnParam{.window = window, .strip = strip, .param = param, .steps = steps});
}
/// A track's pan, as its knob position.
int32_t panOf(Output* output) {
	auto const pan = mix_command::knobPosition(command_path::Param::pan, output);
	CHECK(pan.has_value());
	return *pan;
}
/// The clip's output's pan as its pan gold knob sees it: knob mode 0, the lower knob.
int32_t goldKnobPan(Clip* clip) {
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithTimelineCounter* withClip = setupModelStackWithSong(memory, currentSong)->addTimelineCounter(clip);
	clip->getActiveModControllable(withClip);
	auto* controls = reinterpret_cast<ModelStackWithThreeMainThings*>(withClip);
	*controls->modControllable->getModKnobMode() = 0;
	ModelStackWithAutoParam* stack = controls->modControllable->getParamFromModEncoder(0, controls, false);
	CHECK(stack != nullptr && stack->autoParam != nullptr);
	return stack->paramCollection->paramValueToKnobPos(stack->paramCollection->getValueForControl(stack), stack);
}

/// A kit's or an audio output's render adjustments, as its renderOutput() makes them (protected there).
struct OutputStage : GlobalEffectableForClip {
	using GlobalEffectableForClip::RenderAdjustments;
};

/// Sets an output's volume, the parameter its gold knob turns (mix_command::parameterOf(command_path::Param::volume, )), to a knob position, 0 to
/// 128, through the parameter's own knob mapping (ParamCollection::knobPosToParamValue()).
void setVolumePosition(Output* output, int position) {
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* const volume = mix_command::parameterOf(command_path::Param::volume, memory, output);
	CHECK(volume != nullptr);
	volume->autoParam->setCurrentValueBasicForSetup(volume->paramCollection->knobPosToParamValue(position - 64, volume));
}

/// The gain each output's volume gives as it renders, by its real path: a synth's patched GLOBAL_VOLUME_POST_FX
/// through its patcher (Patcher::combineCablesLinear(), getFinalParameterValueVolume()), a kit's and an audio output's
/// UNPATCHED_VOLUME through GlobalEffectableForClip::RenderAdjustments::volume().
struct Gains {
	double synth, kit, audio;
};
Gains gainsAt(Instruments& world, int position) {
	world.kit_clip->affectEntire = true;
	setVolumePosition(world.synth, position);
	setVolumePosition(world.kit, position);
	setVolumePosition(world.audio, position);
	world.synth->patcher.performInitialPatching(*world.synth, world.synth_clip->paramManager);
	double const synth = world.synth->paramFinalValues[params::GLOBAL_VOLUME_POST_FX - params::FIRST_GLOBAL];
	OutputStage::RenderAdjustments kit(*world.kit, world.kit_clip->paramManager, 0, false);
	OutputStage::RenderAdjustments audio(*world.audio, world.audio_clip->paramManager, 0, false);
	return {synth, double(kit.volume()), double(audio.volume())};
}
} // namespace

TEST_GROUP(MixCommand){};

// Nine steps down on the synth's strip are six knob positions down (two every three steps): its volume, as its volume
// gold knob sees it, is six lower.
TEST(MixCommand, AStripsTurnMovesTheSynthsVolumeAsItsGoldKnobSeesIt) {
	MixWorld mix;
	Instruments& world = mix.world();
	int32_t const start = goldKnobVolume(world.synth_clip);
	CHECK(start > -64 + 6);
	askTurn(0, stripOf(engine_status::Kind::synth), -9);
	runTheTask();
	CHECK_EQUAL(start - 6, goldKnobVolume(world.synth_clip));
}

// A kit's volume and an audio track's are the ones their volume gold knobs turn too: the kit's own, with the knobs on
// the whole kit (affect entire), not a drum's.
TEST(MixCommand, AStripsTurnMovesAKitsVolumeAndAnAudioTracksAsTheirGoldKnobsSeeThem) {
	MixWorld mix;
	Instruments& world = mix.world();
	Volumes const start = volumesOf(world);
	CHECK(start.kit < 64 - 4 && start.audio > -64 + 2);
	CHECK(world.kit_clip->affectEntire);
	askTurn(0, stripOf(engine_status::Kind::kit), 6);
	askTurn(0, stripOf(engine_status::Kind::audio), -3);
	runTheTask();
	CHECK((Volumes{start.synth, start.kit + 4, start.audio - 2} == volumesOf(world)));
}

// Steps short of a knob position wait for the next ones: one step is no turn, a second makes one position (two units
// of four), the one left over waits. Turning back drops only what waits short of a position: one step back is then no
// turn, and the next one position back.
TEST(MixCommand, StepsShortOfAPositionWaitAndTurningBackDropsThem) {
	MixWorld mix;
	Instruments& world = mix.world();
	int const strip = stripOf(engine_status::Kind::synth);
	int32_t const start = goldKnobVolume(world.synth_clip);
	CHECK(start > -64 + 2);
	askTurn(0, strip, -1);
	runTheTask();
	CHECK_EQUAL(start, goldKnobVolume(world.synth_clip));
	askTurn(0, strip, -1);
	runTheTask();
	CHECK_EQUAL(start - 1, goldKnobVolume(world.synth_clip));
	askTurn(0, strip, 1); // back: the unit left over is dropped, and two are short of a position
	runTheTask();
	CHECK_EQUAL(start - 1, goldKnobVolume(world.synth_clip));
	askTurn(0, strip, 1);
	runTheTask();
	CHECK_EQUAL(start, goldKnobVolume(world.synth_clip));
}

// A quick turn and a nudge back, both before the firmware takes them, are the net of the two: 30 steps up and one back
// are 29, nineteen positions (58 units, one left over). Whole positions waiting are never dropped.
TEST(MixCommand, AQuickTurnAndANudgeBackAreTheirNet) {
	MixWorld mix;
	Instruments& world = mix.world();
	int const strip = stripOf(engine_status::Kind::kit);
	Volumes const start = volumesOf(world);
	CHECK(start.kit <= 64 - 19);
	askTurn(0, strip, 30);
	askTurn(0, strip, -1);
	runTheTask();
	CHECK((Volumes{start.synth, start.kit + 19, start.audio} == volumesOf(world)));
}

// A turn is undone as a gold knob's is: the volume goes back to where it was. (Reverted as the undo button reverts, without
// its redraw of the booted song's view.)
TEST(MixCommand, UndoPutsTheVolumeBack) {
	MixWorld mix;
	Instruments& world = mix.world();
	actionLogger.deleteAllLogs();
	int32_t const start = goldKnobVolume(world.synth_clip);
	askTurn(0, stripOf(engine_status::Kind::synth), -15);
	runTheTask();
	CHECK_EQUAL(start - 10, goldKnobVolume(world.synth_clip));
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL(start, goldKnobVolume(world.synth_clip));
}

// MIDI and CV tracks have no volume: their strips turn nothing, theirs or another's.
TEST(MixCommand, AMidiOrCvTracksStripTurnsNothing) {
	MixWorld mix;
	Instruments& world = mix.world();
	world.addMidiClip();
	world.addCvClip();
	Volumes const start = volumesOf(world);
	askTurn(0, stripOf(engine_status::Kind::midi), 30);
	askTurn(0, stripOf(engine_status::Kind::cv), -30);
	runTheTask();
	CHECK(start == volumesOf(world));
}

// A strip the page leaves empty, past the grid's last track, turns nothing; nor does a strip past 8, or a window other than
// 0 and 8, of which there are none.
TEST(MixCommand, AnEmptyStripTurnsNothing) {
	MixWorld mix;
	Instruments& world = mix.world();
	Volumes const start = volumesOf(world);
	CHECK_EQUAL(3, collected().gridCount);
	for (int strip = 3; strip < mix_command::kStrips; strip++) {
		askTurn(0, strip, 30);
	}
	askTurn(mix_command::kStrips, 0, 30);
	askTurn(0, mix_command::kStrips, 30);
	askTurn(0, -1, 30);
	askTurn(4, 0, 30);
	runTheTask();
	CHECK(start == volumesOf(world));
}

// With the Push's window at 8, strip i is the grid's column 8 + i: there the synth's strip turns the synth, though
// the window 0 strip of the same number is a MIDI track's.
TEST(MixCommand, WithTheWindowAt8AStripIsTheTrack8ColumnsOn) {
	MixWorld mix;
	Instruments& world = mix.world();
	for (int i = 0; i < 8; i++) {
		addMidiTrackAtTheEnd(world); // columns 0 to 7; the synth, kit and audio 8 to 10
	}
	int const strip = columnOf(engine_status::Kind::synth) - mix_command::kStrips;
	CHECK(strip >= 0 && strip < 3);
	Volumes const start = volumesOf(world);
	askTurn(mix_command::kStrips, strip, -6);
	runTheTask();
	CHECK((Volumes{start.synth - 4, start.kit, start.audio} == volumesOf(world)));
}

// Scrolled right on the Deluge (gridScroll), strip i is the grid's column gridScroll + i: with the grid's last column
// at the left edge, strip 0 turns its track.
TEST(MixCommand, ScrolledOnTheDelugeAStripIsTheTrackThatManyColumnsOn) {
	MixWorld mix;
	Instruments& world = mix.world();
	engine_status::Status const status = collected();
	int const last = status.gridCount - 1;
	engine_status::Kind const kind = status.tracks[status.grid[last]].kind;
	currentSong->songGridScrollX = last;
	Volumes const start = volumesOf(world);
	askTurn(0, 0, -6);
	runTheTask();
	currentSong->songGridScrollX = 0;
	Volumes expected = start;
	(kind == engine_status::Kind::synth ? expected.synth : kind == engine_status::Kind::kit ? expected.kit : expected.audio) -= 4;
	CHECK((expected == volumesOf(world)));
	CHECK(kind != engine_status::Kind::none);
}

// In Arranger the strips are the same grid's columns (engine_status: the page shows them so): the synth's strip turns
// the synth.
TEST(MixCommand, InArrangerAStripIsTheSameGridsTrack) {
	MixWorld mix;
	Instruments& world = mix.world();
	Volumes const start = volumesOf(world);
	PlaybackMode* const mode = currentPlaybackMode;
	currentPlaybackMode = &arrangement;
	CHECK_TRUE(collected().arranger);
	askTurn(0, stripOf(engine_status::Kind::synth), -3);
	runTheTask();
	currentPlaybackMode = mode;
	CHECK((Volumes{start.synth - 2, start.kit, start.audio} == volumesOf(world)));
}

// A step held in the synth's clip (the clip view's held step, which a gold knob's turn step-automates) is the synth's,
// not the kit's: the kit's strip turns the kit's volume as a plain value, with no automation in either clip, and the
// held step is still held after.
TEST(MixCommand, AStepHeldInAnotherTracksClipLeavesTheTurnAPlainValue) {
	MixWorld mix;
	Instruments& world = mix.world();
	Volumes const start = volumesOf(world);
	CHECK(start.kit < 64 - 4);
	{
		StepHeldIn held(world.synth_clip);
		askTurn(0, stripOf(engine_status::Kind::kit), 6);
		runTheTask();
		CHECK_EQUAL(24u, view.modLength);
	}
	CHECK((Volumes{start.synth, start.kit + 4, start.audio} == volumesOf(world)));
	CHECK_FALSE(volumeAutomated(world.kit_clip->output));
	CHECK_FALSE(volumeAutomated(world.synth_clip->output));
}

// A step held in the turned track's own clip takes the turn, as that clip's gold knob would: the synth's strip
// step-automates the synth's volume over the held step.
TEST(MixCommand, AStepHeldInTheTurnedTracksOwnClipIsStepAutomated) {
	MixWorld mix;
	Instruments& world = mix.world();
	CHECK_FALSE(volumeAutomated(world.synth_clip->output));
	{
		StepHeldIn held(world.synth_clip);
		askTurn(0, stripOf(engine_status::Kind::synth), -9);
		runTheTask();
	}
	CHECK_TRUE(volumeAutomated(world.synth_clip->output));
}

// A turn marks the turned track edited (Instrument::editedByUser, as a gold knob's turn marks its own), not the one
// the view's gold knobs are on.
TEST(MixCommand, ATurnMarksTheTurnedTrackEditedNotTheViewsOwn) {
	MixWorld mix;
	Instruments& world = mix.world();
	auto* const kit = static_cast<Instrument*>(world.kit_clip->output);
	auto* const synth = static_cast<Instrument*>(world.synth_clip->output);
	kit->editedByUser = false;
	synth->editedByUser = false;
	{
		StepHeldIn knobsOnTheSynth(world.synth_clip, 0);
		askTurn(0, stripOf(engine_status::Kind::kit), 6);
		runTheTask();
	}
	CHECK_TRUE(kit->editedByUser);
	CHECK_FALSE(synth->editedByUser);
}

// Turns waiting while the task can't run (the card busy, as while a song loads) are the song's they were asked on:
// when the song has changed by the time the task runs, they are dropped, not turned on the new song. Turns asked on
// the new song turn it.
TEST(MixCommand, TurnsWaitingWhenTheSongChangesAreDropped) {
	MixWorld mix;
	Instruments& first = mix.world();
	int const strip = stripOf(engine_status::Kind::synth);
	int32_t const firstStart = goldKnobVolume(first.synth_clip);
	askTurn(0, strip, -9);
	sdRoutineLock = true;
	runTheTask(); // can't run: the turn waits
	sdRoutineLock = false;
	CHECK_EQUAL(firstStart, goldKnobVolume(first.synth_clip));
	Instruments next; // loaded while the first is still there, as the firmware loads a song, and now the current one
	int32_t const nextStart = goldKnobVolume(next.synth_clip);
	CHECK(nextStart > -64 + 6);
	runTheTask();
	CHECK_EQUAL(nextStart, goldKnobVolume(next.synth_clip));
	askTurn(0, strip, -9);
	runTheTask();
	CHECK_EQUAL(nextStart - 6, goldKnobVolume(next.synth_clip));
}

// A turn that waits behind the card while a track is added (a take, Browse): every strip is one track on by the time it
// runs, and it turns nothing, not the neighbor of the track the player saw. The next turn, on the strips as they are
// said then, lands.
TEST(MixCommand, ATurnWaitingWhileATrackIsAddedTurnsNoNeighbor) {
	MixWorld mix;
	Instruments& world = mix.world();
	engine_status::Status const saw = collected();
	int const strip = stripOf(engine_status::Kind::synth);
	command_path::Seen const seen{.columns = saw.gridCount, .track = saw.grid[saw.gridScroll + strip]};
	Volumes const start = volumesOf(world);
	ask(command_path::TurnParam{
	    .window = 0, .strip = strip, .param = command_path::Param::volume, .steps = -9, .seen = seen});
	sdRoutineLock = true;
	runTheTask(); // can't run: the turn waits
	sdRoutineLock = false;
	addMidiTrackAtTheEnd(world); // column 0: the others one right
	runTheTask();
	CHECK(start == volumesOf(world));
	engine_status::Status const now = collected();
	int const moved = stripOf(engine_status::Kind::synth);
	CHECK_EQUAL(strip + 1, moved);
	ask(command_path::TurnParam{.window = 0,
	                            .strip = moved,
	                            .param = command_path::Param::volume,
	                            .steps = -9,
	                            .seen = {.columns = now.gridCount, .track = now.grid[now.gridScroll + moved]}});
	runTheTask();
	CHECK((Volumes{start.synth - 6, start.kit, start.audio} == volumesOf(world)));
}

// As many columns and another track in the strip (one deleted, one added): the turn says which of the song's outputs
// the strip showed, and turns nothing there.
TEST(MixCommand, ATurnForAStripThatShowsAnotherTrackTurnsNothing) {
	MixWorld mix;
	Instruments& world = mix.world();
	engine_status::Status const saw = collected();
	int const strip = stripOf(engine_status::Kind::synth);
	int const kit = stripOf(engine_status::Kind::kit);
	Volumes const start = volumesOf(world);
	ask(command_path::TurnParam{.window = 0,
	                            .strip = strip,
	                            .param = command_path::Param::volume,
	                            .steps = -9,
	                            .seen = {.columns = saw.gridCount, .track = saw.grid[saw.gridScroll + kit]}});
	runTheTask();
	CHECK(start == volumesOf(world));
}

// Select likewise: with a track added while it waits, the strip's new track isn't made the one worked on.
TEST(MixCommand, ASelectWaitingWhileATrackIsAddedSelectsNoNeighbor) {
	MixWorld mix;
	Instruments& world = mix.world();
	engine_status::Status const saw = collected();
	Clip* const current = currentSong->getCurrentClip();
	int strip = 0;
	while (strip < saw.gridCount && saw.grid[saw.gridScroll + strip] == saw.currentTrack) {
		strip++; // a strip of a track that isn't the selected one
	}
	CHECK(strip < saw.gridCount);
	command_path::Seen const seen{.columns = saw.gridCount, .track = saw.grid[saw.gridScroll + strip]};
	addMidiTrackAtTheEnd(world);
	ask(command_path::SelectTrack{.window = 0, .strip = strip, .seen = seen}); // as it was pressed: the track before now
	runTheTask();
	POINTERS_EQUAL(current, currentSong->getCurrentClip());
}

// One take of the task turns at most a knob's whole range (128 positions), whatever the steps waiting: the rest are
// dropped, not kept for the next take, and no count of steps overflows.
TEST(MixCommand, ATakeTurnsAtMostAKnobsWholeRange) {
	mix_command::Carry carry;
	CHECK_EQUAL(128, carry.positions(1000));
	CHECK_EQUAL(0, carry.positions(1)); // nothing of the 1000 kept: one step is short of a position
	CHECK_EQUAL(-128, carry.positions(-1'000'000'000));
	CHECK_EQUAL(-128, carry.positions(INT32_MIN));
	CHECK_EQUAL(128, carry.positions(INT32_MAX));
}

// The engine's status reports each track's volume as the knob position its gold knob shows, 0 (the bottom) to 128,
// after a turn too, so the page shows the firmware's own value; MIDI and CV tracks have none.
TEST(MixCommand, TheStatusReportsEachTracksVolume) {
	MixWorld mix;
	Instruments& world = mix.world();
	world.addMidiClip();
	world.addCvClip();
	askTurn(0, stripOf(engine_status::Kind::synth), -9);
	runTheTask();
	Volumes const volumes = volumesOf(world);
	engine_status::Status const status = collected();
	int checked = 0;
	for (int i = 0; i < status.trackCount; i++) {
		engine_status::Track const& track = status.tracks[i];
		switch (track.kind) {
		case engine_status::Kind::synth: CHECK_EQUAL(volumes.synth + 64, track.volume); break;
		case engine_status::Kind::kit: CHECK_EQUAL(volumes.kit + 64, track.volume); break;
		case engine_status::Kind::audio: CHECK_EQUAL(volumes.audio + 64, track.volume); break;
		default: CHECK_FALSE(track.hasVolume); checked--; break;
		}
		if (track.kind == engine_status::Kind::synth || track.kind == engine_status::Kind::kit
		    || track.kind == engine_status::Kind::audio) {
			CHECK_TRUE(track.hasVolume);
		}
		checked++;
	}
	CHECK_EQUAL(3, checked);
	CHECK_EQUAL(5, status.trackCount);
}

// The value a turn sets is published at once, for the Mix page to redraw at its next frame
// (docs/ux/push-mix-page.md section 8), not at engine_status's next publish, up to 1 s on.
TEST(MixCommand, ATurnsValueIsPublishedAtOnce) {
	MixWorld mix;
	Instruments& world = mix.world();
	CHECK_TRUE(engine_status::install()); // publishes once, now; its task doesn't run here
	// At once, but no sooner after the last time than this, and the first run above published if it found the master changed
	std::this_thread::sleep_for(std::chrono::duration<double>(command_path::kPublishEvery));
	askTurn(0, stripOf(engine_status::Kind::synth), -9);
	runTheTask();
	int32_t const volume = goldKnobVolume(world.synth_clip) + 64;
	engine_status::Status status{};
	bool const read = engine_status::read(status);
	engine_status::uninstall();
	CHECK_TRUE(read);
	bool found = false;
	for (int i = 0; i < status.trackCount; i++) {
		if (status.tracks[i].kind == engine_status::Kind::synth) {
			CHECK_EQUAL(volume, status.tracks[i].volume);
			found = true;
		}
	}
	CHECK_TRUE(found);
}

// The number the Deluge's volume popup shows for a knob position, 0 to 50: engine_status::volumeForDisplay() gives the
// firmware's own (View::calculateKnobPosForDisplay()) at every position, the halves rounded away from zero.
TEST(MixCommand, TheVolumesDisplayNumberIsTheDelugesPopups) {
	bootOnce();
	for (int32_t volume = 0; volume <= 128; volume++) {
		CHECK_EQUAL(view.calculateKnobPosForDisplay(params::Kind::UNPATCHED_GLOBAL, params::UNPATCHED_VOLUME, volume),
		            engine_status::volumeForDisplay(volume));
	}
	CHECK_EQUAL(0, engine_status::volumeForDisplay(0));
	CHECK_EQUAL(25, engine_status::volumeForDisplay(64));
	CHECK_EQUAL(50, engine_status::volumeForDisplay(128));
}

// A turn from the Mix page raises no popup (docs/ux/push-mix-page.md section 12: the Deluge's value popup would cover
// the meters at every turn; the strip shows the value): none opens, none waits on the popup's rate limit, and a popup
// already up stays as it is (engine patch 0010).
TEST(MixCommand, ATurnRaisesNoPopupAndLeavesOneUpAsItIs) {
	MixWorld mix;
	Instruments& world = mix.world();
	display->cancelPopup();
	uiTimerManager.unsetTimer(TimerName::MOD_ENCODER_POPUP_FLUSH);
	askTurn(0, stripOf(engine_status::Kind::synth), -9);
	runTheTask();
	CHECK_FALSE(display->hasPopup());
	CHECK_FALSE(uiTimerManager.isTimerSet(TimerName::MOD_ENCODER_POPUP_FLUSH));
	CHECK(popup_text::Kind::none == popup_text::slot().read().kind);
	display->displayPopup("Clip cleared");
	askTurn(0, stripOf(engine_status::Kind::kit), 9);
	runTheTask();
	popup_text::State const shown = popup_text::slot().read();
	CHECK(popup_text::Kind::popup == shown.kind);
	STRCMP_EQUAL("Clip cleared", shown.text.data());
	display->cancelPopup();
}

// The whole way from the Push 2: Mix (CC 112) shows the page, and 9 steps left (value 128 - 9) on the synth's strip's
// track encoder (CC 71 + strip) are its volume six positions down, through the surface link and the firmware's task.
TEST(MixCommand, FromThePushMixThenATrackEncoderTurnsThatStripsVolume) {
	MixWorld mix;
	Instruments& world = mix.world();
	PushOnLink link;
	int32_t const start = goldKnobVolume(world.synth_clip);
	link.fromPush({0xB0, 112, 127});
	link.fromPush({0xB0, 112, 0});
	link.fromPush({0xB0, uint8_t(71 + stripOf(engine_status::Kind::synth)), 128 - 9});
	link.pump();
	runTheTask();
	CHECK_EQUAL(start - 6, goldKnobVolume(world.synth_clip));
}

// The Mix page's fader mark (docs/ux/push-mix-page.md, section 13) rests on one claim: a synth's, a kit's and an audio
// output's volume knob all give a gain that goes as the knob position squared, so 40 x log10(position / 102) dB
// against position 102. Checked through each one's real render path, against the design's table (within 0.05 dB,
// its rounding).
TEST(MixCommand, EveryVolumeKnobsGainGoesAsThePositionSquared) {
	MixWorld mix;
	Instruments& world = mix.world();
	Gains const at102 = gainsAt(world, 102);
	CHECK(at102.synth > 0 && at102.kit > 0 && at102.audio > 0);
	struct Point {
		int position;
		double db;
	};
	for (Point const point : {Point{7, -46.5}, Point{32, -20.1}, Point{64, -8.1}, Point{102, 0}, Point{128, 3.9}}) {
		Gains const g = gainsAt(world, point.position);
		std::string const where = "position " + std::to_string(point.position);
		DOUBLES_EQUAL_TEXT(point.db, 20 * std::log10(g.synth / at102.synth), 0.05, ("synth, " + where).c_str());
		DOUBLES_EQUAL_TEXT(point.db, 20 * std::log10(g.kit / at102.kit), 0.05, ("kit, " + where).c_str());
		DOUBLES_EQUAL_TEXT(point.db, 20 * std::log10(g.audio / at102.audio), 0.05, ("audio, " + where).c_str());
	}
}

// With PAN chosen, a strip's encoder turns the pan its track's pan gold knob turns: a synth's, a kit's own and an audio
// track's, and no volume. From the center 9 steps are 6 positions.
TEST(MixCommand, APanTurnMovesThePanItsGoldKnobMoves) {
	MixWorld mix;
	Instruments& world = mix.world();
	Volumes const volumes = volumesOf(world);
	CHECK_EQUAL(0, goldKnobPan(world.synth_clip));
	CHECK_EQUAL(0, goldKnobPan(world.kit_clip));
	CHECK_EQUAL(0, goldKnobPan(world.audio_clip));
	askTurn(0, stripOf(engine_status::Kind::synth), -9, command_path::Param::pan);
	askTurn(0, stripOf(engine_status::Kind::kit), 9, command_path::Param::pan);
	askTurn(0, stripOf(engine_status::Kind::audio), 3, command_path::Param::pan);
	runTheTask();
	CHECK_EQUAL(-6, goldKnobPan(world.synth_clip));
	CHECK_EQUAL(6, goldKnobPan(world.kit_clip));
	CHECK_EQUAL(2, goldKnobPan(world.audio_clip));
	CHECK(volumes == volumesOf(world));
	engine_status::Status const status = collected();
	CHECK_EQUAL(64 - 6, status.tracks[status.grid[columnOf(engine_status::Kind::synth)]].pan);
}

// The stop at the center in the firmware: from 6 left, 9 steps reach it and the next 12 rest there, then 3 are 2 right. And
// at once, as after the card was busy: 24 steps are the same.
TEST(MixCommand, APanRestsAtTheCenter) {
	MixWorld mix;
	Instruments& world = mix.world();
	int const strip = stripOf(engine_status::Kind::synth);
	auto const turn = [strip](int steps) {
		askTurn(0, strip, steps, command_path::Param::pan);
		runTheTask();
	};
	turn(-9);
	CHECK_EQUAL(-6, panOf(world.synth));
	turn(9);
	CHECK_EQUAL(0, panOf(world.synth));
	turn(12);
	CHECK_EQUAL(0, panOf(world.synth));
	turn(3);
	CHECK_EQUAL(2, panOf(world.synth));
	turn(-3); // to the center from the right
	turn(-12);
	turn(-9);
	CHECK_EQUAL(-6, panOf(world.synth));
	turn(9 + 12 + 3);
	CHECK_EQUAL(2, panOf(world.synth));
}

// MIDI and CV tracks have no pan, and nothing else is turned for them.
TEST(MixCommand, AMidiTracksPanTurnsNothing) {
	MixWorld mix;
	Instruments& world = mix.world();
	world.addMidiClip();
	askTurn(0, stripOf(engine_status::Kind::midi), 30, command_path::Param::pan);
	runTheTask();
	CHECK_EQUAL(0, panOf(world.synth));
	CHECK_EQUAL(0, panOf(world.kit));
	CHECK_EQUAL(0, panOf(world.audio));
}

// The Device page's encoders (command.h, TurnHosted; hosted_command_engine.h): a live control of the current track's hosted
// engine, and what the page shows of it (engine_status::Device). The song's synth is given FM1-8P, and its clip made the
// current one.
namespace {
bool same(engine_status::Device const& a, engine_status::Device const& b) {
	return std::memcmp(&a, &b, sizeof a) == 0;
}
struct HostedWorld : MixWorld {
	Sound* sound;
	HostedWorld() {
		auto* const synth = static_cast<SoundInstrument*>(world().synth_clip->output);
		synth->hosted_.set(hosted::Kind::FM1_8P);
		CHECK_TRUE(synth->hosted_);
		sound = synth;
		currentSong->setCurrentClip(world().synth_clip);
		actionLogger.deleteAllLogs();
	}
	engine_status::Device device() { return collected().device; }
	void turn(int control, int steps) {
		engine_status::Status const status = collected();
		ask(command_path::TurnHosted{
		    .track = status.currentTrack, .engine = status.device.engine, .control = control, .steps = steps});
		runTheTask();
	}
};
} // namespace

TEST_GROUP(HostedCommand){};

// The page is told the engine, the sound and the eight controls, each unset and where the sound itself has it.
TEST(HostedCommand, TheCurrentTracksEngineAndItsEightControlsAreTold) {
	HostedWorld hosted;
	engine_status::Device const device = hosted.device();
	CHECK_EQUAL(int(hosted::Kind::FM1_8P), int(device.engine));
	STRCMP_EQUAL("FM1-8P", device.engineName);
	STRCMP_EQUAL(hosted.sound->hosted_.soundName(), device.soundName);
	CHECK(device.soundName[0] != 0);
	for (int i = 0; i < engine_status::Device::kControls; i++) {
		STRCMP_EQUAL(hosted.sound->hosted_.controlName(i), device.controls[i].name);
		CHECK(device.controls[i].text[0] != 0);
		CHECK(device.controls[i].state == engine_status::DeviceControl::State::unset);
		CHECK(device.controls[i].position <= 128);
	}
	CHECK_EQUAL(4, int(device.controls[7].choices)); // the chorus
}

// A track with no hosted engine has no device (no engine, no control named), and a command for one turns nothing.
TEST(HostedCommand, ATrackWithoutAHostedEngineHasNoDevice) {
	MixWorld mix;
	currentSong->setCurrentClip(mix.world().synth_clip);
	engine_status::Status const status = collected();
	CHECK_EQUAL(0, int(status.device.engine));
	for (engine_status::DeviceControl const& control : status.device.controls) {
		CHECK_EQUAL(0, int(control.name[0]));
	}
	ask(command_path::TurnHosted{
	    .track = status.currentTrack, .engine = uint8_t(hosted::Kind::FM1_8P), .control = 0, .steps = 30});
	runTheTask();
	CHECK(same(status.device, collected().device));
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false)); // nothing to undo
}

// Without a hosted engine the page is told what the Deluge's two gold knobs turn, as the Deluge names and numbers it, and
// whose it is: that follows the Deluge's view, not the track.
TEST(HostedCommand, WithoutAHostedEngineTheGoldKnobsAreTold) {
	MixWorld mix;
	currentSong->setCurrentClip(mix.world().synth_clip);
	using Whose = engine_status::Device::Whose;
	{
		StepHeldIn const inClip(mix.world().synth_clip, 0); // the clip's view, no step held
		engine_status::Device const device = collected().device;
		CHECK(device.whose == Whose::track);
		for (int knob = 0; knob < 2; knob++) {
			CHECK(device.gold[knob].name[0] != 0);
			CHECK(device.gold[knob].position <= 128);
			CHECK(device.gold[knob].number >= -25 && device.gold[knob].number <= 50);
		}
		CHECK(std::strcmp(device.gold[0].name, device.gold[1].name) != 0);
		// the upper knob is the Deluge's mod encoder 1: turned as the Deluge turns it, its position follows
		::view.modEncoderAction(1, device.gold[0].position > 64 ? -6 : 6);
		engine_status::Device const turned = collected().device;
		CHECK_EQUAL(device.gold[0].position + (device.gold[0].position > 64 ? -6 : 6), turned.gold[0].position);
		CHECK_EQUAL(device.gold[1].position, turned.gold[1].position);
		STRCMP_EQUAL(device.gold[0].name, turned.gold[0].name);
	}
	{
		mix.world().kit_clip->affectEntire = true;
		StepHeldIn const inClip(mix.world().kit_clip, 0);
		engine_status::Device const device = collected().device;
		CHECK(device.whose == Whose::kit);
		CHECK(device.gold[0].name[0] != 0);
	}
	{
		// song view with the song's Affect Entire on: the song's, whatever track is the current one
		currentSong->affectEntire = true;
		char saved[sizeof(ModelStackWithThreeMainThings)];
		copyModelStack(saved, &::view.activeModControllableModelStack, sizeof(ModelStackWithThreeMainThings));
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithTimelineCounter* const withSong =
		    setupModelStackWithSong(memory, currentSong)->addTimelineCounter(currentSong);
		currentSong->getActiveModControllable(withSong);
		copyModelStack(&::view.activeModControllableModelStack, withSong, sizeof(ModelStackWithThreeMainThings));
		engine_status::Device const device = collected().device;
		copyModelStack(&::view.activeModControllableModelStack, saved, sizeof(ModelStackWithThreeMainThings));
		CHECK(device.whose == Whose::song);
		CHECK(device.gold[0].name[0] != 0);
	}
	{
		// song view itself, as the Deluge opens it: with the song's Affect Entire off the knobs are nobody's, and the
		// page is told that it is for that, not for a CV track; with it on they are the song's
		UI* const before = getRootUI();
		currentSong->affectEntire = false;
		changeRootUI(&sessionView);
		::view.setActiveModControllableTimelineCounter(currentSong);
		engine_status::Device const off = collected().device;
		CHECK(off.whose == Whose::songOff);
		CHECK_EQUAL(0, off.gold[0].name[0]);
		currentSong->affectEntire = true;
		::view.setActiveModControllableTimelineCounter(currentSong);
		CHECK(collected().device.whose == Whose::song);
		if (before != nullptr && before != &sessionView) {
			changeRootUI(before);
		}
	}
}

// A kit's drum with a hosted engine, selected with Affect Entire off, is a sound like any other: the page is told its
// eight controls with the drum's name, and an encoder turns the drum's own param, in its row. With Affect Entire on the
// kit has no device.
TEST(HostedCommand, AKitsSelectedDrumWithAHostedEngineIsTheDevice) {
	MixWorld mix;
	Instruments& world = mix.world();
	world.drum->hosted_.set(hosted::Kind::FM1_8P);
	CHECK_TRUE(world.drum->hosted_);
	world.drum->drumName = "TOM";
	world.kit->selectedDrum = world.drum;
	world.kit_clip->affectEntire = false;
	currentSong->setCurrentClip(world.kit_clip);
	actionLogger.deleteAllLogs();
	engine_status::Status const status = collected();
	CHECK(status.device.kit);
	CHECK_EQUAL(int(hosted::Kind::FM1_8P), int(status.device.engine));
	STRCMP_EQUAL("TOM", status.device.soundName);
	engine_status::DeviceControl const before = status.device.controls[1];
	CHECK(before.state == engine_status::DeviceControl::State::unset);
	int const steps = before.position > 64 ? -3 : 3;
	ask(command_path::TurnHosted{.track = status.currentTrack, .engine = status.device.engine, .control = 1, .steps = steps});
	runTheTask();
	engine_status::DeviceControl const after = collected().device.controls[1];
	CHECK(after.state == engine_status::DeviceControl::State::set);
	CHECK_EQUAL(before.position + (steps > 0 ? 2 : -2), after.position);
	// the drum's own param, in its row; the kit's own is untouched
	CHECK(world.row->paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + 1].getCurrentValue()
	      != hosted::Slot::kUnset);
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(collected().device.controls[1].state == engine_status::DeviceControl::State::unset);
	// put back by a reset, too
	ask(command_path::TurnHosted{.track = status.currentTrack, .engine = status.device.engine, .control = 1, .steps = steps});
	runTheTask();
	ask(command_path::ResetHosted{.track = status.currentTrack, .engine = status.device.engine, .control = 1});
	runTheTask();
	CHECK(collected().device.controls[1].state == engine_status::DeviceControl::State::unset);
	world.kit_clip->affectEntire = true;
	CHECK_EQUAL(0, int(collected().device.engine));
	CHECK(collected().device.kit);
	world.kit_clip->affectEntire = false;
	world.kit->selectedDrum = nullptr;
	CHECK_EQUAL(0, int(collected().device.engine));
}

// A kit's row with DRUM (deluge/hosted/drum): the page is told its eight controls by name, each of the eight turns from
// its encoder, the next hit sounds different for it, and the song and the kit preset the firmware saves hold the turns
// and the sound, and load back with them.
namespace {
/// A row's eight hosted control params, as its Sound hands them to the engine.
std::array<int32_t, hosted::Engine::kControls> controlsOf(NoteRow* row) {
	std::array<int32_t, hosted::Engine::kControls> positions;
	for (int i = 0; i < hosted::Engine::kControls; i++) {
		positions[i] =
		    row->paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + i].getCurrentValue();
	}
	return positions;
}
/// A hit of a row's DRUM as its Sound plays it: the row's eight control params applied, then the hit, 0.25 s.
std::vector<int32_t> hitOf(SoundDrum* drum, NoteRow* row) {
	drum->hosted_.applyControls(controlsOf(row));
	std::vector<int32_t> out(2 * 11008, 0);
	drum->hosted_->noteOn(60, 127);
	for (size_t at = 0; at < out.size() / 2; at += 128) {
		drum->hosted_.renderAdd(out.data() + 2 * at, 128);
	}
	drum->hosted_->allSoundOff();
	return out;
}
} // namespace

TEST(HostedCommand, AKitsDrumSynthRowIsEditedOnTheEightEncodersAndTheSongKeepsIt) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	char const* path = "SONGS/DRUMKNOB.XML";
	char const* kitPath = "KITS/DRUMKNOB.XML";
	char const* const names[8] = {"PITCH", "DROP", "DROPTIME", "T DECAY", "N FILTER", "N DECAY", "MIX", "DRIVE"};
	std::array<int32_t, hosted::Engine::kControls> edited{};
	char record[hosted::Slot::kMaxRecordText];
	{
		MixWorld mix;
		Instruments& world = mix.world();
		world.drum->hosted_.set(hosted::Kind::DRUM);
		CHECK_TRUE(world.drum->hosted_);
		CHECK(world.drum->hosted_.loadRecordText("4452554d0136122e3e60414c260140005c0e0000000045")); // SNARE
		world.drum->drumName = "SNARE";
		world.kit->selectedDrum = world.drum;
		world.kit_clip->affectEntire = false;
		currentSong->setCurrentClip(world.kit_clip);
		actionLogger.deleteAllLogs();
		engine_status::Status const status = collected();
		CHECK(status.device.kit);
		CHECK_EQUAL(int(hosted::Kind::DRUM), int(status.device.engine));
		STRCMP_EQUAL("DRUM", status.device.engineName);
		STRCMP_EQUAL("SNARE", status.device.soundName);
		for (int control = 0; control < 8; control++) {
			STRCMP_EQUAL(names[control], status.device.controls[control].name);
			engine_status::DeviceControl const before = collected().device.controls[control];
			CHECK(before.state == engine_status::DeviceControl::State::unset);
			CHECK(before.text[0] != 0);
			std::vector<int32_t> const heard = hitOf(world.drum, world.row);
			ask(command_path::TurnHosted{.track = status.currentTrack,
			                             .engine = status.device.engine,
			                             .control = control,
			                             .steps = before.position > 64 ? -24 : 24});
			runTheTask();
			engine_status::DeviceControl const after = collected().device.controls[control];
			CHECK_TEXT(after.state == engine_status::DeviceControl::State::set, names[control]);
			CHECK_TEXT(after.position != before.position, names[control]);
			CHECK_TEXT(std::strcmp(after.text, before.text) != 0, names[control]);
			CHECK_TEXT(hitOf(world.drum, world.row) != heard, names[control]); // the next hit is another sound
		}
		edited = controlsOf(world.row);
		// and two settings (the Device page's SHAPE and TRIM): the wave, and the level
		ask(command_path::TurnHosted{
		    .track = status.currentTrack, .engine = status.device.engine, .control = 0, .steps = 24, .page = 1});
		ask(command_path::TurnHosted{
		    .track = status.currentTrack, .engine = status.device.engine, .control = 7, .steps = -30, .page = 2});
		runTheTask();
		CHECK_EQUAL(3, world.drum->hosted_.setting(0, 0)); // a SNARE's triangle to a square
		CHECK_EQUAL(49, world.drum->hosted_.setting(1, 7));
		CHECK_EQUAL(69, world.drum->hosted_.loadedSetting(1, 7));
		CHECK(world.drum->hosted_.recordText(record) != 0);

		// the kit saved as a preset, as the Deluge's save of a kit writes it (SaveInstrumentPresetUI::performSave)
		f_unlink(kitPath);
		CHECK(StorageManager::createXMLFile(kitPath, smSerializer, true, false) == Error::NONE);
		world.kit->writeToFile(world.kit_clip, currentSong);
		CHECK(GetSerializer().closeFileAfterWriting(kitPath, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n", "\n</kit>\n")
		      == Error::NONE);

		f_unlink(path);
		CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
		currentSong->writeToFile();
		CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n",
		                                            "\n</song>\n")
		      == Error::NONE);
	}
	// the song, loaded as the song browser loads it: the row has DRUM, the sound and the eight turns
	currentSong->setSongFullPath(path);
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
	SoundDrum* loaded = nullptr;
	NoteRow* loadedRow = nullptr;
	for (int32_t c = 0; c < currentSong->sessionClips.getNumElements(); c++) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(c);
		if (clip->output->type != OutputType::KIT) {
			continue;
		}
		auto* kitClip = static_cast<InstrumentClip*>(clip);
		for (int32_t r = 0; r < kitClip->noteRows.getNumElements(); r++) {
			NoteRow* row = kitClip->noteRows.getElement(r);
			if (row->drum != nullptr && row->drum->type == DrumType::SOUND
			    && static_cast<SoundDrum*>(row->drum)->hosted_.kind() == hosted::Kind::DRUM) {
				loaded = static_cast<SoundDrum*>(row->drum);
				loadedRow = row;
			}
		}
	}
	CHECK_TEXT(loaded != nullptr, "the loaded song has no kit row with DRUM");
	if (loaded != nullptr) {
		char loadedRecord[hosted::Slot::kMaxRecordText];
		CHECK(loaded->hosted_.recordText(loadedRecord) != 0);
		STRCMP_EQUAL(record, loadedRecord);
		// the settings came with the record, and are the loaded sound's now: nothing marks them as changed
		CHECK_EQUAL(3, loaded->hosted_.setting(0, 0));
		CHECK_EQUAL(3, loaded->hosted_.loadedSetting(0, 0));
		CHECK_EQUAL(49, loaded->hosted_.loadedSetting(1, 7));
		// the eight turns to the bit. (Not the samples: the noise goes on from hit to hit, and this engine is new.)
		CHECK(controlsOf(loadedRow) == edited);
		for (int32_t position : edited) {
			CHECK(position != hosted::Slot::kUnset);
		}
		bool sounds = false;
		for (int32_t sample : hitOf(loaded, loadedRow)) {
			sounds = sounds || sample != 0;
		}
		CHECK(sounds);
	}
	f_unlink(path);

	// and the kit preset, loaded as the kit browser loads it: the same sound and the same eight turns
	FilePointer pointer{};
	CHECK(StorageManager::fileExists(kitPath, &pointer));
	String name;
	String folder;
	CHECK(name.set("DRUMKNOB") == Error::NONE);
	CHECK(folder.set("KITS") == Error::NONE);
	Instrument* kit = nullptr;
	CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::KIT, false, &kit, &pointer, &name,
	                                             &folder)
	      == Error::NONE);
	SoundDrum* fromKit = nullptr;
	for (Drum* drum = static_cast<Kit*>(kit)->firstDrum; drum != nullptr; drum = drum->next) {
		if (drum->type == DrumType::SOUND && static_cast<SoundDrum*>(drum)->hosted_.kind() == hosted::Kind::DRUM) {
			fromKit = static_cast<SoundDrum*>(drum);
		}
	}
	CHECK_TEXT(fromKit != nullptr, "the loaded kit preset has no drum with DRUM");
	if (fromKit != nullptr) {
		char loadedRecord[hosted::Slot::kMaxRecordText];
		CHECK(fromKit->hosted_.recordText(loadedRecord) != 0);
		STRCMP_EQUAL(record, loadedRecord);
		ParamManager* backedUp = currentSong->getBackedUpParamManagerPreferablyWithClip(fromKit, nullptr);
		CHECK_TEXT(backedUp != nullptr, "the loaded kit's drum has no params");
		if (backedUp != nullptr) {
			for (int i = 0; i < hosted::Engine::kControls; i++) {
				CHECK_EQUAL(edited[i],
				            backedUp->getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + i].getCurrentValue());
			}
		}
	}
	currentSong->deleteOutput(kit);
	f_unlink(kitPath);
}

// The card's DRUMBEAT song (scripts/drum-presets.py) opens with the Device page on its first drum, not on the whole kit:
// its kit clip has Affect Entire off, and the kit's selected drum is the KICK.
TEST(HostedCommand, TheDrumBeatSongOpensWithTheDevicePageOnTheKick) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	bootOnce();
	currentSong->setSongFullPath("SONGS/DRUMBEAT.XML");
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
	command_path::install();
	command_path::poll();
	engine_status::Status const status = collected();
	command_path::uninstall();
	CHECK(status.device.kit);
	CHECK_EQUAL(int(hosted::Kind::DRUM), int(status.device.engine));
	STRCMP_EQUAL("DRUM", status.device.engineName);
	STRCMP_EQUAL("KICK", status.device.soundName);
	STRCMP_EQUAL("PITCH", status.device.controls[0].name);
	STRCMP_EQUAL("DRIVE", status.device.controls[7].name);
	int kits = 0;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type == OutputType::KIT) {
			kits++;
			int drums = 0;
			for (Drum* drum = static_cast<Kit*>(output)->firstDrum; drum != nullptr; drum = drum->next) {
				CHECK(drum->type == DrumType::SOUND);
				auto* sound = static_cast<SoundDrum*>(drum);
				CHECK(sound->hosted_.kind() == hosted::Kind::DRUM);
				STRCMP_EQUAL("SYNTHS/DRUM", sound->path.get());
				drums++;
			}
			CHECK_EQUAL(16, drums);
		}
	}
	CHECK_EQUAL(1, kits);
}

// While a turn is being recorded the hand has the control, not the automation it writes: the page is told it is
// overridden (engine patch 0048 lets that be read), and automated.
TEST(HostedCommand, AControlBeingRecordedIsToldAsOverridden) {
	{
		HostedWorld hosted;
		int const way = hosted.device().controls[0].position > 64 ? -1 : 1;
		CHECK_FALSE(hosted.device().controls[0].overridden);
		hosted.world().synth_clip->armedForRecording = true;
		StepHeldIn const inItsClipView(hosted.world().synth_clip, 0); // the gold knobs on this clip, no step held
		playbackHandler.recording = RecordingMode::NORMAL;
		playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
		hosted.turn(0, 6 * way);
		engine_status::Device const turned = hosted.device();
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		CHECK(turned.controls[0].state == engine_status::DeviceControl::State::automated);
		CHECK(turned.controls[0].overridden);
		CHECK_FALSE(turned.controls[1].overridden);
	}
	// The recorded turn asked the view to show the automation in a moment. With the world's song gone nothing is left
	// to ask: the timer read the gold knobs' sound, and crashed a later test's song load (#232's CI)
	CHECK_FALSE(uiTimerManager.isTimerSet(TimerName::DISPLAY_AUTOMATION));
}

// A control automated while still the preset's own (a step held on a fresh preset) and then turned by hand, no step held
// and Record off: its automation moves with it, as any param's does, and the rest of the clip plays the turned value. The
// step doesn't jump by the distance from the middle of the range to the preset's place.
TEST(HostedCommand, AHandTurnMovesTheAutomationOfAControlAutomatedFromThePresetsOwn) {
	HostedWorld hosted;
	InstrumentClip* const clip = hosted.world().synth_clip;
	engine_status::DeviceControl const before = hosted.device().controls[1]; // the resonance
	int const way = before.position > 64 ? -1 : 1;
	{
		StepHeldIn const held(clip);
		hosted.turn(1, 6 * way); // the step, 4 positions from the preset's place
	}
	hosted.turn(1, 3 * way); // by hand: 2 positions
	AutoParam& param = clip->paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + 1];
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* const stack =
	    setupModelStackWithThreeMainThingsButNoNoteRow(memory, currentSong, clip->output->toModControllable(), clip,
	                                                   &clip->paramManager)
	        ->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + 1);
	auto const knobAt = [&](int32_t pos) {
		int32_t const value = param.getValuePossiblyAtPos(pos, stack);
		return stack->paramCollection->paramValueToKnobPos(hosted.sound->hosted_.controlPosition(1, value), stack) + 64;
	};
	CHECK_EQUAL(before.position + 2 * way, knobAt(0));  // the rest of the clip
	CHECK_EQUAL(before.position + 6 * way, knobAt(30)); // the step, moved with it
	CHECK_EQUAL(before.position + 2 * way, knobAt(60));
	CHECK(hosted.device().controls[1].state == engine_status::DeviceControl::State::automated);
	// undo: the step where it was, the rest at the preset's place again
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL(before.position, knobAt(0));
	CHECK_EQUAL(before.position + 4 * way, knobAt(30));
}

// A control nobody has set starts its first turn from where the sound has it, not from the middle: three steps are two
// knob positions from there. Undo puts it back to unset.
TEST(HostedCommand, AFirstTurnStartsFromTheSoundsOwnPositionAndUndoUnsetsIt) {
	HostedWorld hosted;
	engine_status::DeviceControl const before = hosted.device().controls[1]; // the resonance
	int const steps = before.position > 64 ? -3 : 3;
	hosted.turn(1, steps);
	engine_status::DeviceControl const after = hosted.device().controls[1];
	CHECK_EQUAL(before.position + (steps > 0 ? 2 : -2), after.position);
	CHECK(after.state == engine_status::DeviceControl::State::set);
	CHECK(hosted.device().controls[0].state == engine_status::DeviceControl::State::unset); // only that one
	CHECK(actionLogger.revert(BEFORE, false, false));
	engine_status::DeviceControl const undone = hosted.device().controls[1];
	CHECK(undone.state == engine_status::DeviceControl::State::unset);
	CHECK_EQUAL(before.position, undone.position);
}

// Steps short of a knob position wait for the next ones, and a control already set turns from where it is.
TEST(HostedCommand, StepsAddUpAndASetControlTurnsFromWhereItIs) {
	HostedWorld hosted;
	int const start = hosted.device().controls[0].position;
	int const way = start > 64 ? -1 : 1;
	hosted.turn(0, way); // short of a position
	CHECK_EQUAL(start, hosted.device().controls[0].position);
	hosted.turn(0, 2 * way);
	CHECK_EQUAL(start + 2 * way, hosted.device().controls[0].position);
	hosted.turn(0, 9 * way);
	CHECK_EQUAL(start + 8 * way, hosted.device().controls[0].position);
}

// The command names the track and the engine the surface saw. With another track the current one by the time it runs, or
// another engine in the track, nothing is turned.
TEST(HostedCommand, ACommandForAnotherTrackOrEngineTurnsNothing) {
	HostedWorld hosted;
	engine_status::Status const status = collected();
	engine_status::Device const before = status.device;
	ask(command_path::TurnHosted{.track = status.currentTrack, .engine = uint8_t(status.device.engine + 1), .control = 0, .steps = 30});
	ask(command_path::TurnHosted{.track = status.currentTrack + 1, .engine = status.device.engine, .control = 1, .steps = 30});
	ask(command_path::TurnHosted{.track = status.currentTrack, .engine = status.device.engine, .control = 8, .steps = 30});
	runTheTask();
	CHECK(same(before, collected().device));
	currentSong->setCurrentClip(hosted.world().kit_clip); // the kit is the current track now
	ask(command_path::TurnHosted{.track = status.currentTrack, .engine = status.device.engine, .control = 0, .steps = 30});
	runTheTask();
	currentSong->setCurrentClip(hosted.world().synth_clip);
	CHECK(same(before, collected().device));
}

// With a step held in the track's clip, the turn automates that step, from the sound's own position; the rest of the clip
// still plays the sound's own value.
TEST(HostedCommand, WithAStepHeldTheTurnAutomatesThatStep) {
	HostedWorld hosted;
	engine_status::DeviceControl const before = hosted.device().controls[0];
	int const way = before.position > 64 ? -1 : 1;
	{
		StepHeldIn const held(hosted.world().synth_clip);
		hosted.turn(0, 6 * way);
	}
	engine_status::DeviceControl const after = hosted.device().controls[0];
	CHECK(after.state == engine_status::DeviceControl::State::automated);
	AutoParam& cutoff = hosted.world().synth_clip->paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1];
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* const stack =
	    setupModelStackWithThreeMainThingsButNoNoteRow(memory, currentSong, hosted.world().synth_clip->output->toModControllable(),
	                                                   hosted.world().synth_clip, &hosted.world().synth_clip->paramManager)
	        ->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1);
	int32_t const atStep = cutoff.getValuePossiblyAtPos(30, stack);
	CHECK_EQUAL(before.position + 4 * way - 64, stack->paramCollection->paramValueToKnobPos(atStep, stack));
	LONGS_EQUAL(hosted::Slot::kUnset, cutoff.getValuePossiblyAtPos(0, stack)); // the rest still plays the sound's own
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(hosted.device().controls[0].state == engine_status::DeviceControl::State::unset);
	CHECK_EQUAL(before.position, hosted.device().controls[0].position);
}

// While a step is held in the track's clip, the page is told so, and shown that step's values.
TEST(HostedCommand, WithAStepHeldThePageIsToldThatStepsValues) {
	HostedWorld hosted;
	engine_status::DeviceControl const before = hosted.device().controls[1];
	CHECK_FALSE(hosted.device().heldStep);
	int const way = before.position > 64 ? -1 : 1;
	StepHeldIn const held(hosted.world().synth_clip);
	CHECK(hosted.device().heldStep);
	hosted.turn(1, 6 * way);
	CHECK_EQUAL(before.position + 4 * way, hosted.device().controls[1].position);
	CHECK_EQUAL(before.preset, hosted.device().controls[1].preset);
}

// Two encoders turned one after the other, a touch between them: two undo steps, where the firmware alone would make one
// of unrecorded turns.
TEST(HostedCommand, ATouchStartsAnUndoStepOfItsOwn) {
	HostedWorld hosted;
	engine_status::Device const before = hosted.device();
	hosted.turn(0, before.controls[0].position > 64 ? -9 : 9);
	ask(command_path::NewEdit{});
	hosted.turn(1, before.controls[1].position > 64 ? -9 : 9);
	CHECK(actionLogger.revert(BEFORE, false, false));
	engine_status::Device const one = hosted.device();
	CHECK(one.controls[0].state == engine_status::DeviceControl::State::set);
	CHECK(one.controls[1].state == engine_status::DeviceControl::State::unset);
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(same(before, hosted.device()));
}

// A control put back: unset again, its automation gone, in one undo step that brings both back. One that is unset already
// is left alone, with nothing to undo.
TEST(HostedCommand, AResetUnsetsAControlAndDeletesItsAutomationInOneUndoStep) {
	HostedWorld hosted;
	engine_status::Status const status = collected();
	command_path::ResetHosted const reset{.track = status.currentTrack, .engine = status.device.engine, .control = 0};
	ask(reset);
	runTheTask();
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	int const way = status.device.controls[0].position > 64 ? -1 : 1;
	{
		StepHeldIn const held(hosted.world().synth_clip);
		hosted.turn(0, 6 * way);
	}
	actionLogger.deleteAllLogs();
	engine_status::DeviceControl const automated = hosted.device().controls[0];
	CHECK(automated.state == engine_status::DeviceControl::State::automated);
	ask(reset);
	runTheTask();
	engine_status::DeviceControl const put = hosted.device().controls[0];
	CHECK(put.state == engine_status::DeviceControl::State::unset);
	CHECK_EQUAL(put.preset, put.position);
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(hosted.device().controls[0].state == engine_status::DeviceControl::State::automated);
	CHECK_EQUAL(automated.position, hosted.device().controls[0].position);
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false)); // one step
}

// A kit whose drum has no hosted engine has no device, and the page is told whether its Affect Entire is on.
TEST(HostedCommand, AKitIsToldWithItsAffectEntire) {
	HostedWorld hosted;
	currentSong->setCurrentClip(hosted.world().kit_clip);
	hosted.world().kit_clip->affectEntire = false;
	CHECK(hosted.device().kit);
	CHECK_FALSE(hosted.device().affectEntire);
	CHECK_EQUAL(0, int(hosted.device().engine));
	hosted.world().kit_clip->affectEntire = true;
	CHECK(hosted.device().affectEntire);
}

// The page's texts are made again only when something of the device has changed.
TEST(HostedCommand, TheDeviceIsDescribedAgainOnlyWhenItChanged) {
	HostedWorld hosted;
	hosted.device();
	uint32_t const made = hosted_command::described();
	hosted.device();
	hosted.device();
	CHECK_EQUAL(made, hosted_command::described());
	hosted.turn(2, 6);
	hosted.device();
	CHECK_EQUAL(made + 1, hosted_command::described());
}

// The page is told where the sound itself has each control, and that stays when the control is turned: the mark on
// its bar.
TEST(HostedCommand, ThePresetsOwnPositionIsToldAndStaysWhenTheControlIsTurned) {
	HostedWorld hosted;
	engine_status::DeviceControl const before = hosted.device().controls[0];
	CHECK_EQUAL(before.position, before.preset);
	hosted.turn(0, before.position > 64 ? -9 : 9);
	engine_status::DeviceControl const after = hosted.device().controls[0];
	CHECK(after.position != before.position);
	CHECK_EQUAL(before.preset, after.preset);
}

// With the tone's amp a gate, attack, decay and release shape nothing: the page is told, and their encoders write
// nothing, so no edit nobody heard is saved or undone. The others still turn.
TEST(HostedCommand, AControlThatDoesNothingNowIsToldAndItsEncoderWritesNothing) {
	HostedWorld hosted;
	CHECK_FALSE(hosted.device().controls[hosted::Fm18p::kAttack].idle);
	hosted.sound->hosted_->setParam(FM_PARAM_AMP_GATE, 1);
	engine_status::Device const before = hosted.device();
	for (int control : {hosted::Fm18p::kAttack, hosted::Fm18p::kDecay, hosted::Fm18p::kRelease}) {
		CHECK(before.controls[control].idle);
		STRCMP_EQUAL("GATE", before.controls[control].text);
		hosted.turn(control, 30);
	}
	CHECK(same(before, hosted.device()));
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false)); // nothing was written
	CHECK_FALSE(before.controls[hosted::Fm18p::kCutoff].idle);
	hosted.turn(hosted::Fm18p::kCutoff, before.controls[0].position > 64 ? -9 : 9);
	CHECK(hosted.device().controls[0].state == engine_status::DeviceControl::State::set);
}

// A control with settings, the chorus's four: twelve steps are one setting, fewer wait, and it lands on the middle of the
// setting's zone. Past the last setting nothing more is turned.
TEST(HostedCommand, AControlWithSettingsMovesOneSettingEveryTwelveSteps) {
	HostedWorld hosted;
	int const chorus = hosted::Fm18p::kChorus;
	auto const setting = [&] { return (hosted.device().controls[chorus].position * 4) / 129; };
	hosted.turn(chorus, -60); // to the bottom: OFF
	CHECK_EQUAL(0, setting());
	STRCMP_EQUAL("OFF", hosted.device().controls[chorus].text);
	hosted.turn(chorus, 11);
	CHECK_EQUAL(0, setting());
	hosted.turn(chorus, 1);
	CHECK_EQUAL(1, setting());
	CHECK_EQUAL(48, int(hosted.device().controls[chorus].position)); // the middle of the second of four
	STRCMP_EQUAL("I", hosted.device().controls[chorus].text);
	hosted.turn(chorus, 24);
	STRCMP_EQUAL("FAST", hosted.device().controls[chorus].text);
	hosted.turn(chorus, 48);
	STRCMP_EQUAL("FAST", hosted.device().controls[chorus].text);
	CHECK_EQUAL(112, int(hosted.device().controls[chorus].position));
}

// --- A map of models: M24's first control (hosted::Engine::places(), Dex f2h0bqs3) ---
namespace {
using ControlState = engine_status::DeviceControl::State;
struct MapWorld : HostedWorld {
	MapWorld() {
		sound->hosted_.set(hosted::Kind::M24);
		CHECK_TRUE(sound->hosted_);
		collected();
		actionLogger.deleteAllLogs();
	}
	void touch() {
		ask(command_path::NewEdit{});
		runTheTask();
	}
	void reset(int control) {
		engine_status::Status const status = collected();
		ask(command_path::ResetHosted{.track = status.currentTrack, .engine = status.device.engine, .control = control});
		runTheTask();
	}
	static bool undo() { return actionLogger.revert(BEFORE, false, false); }
};
} // namespace

// Twelve steps are a place on the map. The names go with it at once, though nothing sounds, the controls set by hand are let
// go of and stand at the new model's home, and one undo brings model and controls back.
TEST(HostedCommand, AnotherModelLetsGoOfTheControlsSetByHandInOneUndoStep) {
	MapWorld map;
	engine_status::Device const first = map.device();
	CHECK_EQUAL(21, int(first.places));
	CHECK_EQUAL(0, int(first.place));
	STRCMP_EQUAL("FILTER", first.controls[0].text);
	STRCMP_EQUAL("CUTOFF", first.controls[2].name);
	map.turn(2, 12);
	map.turn(5, -9);
	engine_status::Device const set = map.device();
	CHECK(set.controls[2].state == ControlState::set && set.controls[5].state == ControlState::set);
	map.touch();
	map.turn(0, 11);
	CHECK_EQUAL(0, int(map.device().place));
	map.turn(0, 1);
	engine_status::Device const duo = map.device();
	CHECK_EQUAL(1, int(duo.place));
	CHECK_EQUAL(0, int(duo.placeBefore));
	CHECK(duo.letGo);
	STRCMP_EQUAL("DUO", duo.controls[0].text);
	STRCMP_EQUAL("SQUARE", duo.controls[2].name);
	CHECK(duo.controls[2].state == ControlState::unset && duo.controls[5].state == ControlState::unset);
	STRCMP_EQUAL("SQUARE", duo.controls[2].text); // its home, 45 %
	map.turn(0, 12 * 40); // it stops at the end
	STRCMP_EQUAL("HAT", map.device().controls[0].text);
	CHECK_EQUAL(128, int(map.device().controls[0].position));
	CHECK(map.undo());
	engine_status::Device const back = map.device();
	CHECK_EQUAL(0, int(back.place));
	CHECK(back.controls[0].state == ControlState::unset);
	for (int control : {2, 5}) {
		CHECK(back.controls[control].state == ControlState::set);
		CHECK_EQUAL(set.controls[control].value, back.controls[control].value);
		STRCMP_EQUAL(set.controls[control].text, back.controls[control].text);
	}
}

// Turned back to where it was before the finger lifts, everything is as it was; after a new touch it isn't
TEST(HostedCommand, AModelTurnedBackInTheSameTouchBringsTheControlsBack) {
	MapWorld map;
	map.turn(2, 12);
	engine_status::Device const set = map.device();
	map.touch();
	map.turn(0, 36);
	CHECK_EQUAL(3, int(map.device().place));
	CHECK(map.device().controls[2].state == ControlState::unset);
	map.turn(0, -36);
	engine_status::Device const back = map.device();
	CHECK_EQUAL(0, int(back.place));
	CHECK_FALSE(back.letGo);
	CHECK(back.controls[0].state == ControlState::unset);
	CHECK_EQUAL(set.controls[2].value, back.controls[2].value);
	map.turn(0, 12);
	map.touch();
	map.turn(0, -12);
	CHECK_EQUAL(0, int(map.device().place));
	CHECK(map.device().controls[2].state == ControlState::unset);
}

// For a held step the map writes only itself, and the page is told of that step's model
TEST(HostedCommand, AHeldStepsModelIsItsOwnAndLetsGoOfNothing) {
	MapWorld map;
	map.turn(2, 12);
	{
		StepHeldIn const held(map.world().synth_clip);
		map.turn(0, 24);
		engine_status::Device const step = map.device();
		CHECK_EQUAL(2, int(step.place));
		STRCMP_EQUAL("FOLD", step.controls[0].text);
		STRCMP_EQUAL("SHAPE", step.controls[1].name);
		CHECK(step.controls[2].state == ControlState::set);
	}
	engine_status::Device const after = map.device();
	CHECK(after.controls[0].state == ControlState::automated);
	CHECK(after.controls[2].state == ControlState::set);
	{ // another step is the sound's own model still
		StepHeldIn const held(map.world().synth_clip);
		view.modPos = 0;
		engine_status::Device const other = map.device();
		CHECK_EQUAL(0, int(other.place));
		STRCMP_EQUAL("CUTOFF", other.controls[2].name);
	}
}

// A knob the model has no use for has no name, but it is told all the same: another model of the map may use it, and its
// automation is there meanwhile
TEST(HostedCommand, AKnobTheModelDoesntUseIsToldWithoutAName) {
	MapWorld map;
	{
		StepHeldIn const held(map.world().synth_clip);
		map.turn(7, 40);
	}
	STRCMP_EQUAL("HIGHS", map.device().controls[7].name);
	int strings = 0;
	while (std::string_view(hosted::m24::atPlace(strings)->name) != "STRINGS") {
		strings++;
	}
	map.touch();
	map.turn(0, 12 * strings);
	engine_status::Device const device = map.device();
	STRCMP_EQUAL("STRINGS", device.controls[0].text);
	STRCMP_EQUAL("", device.controls[7].name);
	CHECK(device.controls[7].state == ControlState::automated);
}

// Automation of a control stays at its knob through a change of model; Delete and a touch on the map is one too
TEST(HostedCommand, AutomationStaysAndAResetOfTheMapLetsGoAsWell) {
	MapWorld map;
	{
		StepHeldIn const held(map.world().synth_clip);
		map.turn(3, 9);
	}
	map.touch();
	map.turn(0, 12);
	CHECK(map.device().controls[3].state == ControlState::automated);
	map.turn(2, 12);
	map.touch();
	map.reset(0);
	engine_status::Device const put = map.device();
	CHECK_EQUAL(0, int(put.place));
	CHECK(put.controls[2].state == ControlState::unset && put.controls[3].state == ControlState::automated);
	CHECK(map.undo());
	CHECK_EQUAL(1, int(map.device().place));
	CHECK(map.device().controls[2].state == ControlState::set);
}

// --- A hosted engine's settings: the Device page's other pages (docs/ux/push-device-page-2.md) ---
namespace {
/// The kit's drum with a DRUM in it, a KICK, selected with Affect Entire off: what the Device page then shows.
struct DrumWorld : MixWorld {
	SoundDrum* drum;
	DrumWorld() : drum(world().drum) {
		drum->hosted_.set(hosted::Kind::DRUM);
		CHECK_TRUE(drum->hosted_);
		drum->drumName = "KICK";
		world().kit->selectedDrum = drum;
		world().kit_clip->affectEntire = false;
		currentSong->setCurrentClip(world().kit_clip);
		actionLogger.deleteAllLogs();
	}
	engine_status::Device device() { return collected().device; }
	/// page: 0 the controls, 1 SHAPE, 2 TRIM, as the command has it
	void turn(int page, int place, int steps) {
		engine_status::Status const status = collected();
		ask(command_path::TurnHosted{.track = status.currentTrack,
		                             .engine = status.device.engine,
		                             .control = place,
		                             .steps = steps,
		                             .page = page});
		runTheTask();
	}
	void reset(int page, int place) {
		engine_status::Status const status = collected();
		ask(command_path::ResetHosted{
		    .track = status.currentTrack, .engine = status.device.engine, .control = place, .page = page});
		runTheTask();
	}
	/// A setting by the command's page
	int setting(int page, int place) { return drum->hosted_.setting(page - 1, place); }
	/// A second clip of the kit, a copy of the first, after the others.
	InstrumentClip* secondClip() {
		CHECK(currentSong->sessionClips.ensureEnoughSpaceAllocated(1));
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithTimelineCounter* stack =
		    setupModelStackWithSong(memory, currentSong)->addTimelineCounter(world().kit_clip);
		CHECK(world().kit_clip->clone(stack) == Error::NONE);
		auto* copy = static_cast<InstrumentClip*>(stack->getTimelineCounter());
		currentSong->sessionClips.insertClipAtIndex(copy, currentSong->sessionClips.getNumElements());
		return copy;
	}
};
/// What the drum's next hit plays in a clip's row, param by param: the row's eight controls on top of the record. (Not
/// its samples: the noise goes on from hit to hit, so two hits of one sound differ.)
using Plays = std::array<int32_t, hosted::Drum::kParamCount>;
Plays playsOf(SoundDrum* drum, NoteRow* row) {
	drum->hosted_.applyControls(controlsOf(row));
	Plays plays;
	for (int32_t id = 0; id < hosted::Drum::kParamCount; id++) {
		plays[id] = static_cast<hosted::Drum*>(drum->hosted_.get())->playing(id);
	}
	return plays;
}
constexpr int kShape = 1;
constexpr int kTrim = 2;
// Places on SHAPE and TRIM
constexpr int kWave = 0, kVibRate = 2, kVibDepth = 3, kFilterType = 4, kClap = 7, kFine = 0, kLevel = 7;
using SettingState = engine_status::DeviceControl::State;
} // namespace

TEST_GROUP(HostedSettings){};

// The page is told the engine's pages of settings by name and place, each as the sound was loaded; an engine without
// settings has none, and its page is what it was.
TEST(HostedSettings, TheEnginesPagesOfSettingsAreTold) {
	{
		DrumWorld kit;
		engine_status::Device const device = kit.device();
		CHECK_EQUAL(2, int(device.settingPages));
		STRCMP_EQUAL("SHAPE", device.pageNames[0]);
		STRCMP_EQUAL("TRIM", device.pageNames[1]);
		CHECK_EQUAL(1, int(device.clips));
		char const* const names[2][8] = {
		    {"WAVE", "T ATTACK", "VIB RATE", "VIB DPTH", "FLT TYPE", "FLT RES", "N ATTACK", "CLAP"},
		    {"FINE", "CLICK", "EQ FREQ", "EQ GAIN", "N WIDTH", "N SLOPE", "", "LEVEL"}};
		for (int page = 0; page < 2; page++) {
			for (int place = 0; place < 8; place++) {
				engine_status::DeviceControl const& setting = device.settings[page][place];
				STRCMP_EQUAL(names[page][place], setting.name);
				CHECK(setting.state == SettingState::unset);
				CHECK_EQUAL(int(setting.preset), int(setting.position));
				CHECK_EQUAL(setting.presetValue, setting.value);
				CHECK((setting.text[0] != 0) == (names[page][place][0] != 0));
			}
		}
		// a KICK: a sine, no clap, the filter between band and high, no vibrato so its rate does nothing, no detuning
		STRCMP_EQUAL("SINE", device.settings[0][kWave].text);
		CHECK_EQUAL(4, int(device.settings[0][kWave].choices));
		CHECK_EQUAL(16, int(device.settings[0][kWave].position)); // the middle of the first of four
		STRCMP_EQUAL("OFF", device.settings[0][kClap].text);
		CHECK_EQUAL(5, int(device.settings[0][kClap].choices));
		STRCMP_EQUAL("BAND:39 HIGH:61", device.settings[0][kFilterType].text);
		CHECK(device.settings[0][kFilterType].bipolar);
		CHECK(device.settings[0][kFilterType].position > 64);
		CHECK(device.settings[0][kVibRate].idle);
		STRCMP_EQUAL("NO DEPTH", device.settings[0][kVibRate].why);
		CHECK_FALSE(device.settings[0][kVibDepth].idle);
		STRCMP_EQUAL("", device.settings[0][kVibDepth].why);
		STRCMP_EQUAL("0 ct", device.settings[1][kFine].text);
		CHECK(device.settings[1][kFine].bipolar);
		CHECK_EQUAL(64, int(device.settings[1][kFine].position)); // the center exactly
		CHECK_EQUAL(0, device.settings[1][kFine].value);
		STRCMP_EQUAL("96", device.settings[1][kLevel].text);
		CHECK_FALSE(device.settings[1][kLevel].bipolar);
		for (engine_status::DeviceControl const& control : device.controls) {
			STRCMP_EQUAL("", control.why); // none of the live eight is idle in a KICK
		}
	}
	HostedWorld hosted;
	engine_status::Device const device = hosted.device();
	CHECK_EQUAL(0, int(device.settingPages));
	STRCMP_EQUAL("", device.pageNames[0]);
	STRCMP_EQUAL("", device.settings[0][0].name);
	hosted.turn(0, 9);
	engine_status::Status const status = collected();
	ask(command_path::TurnHosted{
	    .track = status.currentTrack, .engine = status.device.engine, .control = 0, .steps = 30, .page = 1});
	runTheTask();
	CHECK(same(status.device, collected().device)); // a setting it doesn't have: nothing
}

// A setting is the sound's own: turned in one clip of the kit it is heard and shown in the other, where a live control's
// turn is its own clip's. The page is told how many clips there are, to say whose a turn is.
TEST(HostedSettings, ASettingIsEveryClipsAndAControlIsThisClips) {
	DrumWorld kit;
	InstrumentClip* const other = kit.secondClip();
	NoteRow* const otherRow = other->getNoteRowForDrum(kit.drum);
	CHECK(otherRow != nullptr);
	CHECK_EQUAL(2, int(kit.device().clips));
	Plays const heardHere = playsOf(kit.drum, kit.world().row);
	Plays const heardThere = playsOf(kit.drum, otherRow);
	CHECK(heardHere == heardThere);

	kit.turn(kShape, kWave, 36); // three on: a square
	CHECK_EQUAL(3, kit.setting(kShape, kWave));
	engine_status::DeviceControl const here = kit.device().settings[0][kWave];
	STRCMP_EQUAL("SQUARE", here.text);
	CHECK(here.state == SettingState::set);
	CHECK_EQUAL(112, int(here.position)); // the middle of the last of four
	CHECK_EQUAL(16, int(here.preset));    // and the loaded sound's is still told
	Plays const squareThere = playsOf(kit.drum, otherRow);
	CHECK(squareThere != heardThere);
	CHECK_EQUAL(3, squareThere[hosted::Drum::kWave]);
	CHECK(playsOf(kit.drum, kit.world().row) == squareThere);

	kit.turn(0, 0, 30); // PITCH, a live control: this clip's row alone
	CHECK(controlsOf(kit.world().row)[0] != hosted::Slot::kUnset);
	CHECK(controlsOf(otherRow)[0] == hosted::Slot::kUnset);
	CHECK(playsOf(kit.drum, otherRow) == squareThere);
	CHECK(playsOf(kit.drum, kit.world().row) != squareThere);

	currentSong->setCurrentClip(other);
	engine_status::Device const there = kit.device();
	STRCMP_EQUAL("SQUARE", there.settings[0][kWave].text);
	CHECK(there.settings[0][kWave].state == SettingState::set);
	CHECK(there.controls[0].state == SettingState::unset);
}

// A live control is its clip's own with Track Link on, as every new track has it, and with it off: another clip of the track keeps
// its own, and one put back to the sound's own is there for the next turn to start from.
TEST(HostedSettings, AControlIsItsClipsOwnWhateverTrackLinkSays) {
	for (bool const linked : {false, true}) {
		DrumWorld kit;
		InstrumentClip* const other = kit.secondClip();
		kit.world().kit_clip->output->setTrackLink(linked);
		engine_status::DeviceControl const own = kit.device().controls[0];
		int const way = own.position > 64 ? -3 : 3;
		kit.turn(0, 0, way);
		int const turned = kit.device().controls[0].position;
		CHECK(turned != own.position);
		kit.reset(0, 0);
		CHECK_EQUAL(own.position, kit.device().controls[0].position);
		CHECK(kit.device().controls[0].state == SettingState::unset);
		kit.turn(0, 0, way);
		CHECK_EQUAL(turned, kit.device().controls[0].position);
		CHECK(controlsOf(other->getNoteRowForDrum(kit.drum))[0] == hosted::Slot::kUnset);
	}
}

// A setting's turn can be undone and done again, the turns of one touch as one step and a new touch as a new one; it is
// work a save would keep; and it is not automation, with Record on neither.
TEST(HostedSettings, ASettingsTurnIsUndoneRedoneAndNeverRecorded) {
	DrumWorld kit;
	engine_status::Device const before = kit.device();
	song_changes::Song const saved = song_changes::now();
	kit.turn(kTrim, kLevel, -9);
	kit.turn(kTrim, kLevel, -9);
	CHECK_EQUAL(96 - 12, kit.setting(kTrim, kLevel)); // two values every three steps, as a control
	CHECK(song_changes::now().work != saved.work);
	kit.turn(kShape, kClap, 12);
	CHECK_EQUAL(1, kit.setting(kShape, kClap));
	ask(command_path::NewEdit{}); // the next encoder touched
	kit.turn(kTrim, kFine, -6);
	CHECK_EQUAL(60, kit.setting(kTrim, kFine));
	engine_status::Device const edited = kit.device();
	STRCMP_EQUAL("84", edited.settings[1][kLevel].text);
	STRCMP_EQUAL("1 BURST", edited.settings[0][kClap].text);

	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL(64, kit.setting(kTrim, kFine));
	CHECK_EQUAL(84, kit.setting(kTrim, kLevel));
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL(96, kit.setting(kTrim, kLevel));
	CHECK_EQUAL(0, kit.setting(kShape, kClap));
	CHECK(same(before, kit.device()));
	CHECK(song_changes::now().work == saved.work);
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	CHECK(actionLogger.revert(AFTER, false, false));
	CHECK(actionLogger.revert(AFTER, false, false));
	CHECK(same(edited, kit.device()));
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(actionLogger.revert(BEFORE, false, false));

	// Record on and playing: the turn changes the sound all the same, and writes no automation
	kit.world().kit_clip->armedForRecording = true;
	StepHeldIn const inItsClipView(kit.world().kit_clip, 0); // the gold knobs on this clip, no step held
	CHECK_FALSE(kit.device().recordOn);
	playbackHandler.recording = RecordingMode::NORMAL;
	CHECK(kit.device().recordOn); // told, so that the page can say NO AUTO on a page of settings
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	kit.turn(kTrim, kLevel, 9);
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	CHECK_FALSE(kit.device().recordOn);
	CHECK_EQUAL(102, kit.setting(kTrim, kLevel));
	for (int i = 0; i < hosted::Engine::kControls; i++) {
		CHECK_FALSE(kit.world().row->paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + i]
		                .isAutomated());
	}
}

// Delete and a touch: the setting is the loaded sound's again, in one undo step. One that is the loaded sound's is left
// alone, with nothing to undo.
TEST(HostedSettings, ASettingIsPutBackToTheLoadedSoundInOneUndoStep) {
	DrumWorld kit;
	engine_status::Device const before = kit.device();
	kit.reset(kShape, kWave);
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	kit.turn(kShape, kWave, 12);
	ask(command_path::NewEdit{});
	kit.turn(kShape, kWave, 12);
	CHECK_EQUAL(2, kit.setting(kShape, kWave));
	kit.reset(kShape, kWave);
	CHECK_EQUAL(0, kit.setting(kShape, kWave));
	CHECK(same(before, kit.device()));
	kit.reset(kTrim, 6); // an empty place
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL(2, kit.setting(kShape, kWave)); // one step: back to before the reset, not to between the turns
	CHECK(actionLogger.revert(AFTER, false, false));
	CHECK_EQUAL(0, kit.setting(kShape, kWave));
}

// With a step held a turn is meant for the step, and a setting has none: nothing is turned and nothing put back. An idle
// setting isn't turned either, so that no edit nobody hears is saved.
TEST(HostedSettings, AHeldStepOrAnIdleSettingTurnsNothing) {
	DrumWorld kit;
	engine_status::Device const before = kit.device();
	{
		StepHeldIn const held(kit.world().kit_clip);
		CHECK(kit.device().heldStep);
		kit.turn(kShape, kWave, 36);
		kit.turn(kTrim, kLevel, -30);
	}
	CHECK(same(before, kit.device()));
	kit.turn(kShape, kVibRate, 30); // no depth: the rate does nothing
	CHECK(same(before, kit.device()));
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	kit.turn(kShape, kVibDepth, 3);
	engine_status::Device const deep = kit.device();
	CHECK_FALSE(deep.settings[0][kVibRate].idle);
	STRCMP_EQUAL("", deep.settings[0][kVibRate].why);
	kit.turn(kShape, kVibRate, 30);
	CHECK_EQUAL(20, kit.setting(kShape, kVibRate));
	// MIX turned to all noise on the first page: the tone's settings say so, and FINE on the other page too
	kit.turn(0, 6, 200);
	playsOf(kit.drum, kit.world().row); // the engine hears of a control at the next render or hit, as here
	engine_status::Device const noise = kit.device();
	STRCMP_EQUAL("NOISE", noise.controls[6].text);
	STRCMP_EQUAL("MIX NOISE", noise.settings[0][kWave].why);
	STRCMP_EQUAL("MIX NOISE", noise.settings[1][kFine].why);
	STRCMP_EQUAL("MIX NOISE", noise.controls[0].why);
	CHECK(noise.controls[0].idle);
	CHECK_FALSE(noise.settings[1][kLevel].idle);
	kit.turn(kShape, kWave, 36);
	CHECK_EQUAL(0, kit.setting(kShape, kWave));
}

// A setting of a few positions goes one every twelve steps and stops at its ends; one with a center rests on it for
// twelve steps, so pure BAND and no detuning are found without looking; the others go end to end in 0.9 of a turn.
TEST(HostedSettings, PositionsGoByTwelveStepsAndACenterHolds) {
	DrumWorld kit;
	kit.turn(kShape, kClap, 11);
	CHECK_EQUAL(0, kit.setting(kShape, kClap));
	kit.turn(kShape, kClap, 1);
	CHECK_EQUAL(1, kit.setting(kShape, kClap));
	kit.turn(kShape, kClap, 100);
	CHECK_EQUAL(4, kit.setting(kShape, kClap));
	STRCMP_EQUAL("4 BURSTS", kit.device().settings[0][kClap].text);
	CHECK_EQUAL(115, int(kit.device().settings[0][kClap].position)); // the middle of the last of five
	kit.turn(kShape, kClap, -13);
	CHECK_EQUAL(3, kit.setting(kShape, kClap));

	CHECK_EQUAL(102, kit.setting(kShape, kFilterType));
	kit.turn(kShape, kFilterType, -57); // 38 values down, two every three steps
	CHECK_EQUAL(64, kit.setting(kShape, kFilterType));
	STRCMP_EQUAL("BAND", kit.device().settings[0][kFilterType].text);
	CHECK_EQUAL(64, int(kit.device().settings[0][kFilterType].position));
	kit.turn(kShape, kFilterType, -12); // it rests
	CHECK_EQUAL(64, kit.setting(kShape, kFilterType));
	kit.turn(kShape, kFilterType, -3);
	CHECK_EQUAL(62, kit.setting(kShape, kFilterType));
	kit.turn(kShape, kFilterType, -150);
	CHECK_EQUAL(0, kit.setting(kShape, kFilterType));
	STRCMP_EQUAL("LOW", kit.device().settings[0][kFilterType].text);
	CHECK_EQUAL(0, int(kit.device().settings[0][kFilterType].position));
	for (int step = 0; step < 96; step++) { // 64 values at two every three steps
		kit.turn(kShape, kFilterType, 1);
	}
	CHECK_EQUAL(64, kit.setting(kShape, kFilterType));
	kit.turn(kShape, kFilterType, 12); // it rests
	CHECK_EQUAL(64, kit.setting(kShape, kFilterType));
	kit.turn(kShape, kFilterType, 3);
	CHECK_EQUAL(66, kit.setting(kShape, kFilterType));
	kit.turn(kShape, kFilterType, 400);
	CHECK_EQUAL(127, kit.setting(kShape, kFilterType));
	STRCMP_EQUAL("HIGH", kit.device().settings[0][kFilterType].text);
	CHECK_EQUAL(128, int(kit.device().settings[0][kFilterType].position));

	kit.turn(kTrim, kLevel, -192); // a plain one: its whole range
	CHECK_EQUAL(0, kit.setting(kTrim, kLevel));
	CHECK_EQUAL(0, int(kit.device().settings[1][kLevel].position));
	kit.turn(kTrim, kLevel, 192);
	CHECK_EQUAL(127, kit.setting(kTrim, kLevel));
	CHECK_EQUAL(128, int(kit.device().settings[1][kLevel].position));
}

// The pages are the engine's to say, not DRUM's two: an engine with eighteen settings on three pages
// (settings_test_engine.h) is told page by page, and a setting of its third page is turned, undone and put back.
TEST(HostedSettings, AnEngineOfThreePagesIsToldAndTurnedAsItSays) {
	DrumWorld kit;
	kit.drum->hosted_.adoptForTest(new hosted::SettingsTestEngine());
	actionLogger.deleteAllLogs();
	hosted_command::forgetSong(); // another engine in the same Sound: what was told of the last is not this one's
	engine_status::Device const device = kit.device();
	CHECK_EQUAL(3, int(device.settingPages));
	STRCMP_EQUAL("TONE", device.pageNames[0]);
	STRCMP_EQUAL("NOISE", device.pageNames[1]);
	STRCMP_EQUAL("TRIM", device.pageNames[2]);
	int settings = 0;
	for (int page = 0; page < 3; page++) {
		for (engine_status::DeviceControl const& setting : device.settings[page]) {
			settings += setting.name[0] != 0;
			CHECK(setting.state == SettingState::unset);
		}
	}
	CHECK_EQUAL(18, settings);
	STRCMP_EQUAL("N8", device.settings[1][7].name);
	STRCMP_EQUAL("2.71", device.settings[1][7].text);
	CHECK_EQUAL(3, int(device.settings[1][0].choices));
	STRCMP_EQUAL("LEVEL", device.settings[2][7].name);
	STRCMP_EQUAL("3.96", device.settings[2][7].text);
	CHECK(device.settings[2][0].bipolar);
	for (engine_status::DeviceControl const& control : device.controls) {
		STRCMP_EQUAL("", control.name); // it has no live controls
	}
	kit.turn(3, 7, -9);
	CHECK_EQUAL(90, kit.setting(3, 7));
	STRCMP_EQUAL("3.90", kit.device().settings[2][7].text);
	CHECK(kit.device().settings[2][7].state == SettingState::set);
	kit.turn(2, 0, -12);
	CHECK_EQUAL(1, kit.setting(2, 0)); // the middle of its three positions
	kit.turn(4, 0, 30);                // a page it doesn't have
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(same(device, kit.device()));
	CHECK(actionLogger.revert(AFTER, false, false));
	kit.reset(3, 7);
	CHECK_EQUAL(96, kit.setting(3, 7));
	CHECK_EQUAL(1, kit.setting(2, 0));
}

// --- The kit's drums on the keys below the Device page (docs/ux/push-device-page-2.md section 6) ---
namespace {
/// DrumWorld's kit with more drums over KICK, each a row of the clip with a DRUM sound, none with a note.
/// Session's view is up, with nothing held: the tests run before the firmware has opened one.
struct KitWorld : DrumWorld {
	RootUI* const shown = getRootUI();
	uint32_t const mode = currentUIMode;
	KitWorld() {
		deluge::gui::setRootUILowLevel(&sessionView);
		currentUIMode = UI_MODE_NONE;
		CHECK(mix_command::canSelect());
		drum->setSynthMode(SynthMode::FM, currentSong); // as a Sound with a hosted engine is; else its note-ons are dropped
	}
	~KitWorld() {
		// The notes started here count against what one render may start, and none is rendered: the next test's would wait
		AudioEngine::voices_started_this_render = 0;
		deluge::gui::setRootUILowLevel(shown);
		currentUIMode = mode;
	}
	SoundDrum* add(char const* name) {
		ParamManagerForTimeline params;
		CHECK(params.setupWithPatching() == Error::NONE);
		auto* const added = create<SoundDrum>();
		Sound::initParams(&params);
		world().kit->addDrum(added);
		added->setupAsSample(&params);
		added->hosted_.set(hosted::Kind::DRUM);
		added->setSynthMode(SynthMode::FM, currentSong);
		added->drumName = name;
		int32_t const at = world().kit_clip->noteRows.getNumElements();
		NoteRow* const row = world().kit_clip->noteRows.insertNoteRowAtIndex(at);
		CHECK(row != nullptr);
		char memory[MODEL_STACK_MAX_SIZE];
		auto* const stack = setupModelStackWithSong(memory, currentSong)->addTimelineCounter(world().kit_clip);
		row->setDrum(added, world().kit, stack->addNoteRow(at, row), nullptr, &params);
		return added;
	}
	void press(int drum, int key = 0) {
		ask(command_path::SelectDrum{.track = collected().currentTrack, .drum = drum, .key = key});
		runTheTask();
	}
	void letGo(int key = 0) {
		ask(command_path::LetGoDrum{key});
		runTheTask();
	}
	NoteRow* rowOf(Drum* its) { return world().kit_clip->getNoteRowForDrum(its); }
	void note(Drum* its) {
		char memory[MODEL_STACK_MAX_SIZE];
		int32_t index = 0;
		NoteRow* const row = world().kit_clip->getNoteRowForDrum(its, &index);
		auto* const stack = setupModelStackWithSong(memory, currentSong)->addTimelineCounter(world().kit_clip);
		row->attemptNoteAdd(0, 6, 100, kNumProbabilityValues, Iterance{}, 0, stack->addNoteRow(index, row), nullptr);
		CHECK_FALSE(row->hasNoNotes());
	}
};
/// Whether a drum has a note that hasn't been let go: DRUM itself rings out by its own time.
bool held(SoundDrum* drum) {
	return drum->getArp()->hasAnyInputNotesActive();
}
} // namespace

TEST_GROUP(DrumKeys){};

// The keys are told the clip's rows from the bottom that have a drum, by name, and which is selected; none with Affect
// Entire on, nor for a track that is no kit.
TEST(DrumKeys, TheKitsDrumsAreToldInTheirRowsOrder) {
	KitWorld kit;
	kit.add("SNARE");
	SoundDrum* const longest = kit.add("THE LONGEST NAME OF ALL 12");
	engine_status::KitDrums const drums = collected().drums;
	CHECK_EQUAL(3, int(drums.count));
	CHECK_EQUAL(0, int(drums.selected));
	STRCMP_EQUAL("KICK", drums.names[0]);
	STRCMP_EQUAL("SNARE", drums.names[1]);
	STRCMP_EQUAL("THE LONGEST 12", drums.names[2]);
	kit.world().kit->selectedDrum = longest;
	CHECK_EQUAL(2, int(collected().drums.selected));
	kit.world().kit->selectedDrum = nullptr;
	CHECK_EQUAL(-1, int(collected().drums.selected));
	kit.world().kit_clip->affectEntire = true;
	CHECK_EQUAL(0, int(collected().drums.count));
	kit.world().kit_clip->affectEntire = false;
	currentSong->setCurrentClip(kit.world().synth_clip);
	CHECK_EQUAL(0, int(collected().drums.count));
}

// Stopped, a key selects its drum and sounds it for as long as it is held; two keys sound two drums. A drum that isn't
// there, or another track's, is nobody's.
TEST(DrumKeys, StoppedAKeySelectsAndSoundsItsDrumWhileHeld) {
	KitWorld kit;
	SoundDrum* const snare = kit.add("SNARE");
	SoundDrum* const hat = kit.add("HAT");
	kit.press(1);
	CHECK(kit.world().kit->selectedDrum == snare);
	STRCMP_EQUAL("SNARE", kit.device().soundName);
	CHECK(held(snare));
	CHECK_FALSE(held(kit.drum));
	kit.press(2, 1);
	CHECK(held(snare));
	CHECK(held(hat));
	kit.letGo(0);
	CHECK_FALSE(held(snare));
	CHECK(held(hat));
	kit.letGo(1);
	CHECK_FALSE(held(hat));
	CHECK(kit.world().kit->selectedDrum == hat);
	kit.press(3);
	ask(command_path::SelectDrum{.track = collected().currentTrack + 1, .drum = 0, .key = 0});
	runTheTask();
	CHECK(kit.world().kit->selectedDrum == hat);
	kit.letGo(5); // a key that sounds nothing
}

// Playing, a key only selects: the drum is heard in the beat. Unless it can't be: no notes in this clip, or its row muted.
TEST(DrumKeys, PlayingAKeySoundsOnlyADrumTheBeatDoesnt) {
	KitWorld kit;
	SoundDrum* const snare = kit.add("SNARE");
	SoundDrum* const hat = kit.add("HAT");
	kit.note(snare);
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	CHECK(playbackHandler.playbackState != 0);
	bool const before = held(snare);
	kit.press(1);
	CHECK(kit.world().kit->selectedDrum == snare);
	CHECK(before == held(snare));
	kit.letGo();
	CHECK(before == held(snare)); // nor does its release end the beat's own note
	kit.press(2);
	CHECK(held(hat));
	kit.letGo();
	CHECK_FALSE(held(hat));
	playbackHandler.endPlayback();
	snare->killAllVoices();
	kit.rowOf(snare)->muted = true;
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	CHECK_FALSE(held(snare));
	kit.press(1);
	CHECK(held(snare));
	kit.letGo();
	CHECK_FALSE(held(snare));
	playbackHandler.endPlayback();
}

// With Record on, playing, a key's sound writes no note, no undo step, and leaves no mark that would lengthen a row's last note
// when the recording ends.
TEST(DrumKeys, AKeysSoundIsNeverRecorded) {
	KitWorld kit;
	SoundDrum* const hat = kit.add("HAT");
	SoundDrum* const muted = kit.add("MUTED");
	kit.note(muted);
	kit.rowOf(muted)->muted = true;
	kit.world().kit_clip->armedForRecording = true;
	playbackHandler.recording = RecordingMode::NORMAL;
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	currentSong->setCurrentClip(kit.world().kit_clip); // the start of a recording goes to a clip that records
	actionLogger.deleteAllLogs(); // the recording's own step
	kit.press(1);
	CHECK(held(hat));
	CHECK_FALSE(hat->auditioned);
	kit.press(2, 1);
	CHECK(held(muted));
	CHECK_FALSE(muted->auditioned);
	kit.letGo(0);
	kit.letGo(1);
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	CHECK(kit.rowOf(hat)->hasNoNotes());
	CHECK_EQUAL(1, kit.rowOf(muted)->notes.getNumElements());
	CHECK_EQUAL(6, kit.rowOf(muted)->notes.getElement(0)->length);
}

// Delete and the drum's own key: every live control and every setting of the drum back, as one undo step, while playing
// too; undone and redone it goes from the one sound to the other whole. The other drums stay as they are.
TEST(DrumKeys, AWholeDrumIsPutBackInOneUndoStep) {
	KitWorld kit;
	SoundDrum* const snare = kit.add("SNARE");
	snare->hosted_.setSetting(0, kWave, 2);
	engine_status::Device const loaded = kit.device();
	auto const reset = [&] {
		engine_status::Status const status = collected();
		ask(command_path::ResetDrum{.track = status.currentTrack, .engine = status.device.engine});
		runTheTask();
	};
	reset(); // nothing to put back: no step
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	kit.turn(0, 0, 30);
	{
		StepHeldIn const held(kit.world().kit_clip);
		kit.turn(0, 1, -30); // DROP automated
	}
	kit.turn(kShape, kWave, 24);
	kit.turn(kTrim, kLevel, -30);
	playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
	engine_status::Device const own = kit.device(); // playing: an automated control is where it is now
	CHECK(own.controls[1].state == SettingState::automated);
	reset();
	CHECK(same(loaded, kit.device()));
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL(2, kit.setting(kShape, kWave));
	CHECK(kit.device().controls[1].state == SettingState::automated);
	CHECK(kit.device().controls[0].state == SettingState::set);
	CHECK(actionLogger.revert(AFTER, false, false));
	CHECK(same(loaded, kit.device()));
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(same(own, kit.device()));
	playbackHandler.endPlayback();
	CHECK_EQUAL(2, snare->hosted_.setting(0, kWave));
}

// The same for an engine with more pages than DRUM (RXL has three): something set on each of them, on the last alone too.
TEST(DrumKeys, AWholeDrumOfAnEngineWithThreePagesIsPutBack) {
	KitWorld kit;
	kit.drum->hosted_.set(hosted::Kind::RXL);
	CHECK_TRUE(kit.drum->hosted_);
	engine_status::Device const loaded = kit.device();
	CHECK_EQUAL(3, int(loaded.settingPages));
	auto const reset = [&] {
		engine_status::Status const status = collected();
		ask(command_path::ResetDrum{.track = status.currentTrack, .engine = status.device.engine});
		runTheTask();
	};
	/// Another value for the page's first setting, straight in the sound: which are idle is the preset's
	auto const change = [&](int32_t page) {
		int32_t place = 0;
		while (kit.drum->hosted_.settingInfo(page, place).name[0] == 0) {
			place++;
		}
		CHECK(kit.drum->hosted_.setSetting(page, place, kit.drum->hosted_.setting(page, place) == 0 ? 1 : 0));
	};
	for (int32_t page = 0; page < 3; page++) {
		change(page);
	}
	kit.turn(0, 0, 30);
	engine_status::Device const own = kit.device();
	CHECK_FALSE(same(loaded, own));
	reset();
	CHECK(same(loaded, kit.device()));
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK(same(own, kit.device()));
	CHECK(actionLogger.revert(AFTER, false, false));
	CHECK(same(loaded, kit.device()));
	change(2);
	reset();
	CHECK(same(loaded, kit.device()));
}

// An undo step of a sound that has gone does nothing to another that was given its memory: told apart by the slot's number.
TEST(DrumKeys, EverySlotHasANumberOfItsOwn) {
	uint32_t first = 0;
	alignas(hosted::Slot) std::byte memory[sizeof(hosted::Slot)];
	{
		auto* const slot = new (memory) hosted::Slot;
		first = slot->serial();
		slot->~Slot();
	}
	auto* const again = new (memory) hosted::Slot;
	CHECK(again->serial() != first);
	again->~Slot();
}

// --- The song's compressor on the Device page (docs/ux/push-song-compressor.md, ../firmware/song_compressor_engine.h) ---
namespace {
using command_path::SongControl;
struct SongWorld : MixWorld {
	SongWorld() { currentSong->setCurrentClip(world().synth_clip); } // playback starts with one
	RMSFeedbackCompressor& compressor() { return currentSong->globalEffectable.compressor; }
	engine_status::SongPage page() { return collected().songPage; }
	engine_status::DeviceControl control(SongControl which) { return page().controls[int(which)]; }
	void turn(SongControl which, int steps) {
		ask(command_path::TurnSong{.control = which, .steps = steps});
		runTheTask();
	}
	void reset(SongControl which) {
		ask(command_path::ResetSong{which});
		runTheTask();
	}
	/// The six values as the firmware has them.
	std::array<int32_t, 6> values() {
		RMSFeedbackCompressor& c = compressor();
		return {c.getThreshold(), c.getRatio(), c.getAttack(), c.getRelease(), c.getSidechain(), c.getBlend()};
	}
};
} // namespace

TEST_GROUP(SongCompressor){};

// A new song's compressor is off: THRESH says so, the four that then do nothing say why, and THRESH and BLEND wait for a
// turn. Every knob is where the song has it, in the firmware's own units.
TEST(SongCompressor, ANewSongsIsOffAndSaysWhy) {
	SongWorld song;
	engine_status::SongPage const page = song.page();
	char const* const names[6] = {"THRESH", "RATIO", "ATTACK", "RELEASE", "SC HPF", "BLEND"};
	char const* const texts[6] = {"OFF", "4.0:1", "1.3 ms", "54 ms", "OFF", "100 %"};
	int const positions[6] = {0, 64, 5, 5, 0, 128};
	for (int i = 0; i < 6; i++) {
		STRCMP_EQUAL(names[i], page.controls[i].name);
		STRCMP_EQUAL(texts[i], page.controls[i].text);
		CHECK_EQUAL(positions[i], int(page.controls[i].position));
		CHECK(page.controls[i].state == SettingState::unset);
		CHECK_EQUAL(i >= 1 && i <= 4, page.controls[i].idle);
		STRCMP_EQUAL(i >= 1 && i <= 4 ? "NO THRESH" : "", page.controls[i].why);
	}
	STRCMP_EQUAL("NO THRESH", page.off);
	CHECK_FALSE(page.masterGlue);
	CHECK_FALSE(page.stepHeld);
	auto const before = song.values();
	song.turn(SongControl::ratio, 30); // it would do nothing: it isn't turned
	CHECK(song.values() == before);
}

// A turn goes to the song's compressor, also with the song's Affect Entire off, two positions every three steps, to the
// ends exactly; but RATIO stops one short of its end, where the firmware divides by zero.
TEST(SongCompressor, ATurnGoesToTheEndsAndRatioStopsShort) {
	SongWorld song;
	bool const affected = currentSong->affectEntire;
	currentSong->affectEntire = false;
	song.turn(SongControl::threshold, 57);
	CHECK_EQUAL(38 << 24, song.compressor().getThreshold());
	STRCMP_EQUAL("14", song.control(SongControl::threshold).text);
	CHECK(song.control(SongControl::threshold).state == SettingState::set);
	CHECK_EQUAL(0, int(song.control(SongControl::threshold).preset));
	STRCMP_EQUAL("", song.page().off);
	CHECK_FALSE(song.control(SongControl::ratio).idle);
	for (SongControl const which : {SongControl::threshold, SongControl::ratio, SongControl::attack, SongControl::release,
	                                SongControl::sidechainHpf, SongControl::blend}) {
		song.turn(which, 400);
	}
	CHECK((song.values() == std::array<int32_t, 6>{ONE_Q31, 127 << 24, ONE_Q31, ONE_Q31, ONE_Q31, ONE_Q31}));
	char const* const most[6] = {"50", "256:1", "64.4 ms", "369 ms", "104 Hz", "100 %"};
	for (int i = 0; i < 6; i++) {
		STRCMP_EQUAL(most[i], song.page().controls[i].text);
	}
	CHECK(std::isfinite(song.compressor().getRatioForDisplay()));
	song.compressor().setRatio(ONE_Q31); // a gold knob of the Deluge gets there
	STRCMP_EQUAL("INF:1", song.control(SongControl::ratio).text);
	song.turn(SongControl::ratio, 30);
	CHECK_EQUAL(ONE_Q31, song.compressor().getRatio()); // up from the end is not down
	song.turn(SongControl::ratio, -3);
	CHECK_EQUAL(126 << 24, song.compressor().getRatio());
	song.turn(SongControl::attack, -400);
	STRCMP_EQUAL("0.5 ms", song.control(SongControl::attack).text);
	song.turn(SongControl::sidechainHpf, -400);
	song.turn(SongControl::sidechainHpf, 2);
	STRCMP_EQUAL("1 Hz", song.control(SongControl::sidechainHpf).text); // not 0: it is on
	currentSong->affectEntire = affected;
}

// With THRESH and BLEND both at 0 each can still be turned up, so no song is locked out.
TEST(SongCompressor, BothAtZeroCanBeTurnedUpAgain) {
	SongWorld song;
	song.compressor().setBlend(0);
	STRCMP_EQUAL("NO BLEND", song.page().off);
	STRCMP_EQUAL("0 %", song.control(SongControl::blend).text);
	song.turn(SongControl::threshold, 30);
	CHECK_EQUAL(20 << 24, song.compressor().getThreshold());
	STRCMP_EQUAL("NO BLEND", song.control(SongControl::ratio).why);
	song.turn(SongControl::blend, 2);
	STRCMP_EQUAL("1 %", song.control(SongControl::blend).text);
	STRCMP_EQUAL("", song.page().off);
	CHECK_FALSE(song.control(SongControl::ratio).idle);
}

// The turns of one touch are one undo step, a new touch another; a turn is work a save would keep, and an undo of all of it
// is none. Playing or stopped.
TEST(SongCompressor, ATouchIsAnUndoStepAndUnsavedWork) {
	for (bool const playing : {false, true}) {
		SongWorld song;
		song.compressor().setThreshold(0x12345678); // no whole position: as an older song may have it
		command_path::songIsUp();
		song_changes::Song const saved = song_changes::now();
		auto const first = song.values();
		if (playing) {
			playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
		}
		song.turn(SongControl::threshold, 6);
		song.turn(SongControl::threshold, 6);
		song.turn(SongControl::ratio, -9);
		auto const second = song.values();
		CHECK_EQUAL((0x12 + 8) << 24, second[0]);
		CHECK_EQUAL(58 << 24, second[1]);
		ask(command_path::NewEdit{});
		song.turn(SongControl::blend, -30);
		auto const third = song.values();
		CHECK(actionLogger.revert(BEFORE, false, false));
		CHECK(song.values() == second);
		if (!playing) {
			CHECK(song_changes::now().work != saved.work);
		}
		CHECK(actionLogger.revert(BEFORE, false, false));
		CHECK(song.values() == first);
		CHECK(actionLogger.revert(AFTER, false, false));
		CHECK(actionLogger.revert(AFTER, false, false));
		CHECK(song.values() == third);
		CHECK(actionLogger.revert(BEFORE, false, false));
		CHECK(actionLogger.revert(BEFORE, false, false));
		if (playing) {
			playbackHandler.endPlayback();
		}
		else {
			CHECK(song_changes::now().work == saved.work);
		}
	}
}

// Delete and a touch: the loaded value again to the bit, in one step of its own; and a turn back to the loaded position is
// the loaded value too, so nothing is marked as changed that isn't.
TEST(SongCompressor, AKnobIsPutBackAsTheSongWasLoaded) {
	SongWorld song;
	song.compressor().setThreshold(0x12345678);
	command_path::songIsUp();
	CHECK(song.control(SongControl::threshold).state == SettingState::unset);
	song.reset(SongControl::threshold); // nothing to put back: no step
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	song.turn(SongControl::threshold, 9);
	CHECK(song.control(SongControl::threshold).state == SettingState::set);
	CHECK_EQUAL(0x12, int(song.control(SongControl::threshold).preset));
	song.reset(SongControl::threshold);
	CHECK_EQUAL(0x12345678, song.compressor().getThreshold());
	CHECK(actionLogger.revert(BEFORE, false, false));
	CHECK_EQUAL((0x12 + 6) << 24, song.compressor().getThreshold());
	song.turn(SongControl::threshold, -9);
	CHECK_EQUAL(0x12345678, song.compressor().getThreshold());
	CHECK(song.control(SongControl::threshold).state == SettingState::unset);
}

// A step held turns nothing of the song and puts nothing back; the page is told. With a clip's view up the gold knobs are
// the clip's, and the page is told that too.
TEST(SongCompressor, AHeldStepTurnsNothingOfTheSong) {
	SongWorld song;
	song.turn(SongControl::threshold, 30);
	auto const before = song.values();
	{
		StepHeldIn const held(song.world().synth_clip);
		CHECK(song.page().stepHeld);
		song.turn(SongControl::threshold, 30);
		song.reset(SongControl::threshold);
	}
	CHECK(song.values() == before);
	CHECK_FALSE(song.page().stepHeld);
	RootUI* const shown = getRootUI();
	deluge::gui::setRootUILowLevel(&sessionView);
	CHECK_FALSE(song.page().clipView);
	CHECK(song.page().whose != engine_status::Device::Whose::none);
	deluge::gui::setRootUILowLevel(&instrumentClipView);
	CHECK(song.page().clipView);
	song.turn(SongControl::threshold, 3); // turned with a clip open
	CHECK_EQUAL(22 << 24, song.compressor().getThreshold());
	deluge::gui::setRootUILowLevel(shown);
}

// What is told is what is taken off: a loud sine comes out that much less loud than a faint one, which is under the
// threshold, in dB. Read as the firmware's comment has it, it would be less than half. The song's own gain is the same for
// both, and at these levels its soft limit hardly bends either.
TEST(SongCompressor, TheReductionToldIsTheReductionHeard) {
	SongWorld song;
	RMSFeedbackCompressor& compressor = song.compressor();
	compressor.setThreshold(20 << 24);
	compressor.setAttack(0);
	auto const gain = [&](double amplitude) { // dB, once it has settled
		compressor.reset();
		double in = 0, out = 0;
		for (int block = 0; block < 700; block++) {
			std::array<StereoSample, 64> buffer;
			for (size_t i = 0; i < buffer.size(); i++) {
				double const x = amplitude * std::sin(2 * 3.14159265358979 * 441 * double(block * 64 + int(i)) / 44100);
				buffer[i].l = buffer[i].r = q31_t(x);
				in += block >= 600 ? x * x : 0;
			}
			compressor.render(buffer, 1 << 27, 1 << 27, 1 << 24);
			for (StereoSample const& sample : buffer) {
				out += block >= 600 ? double(sample.l) * sample.l : 0;
			}
		}
		return 10 * std::log10(out / in);
	};
	double const faint = gain(1 << 16);
	CHECK_EQUAL(0, int(compressor.gainReduction));
	double const loud = gain(1 << 24);
	CHECK(compressor.gainReduction > 0);
	command_path::poll();
	double const told = song.page().reduction / 10.0;
	printf("taken off: told %.1f dB, heard %.2f dB\n", told, faint - loud);
	CHECK(faint - loud > 2);
	DOUBLES_EQUAL(faint - loud, told, 0.7); // the firmware's number has steps of 0.54 dB, cut off
	compressor.gainReduction = 0;
}

// Another song's six are its own loaded ones: nothing of the last one's marks stays, and none of its undo steps.
TEST(SongCompressor, AfterASongIsLoadedNothingIsMarked) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	char const* const path = "SONGS/GLUE.XML";
	std::array<int32_t, 6> saved{};
	{
		SongWorld song;
		song.compressor().setAttack(0x1234567);
		song.compressor().setSidechain(0x7654321);
		song.turn(SongControl::threshold, 57);
		song.turn(SongControl::ratio, -30);
		song.turn(SongControl::blend, -30);
		CHECK(song.control(SongControl::blend).state == SettingState::set);
		saved = song.values();
		f_unlink(path);
		CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
		currentSong->writeToFile();
		CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n",
		                                            "\n</song>\n")
		      == Error::NONE);
	}
	command_path::install();
	currentSong->setSongFullPath(path);
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
	command_path::poll();
	engine_status::SongPage const page = collected().songPage; // looked at, which changes nothing
	RMSFeedbackCompressor& loaded = currentSong->globalEffectable.compressor;
	CHECK((saved
	       == std::array<int32_t, 6>{loaded.getThreshold(), loaded.getRatio(), loaded.getAttack(), loaded.getRelease(),
	                                 loaded.getSidechain(), loaded.getBlend()}));
	for (engine_status::DeviceControl const& control : page.controls) {
		CHECK(control.state == SettingState::unset);
	}
	STRCMP_EQUAL("14", page.controls[0].text);
	CHECK_FALSE(actionLogger.revert(BEFORE, false, false));
	command_path::uninstall();
	f_unlink(path);
}
