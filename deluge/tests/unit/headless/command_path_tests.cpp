// The Command path (command_path_engine.h) in the running firmware: what the Push 2 sends through the surface link, the
// Command path's task on the firmware's own scheduler beside the firmware's own tasks, and what became of the song. When a
// command runs is tested here; what each one does, in mix_command_tests.cpp. Needs the card's song (HEADLESS_CARD), which
// opens in clip view on a synth clip.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "command_times.h"
#include "engine_status.h"
#include "headless_song.h"
#include "hid/buttons.h"
#include "model/settings/runtime_feature_settings.h"
#include "host_main.h"
#include "gui/ui/ui.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/led/pad_leds.h"
#include "mix_command_engine.h"
#include "model/clip/instrument_clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "model/clip/clip_instance.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "note_repeat_engine.h"
#include "serial_ports.h"
#include "push_mix_page.h"
#include "simulated_time.h"
#include "push_on_link.h"
#include "extern.h"
#include <cstdlib>
#include <memory>
#include <optional>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
constexpr uint8_t kFirstStep = 36; ///< The Push 2's note for the Deluge's pad (0, 0)
constexpr uint8_t kMix = 112;
constexpr uint8_t kMute = 60;
constexpr uint8_t kShift = 49;
constexpr uint8_t kFirstTrackEncoder = 71;
} // namespace

TEST_GROUP(CommandPath) {
	std::unique_ptr<PushOnLink> link;
	/// The scheduler's clock moves only as it idles, so the order of what its tasks do is the same on a slow machine. No card
	/// takes periods: nothing plays aloud here.
	std::optional<SimulatedTime> time;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0); // The scheduler's tasks, which simulated time needs there
		time.emplace([] {});
		link = std::make_unique<PushOnLink>();
		note_repeat::install(); // As deluq has it: its task reads pads too
		command_path::install();
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		command_path::uninstall();
		note_repeat::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices(); // Never rendered, so never over; and the count of starts, for the tests after
		AudioEngine::voices_started_this_render = 0;
	}

	/// Plays what waits on the link and runs the firmware a while, the samples counted on as the card would.
	void runFirmware(int slices = 10) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441 * 2;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	/// The card's song in its synth clip's view, with the Mix page on the Push 2.
	void openClipView() {
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		runFirmware();
		CHECK(getRootUI() == &instrumentClipView);
		if (!link->mixShown()) {
			link->fromPush({0xB0, kMix, 127});
			link->fromPush({0xB0, kMix, 0});
		}
		runFirmware(2);
	}
	/// The clip's track's strip on the Mix page.
	static int strip() {
		engine_status::Status status{};
		engine_status::collect(status);
		for (int column = 0; column < status.gridCount; column++) {
			if (status.grid[column] == status.currentTrack) {
				return column - status.gridScroll;
			}
		}
		FAIL("the clip's track isn't in the grid");
		return -1;
	}
	void turnVolume(int steps) {
		link->fromPush({0xB0, uint8_t(kFirstTrackEncoder + strip()), uint8_t(steps < 0 ? 128 + steps : steps)});
	}
	static int volume() { return mix_command::knobPosition(command_path::Param::volume, getCurrentClip()->output).value(); }
	static bool volumeAutomated() {
		char memory[MODEL_STACK_MAX_SIZE];
		return mix_command::parameterOf(command_path::Param::volume, memory, getCurrentClip()->output)->autoParam->isAutomated();
	}
};

// A step held and the track's volume turned at once: the turn is the step's, which gets automation, and not the whole
// track's, wherever the firmware's scheduler stands among its tasks: the turn waits until the firmware has read the pad's
// press. Before the Command path it overtook the press at some phases, and turned the whole track down.
TEST(CommandPath, ATurnRightAfterAStepIsPressedIsTheStepsAtEveryPhase) {
	if (!ready) {
		return;
	}
	int steps = 0;
	for (int i = 0; i < 20; i++) {
		openClipView();
		CHECK_FALSE(volumeAutomated());
		time->run(0.0005 * (i + 1));
		link->fromPush({0x90, kFirstStep, 100});
		turnVolume(-30);
		link->pump();
		time->run(0.06);
		steps += volumeAutomated();
		link->fromPush({0x80, kFirstStep, 0});
		runFirmware(3);
	}
	CHECK_EQUAL(20, steps);
}

// Let go at once too, all in one pump: the firmware reads the release 5 ms after the press at the earliest, and the turn is
// done between them.
TEST(CommandPath, ATurnBetweenAStepsPressAndItsReleaseIsTheStepsAtEveryPhase) {
	if (!ready) {
		return;
	}
	int steps = 0;
	for (int i = 0; i < 20; i++) {
		openClipView();
		time->run(0.0005 * (i + 1));
		link->fromPush({0x90, kFirstStep, 100});
		turnVolume(-30);
		link->fromPush({0x80, kFirstStep, 0});
		link->pump();
		time->run(0.06);
		steps += volumeAutomated();
		runFirmware(3);
	}
	CHECK_EQUAL(20, steps);
}

// A volume turned while a song loads is forgotten: the new song starts as it was saved. With nothing playing the firmware
// deletes the old song first, and here the new one is then at its very address (6 times of 6, 2026-12-24), so that the
// address is the same says nothing. Several loads, since where a song goes is the allocator's choice.
TEST(CommandPath, AVolumeTurnedWhileASongLoadsIsForgotten) {
	if (!ready) {
		return;
	}
	openClipView();
	int const saved = volume();
	for (int i = 0; i < 6; i++) {
		turnVolume(-30);
		link->pump();
		CHECK_EQUAL(saved, volume()); // not yet: the task hasn't run
		loadHeadlessSong();
		runFirmware();
		CHECK_EQUAL(saved, volume());
	}
	turnVolume(-30); // and on the new song turns count
	runFirmware();
	CHECK_EQUAL(saved - 20, volume());
}

// The card busy for a moment, the song staying as it is (a save): what was turned meanwhile, however often, is done once
// it is free, in one go. Two of 15 steps down are 20 positions.
TEST(CommandPath, AVolumeTurnedWhileTheCardIsBusyGoesStraightThereAfter) {
	if (!ready) {
		return;
	}
	openClipView();
	int const before = volume();
	sdRoutineLock = true;
	for (int i = 0; i < 2; i++) {
		turnVolume(-15);
		link->pump();
		time->run(0.02);
		int const meanwhile = volume();
		if (meanwhile != before) {
			sdRoutineLock = false;
		}
		CHECK_EQUAL(before, meanwhile);
	}
	sdRoutineLock = false;
	command_path::poll();
	CHECK_EQUAL(before - 20, volume());
}

// Each command is timed, for the engine's status line.
TEST(CommandPath, HowLongACommandHeldTheThreadIsCounted) {
	if (!ready) {
		return;
	}
	openClipView();
	auto const before = command_times::times;
	turnVolume(-3);
	link->pump();
	command_path::poll();
	auto const since = [&before](command_times::What what) {
		return command_times::times[size_t(what)].count - before[size_t(what)].count;
	};
	CHECK_EQUAL(1u, since(command_times::What::volume));
	CHECK_EQUAL(1u, since(command_times::What::run));
	CHECK(command_times::times[size_t(command_times::What::run)].seconds
	      > before[size_t(command_times::What::run)].seconds);
}

namespace {
constexpr uint8_t kFirstLowerKey = 20;
} // namespace

// A key under the display on the Mix page selects the track over it: its clip becomes the song's current one, and the clip
// view that is up shows it, scrolled within it. The card's song has two synth tracks with a clip each.
TEST(CommandPath, ALowerKeySelectsItsTrackAndTheClipViewFollows) {
	if (!ready) {
		return;
	}
	openClipView();
	Clip* const first = getCurrentClip();
	int const firstStrip = strip();
	engine_status::Status status{};
	engine_status::collect(status);
	CHECK(status.gridCount >= 2);
	int const other = firstStrip == 0 ? 1 : 0;
	link->engine(status);
	runFirmware(2); // the firmware says a track can be selected
	currentSong->xScroll[NAVIGATION_CLIP] = 1 << 20; // far past any clip's end
	link->fromPush({0xB0, uint8_t(kFirstLowerKey + other), 127});
	link->fromPush({0xB0, uint8_t(kFirstLowerKey + other), 0});
	runFirmware(3);
	CHECK(getCurrentClip() != first);
	CHECK_EQUAL(other, strip());
	CHECK_EQUAL(0, currentSong->xScroll[NAVIGATION_CLIP]);
	CHECK(getRootUI() == &instrumentClipView);
	POINTERS_EQUAL(getCurrentClip(), view.activeModControllableModelStack.getTimelineCounterAllowNull());
	// In Session only the song's current clip changes
	changeRootUI(&sessionView);
	runFirmware(3);
	engine_status::collect(status);
	link->engine(status);
	link->fromPush({0xB0, uint8_t(kFirstLowerKey + firstStrip), 127});
	link->fromPush({0xB0, uint8_t(kFirstLowerKey + firstStrip), 0});
	runFirmware(3);
	POINTERS_EQUAL(first, getCurrentClip());
	CHECK(getRootUI() == &sessionView);
}

// A step pressed right after a track's key is that track's, at every phase of the scheduler: the press waits until the
// track is selected.
TEST(CommandPath, APadRightAfterATracksKeyIsThatTracksAtEveryPhase) {
	if (!ready) {
		return;
	}
	int wrong = 0;
	for (int i = 0; i < 20; i++) {
		openClipView();
		Clip* const first = getCurrentClip();
		int const other = strip() == 0 ? 1 : 0;
		engine_status::Status status{};
		engine_status::collect(status);
		link->engine(status);
		runFirmware(2);
		time->run(0.0005 * (i + 1));
		link->fromPush({0xB0, uint8_t(kFirstLowerKey + other), 127});
		link->fromPush({0xB0, uint8_t(kFirstLowerKey + other), 0});
		link->fromPush({0x90, kFirstStep, 100});
		for (int pump = 0; pump < 20; pump++) {
			link->pump();
			time->run(0.005);
		}
		// The step held is the clip's that the gold knobs are on
		wrong += getCurrentClip() == first || view.modLength == 0
		         || view.activeModControllableModelStack.getTimelineCounterAllowNull() != getCurrentClip();
		link->fromPush({0x80, kFirstStep, 0});
		runFirmware(3);
	}
	CHECK_EQUAL(0, wrong);
}

// With a pad held no track can be selected, which the firmware says once the hold has lasted: the keys go dark then. Not at a
// tap, or they would blink at every pad. With a menu open they are dark at once.
TEST(CommandPath, TheFirmwareSaysWhenNoTrackCanBeSelected) {
	if (!ready) {
		return;
	}
	openClipView();
	runFirmware(2);
	CHECK_TRUE(command_path::says().selects);
	link->fromPush({0x90, kFirstStep, 100});
	runFirmware(5);
	CHECK_TRUE(command_path::says().selects);
	runFirmware(40);
	CHECK_FALSE(command_path::says().selects);
	link->fromPush({0x80, kFirstStep, 0});
	runFirmware(5);
	CHECK_TRUE(command_path::says().selects);
	CHECK(openUI(&loadSongUI));
	runFirmware(2);
	bool const inMenu = command_path::says().selects;
	loadSongUI.close();
	CHECK_FALSE(inMenu);
}

namespace {
using What = command_path::SwitchTrack::What;
Clip* clipOf(int column) {
	engine_status::Status status{};
	engine_status::collect(status);
	Output* output = currentSong->firstOutput;
	for (int i = 0; i < status.grid[column]; i++) {
		output = output->next;
	}
	return output->getActiveClip();
}
void ask(command_path::Command const& command) {
	auto& commands = command_path::queue();
	CHECK(commands.post(command, commands.song(), serial_ports::picBytesRead()));
}
void switchNow(int strip, What what) {
	ask(command_path::SwitchTrack{.window = 0, .strip = strip, .what = what});
	command_path::poll();
}
} // namespace

// Mute in Session is the Deluge's: the track's clip is switched off, as Shift and its status pad do it, so at once and not
// at the end of the loop, and on again likewise. Stopped or playing.
TEST(CommandPath, MuteSwitchesATracksClipOffAndOnAtOnce) {
	if (!ready) {
		return;
	}
	openClipView();
	Clip* const clip = clipOf(0);
	Clip* const other = clipOf(1);
	for (bool playing : {false, true}) {
		if (playing) {
			playbackHandler.setupPlaybackUsingInternalClock();
			time->run(0.02);
			CHECK(currentPlaybackMode == &session);
		}
		CHECK_TRUE(clip->activeIfNoSolo);
		switchNow(0, What::mute);
		bool const off = !clip->activeIfNoSolo && clip->armState == ArmState::OFF;
		bool const otherOn = other->activeIfNoSolo;
		switchNow(0, What::mute);
		bool const on = clip->activeIfNoSolo && clip->armState == ArmState::OFF;
		if (playing) {
			playbackHandler.endPlayback();
		}
		CHECK_TRUE(off);
		CHECK_TRUE(otherOn);
		CHECK_TRUE(on);
	}
}

// Solo in Session, at once too: the song then plays that clip alone, and all as before after. Mute on a soloed track ends
// the solo, as on the Deluge, and leaves the track on.
TEST(CommandPath, SoloPlaysATrackAloneAndMuteOnItEndsThat) {
	if (!ready) {
		return;
	}
	openClipView();
	Clip* const clip = clipOf(0);
	Clip* const other = clipOf(1);
	playbackHandler.setupPlaybackUsingInternalClock();
	time->run(0.02);
	switchNow(0, What::solo);
	bool const alone = currentSong->isClipActive(clip) && !currentSong->isClipActive(other);
	switchNow(0, What::solo);
	bool const both = currentSong->isClipActive(clip) && currentSong->isClipActive(other);
	switchNow(0, What::solo);
	switchNow(0, What::mute);
	bool const after = currentSong->isClipActive(clip) && currentSong->isClipActive(other);
	playbackHandler.endPlayback();
	CHECK_TRUE(alone);
	CHECK_TRUE(both);
	CHECK_TRUE(after);
}

// A mute pressed while the card is busy comes as soon as it is free (Eric, 2026-12-24); one pressed while a song loads is
// forgotten.
TEST(CommandPath, ALateMuteComesAsSoonAsItCanAndNotOnANewSong) {
	if (!ready) {
		return;
	}
	openClipView();
	Clip* const clip = clipOf(0);
	sdRoutineLock = true;
	switchNow(0, What::mute);
	bool const early = !clip->activeIfNoSolo;
	sdRoutineLock = false;
	command_path::poll();
	bool const then = !clip->activeIfNoSolo;
	CHECK_FALSE(early);
	CHECK_TRUE(then);
	ask(command_path::SwitchTrack{.window = 0, .strip = 0, .what = What::mute});
	loadHeadlessSong();
	runFirmware();
	CHECK_TRUE(clipOf(0)->activeIfNoSolo);
}

// The selected track, for a tap of Mute or Solo: the current clip's, whatever strip it is in, by the same code. With no
// clip worked on it is nobody's.
TEST(CommandPath, TheSelectedTrackIsSwitchedWhereverItIs) {
	if (!ready) {
		return;
	}
	openClipView();
	Clip* const before = currentSong->getCurrentClip();
	bool switched[2]{}, others = true;
	for (int const column : {0, 1}) {
		Clip* const clip = clipOf(column);
		Clip* const other = clipOf(1 - column);
		currentSong->setCurrentClip(clip);
		switchNow(command_path::SwitchTrack::kSelected, What::mute);
		switched[column] = !clip->activeIfNoSolo;
		others = others && other->activeIfNoSolo;
		switchNow(command_path::SwitchTrack::kSelected, What::mute);
		switched[column] = switched[column] && clip->activeIfNoSolo;
		switchNow(command_path::SwitchTrack::kSelected, What::solo);
		switched[column] = switched[column] && clip->soloingInSessionMode;
		switchNow(command_path::SwitchTrack::kSelected, What::solo);
		switched[column] = switched[column] && !clip->soloingInSessionMode;
	}
	currentSong->setCurrentClip(before);
	CHECK_TRUE(switched[0]);
	CHECK_TRUE(switched[1]);
	CHECK_TRUE(others);
}

// In the Arranger the track itself is muted or soloed, as its status pad there does it, playing or not, whatever view is
// up; the view's own state is as it was. Soloed, a mute ends the solo first.
TEST(CommandPath, InTheArrangerMuteAndSoloAreTheTracks) {
	if (!ready) {
		return;
	}
	openClipView();
	Output* const track = clipOf(0)->output;
	Output* const other = clipOf(1)->output;
	for (Output* output : {track, other}) {
		Clip* const clip = output->getActiveClip();
		ClipInstance* const instance = output->clipInstances.getElement(output->clipInstances.insertAtKey(0));
		instance->clip = clip;
		instance->length = 64 * clip->loopLength;
	}
	PlaybackMode* const mode = currentPlaybackMode;
	Output* const onRow = deluge::gui::arrangerView.outputsOnScreen[0];
	for (bool playing : {false, true}) {
		currentPlaybackMode = &arrangement;
		currentSong->lastClipInstanceEnteredStartPos = 0;
		if (playing) {
			changeRootUI(&deluge::gui::arrangerView);
			playbackHandler.setupPlaybackUsingInternalClock();
			time->run(0.02);
			CHECK_TRUE(arrangement.hasPlaybackActive());
			CHECK_TRUE(track->getActiveClip()->activeIfNoSolo);
		}
		auto const sounds = [playing, &track](bool expected) {
			return !playing || track->getActiveClip()->activeIfNoSolo == expected;
		};
		switchNow(0, What::mute);
		bool const muted = track->mutedInArrangementMode && !other->mutedInArrangementMode && sounds(false);
		switchNow(0, What::mute);
		bool const unmuted = !track->mutedInArrangementMode && sounds(true);
		switchNow(0, What::solo);
		bool const soloed = track->soloingInArrangementMode && currentSong->isOutputActiveInArrangement(track)
		                    && !currentSong->isOutputActiveInArrangement(other);
		switchNow(0, What::mute);
		bool const ended = !track->soloingInArrangementMode && !track->mutedInArrangementMode
		                   && currentSong->isOutputActiveInArrangement(other);
		if (playing) {
			playbackHandler.endPlayback();
		}
		currentPlaybackMode = mode;
		CHECK_TRUE(muted);
		CHECK_TRUE(unmuted);
		CHECK_TRUE(soloed);
		CHECK_TRUE(ended);
		CHECK_TRUE(isNoUIModeActive());
		if (!playing) {
			POINTERS_EQUAL(onRow, deluge::gui::arrangerView.outputsOnScreen[0]);
		}
	}
}

// With the arranger's loop (upstream's community feature) on, its lane has a row of the view's own, the one that the command
// borrows too: the track is muted all the same, and the loop stays on.
TEST(CommandPath, InTheArrangerMuteIsTheTracksWhereverTheLoopsLaneIs) {
	if (!ready) {
		return;
	}
	openClipView();
	Output* const track = clipOf(0)->output;
	PlaybackMode* const mode = currentPlaybackMode;
	int32_t const scroll = currentSong->arrangementYScroll;
	auto const was = runtimeFeatureSettings.get(RuntimeFeatureSettingType::EnableArrangerLoop);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::EnableArrangerLoop, RuntimeFeatureStateToggle::On);
	currentPlaybackMode = &arrangement;
	bool muted = true, unmuted = true;
	for (int32_t const lane : {0, 1, 7}) {
		currentSong->arrangementYScroll = -1 - lane;
		switchNow(0, What::mute);
		muted = muted && track->mutedInArrangementMode;
		switchNow(0, What::mute);
		unmuted = unmuted && !track->mutedInArrangementMode;
	}
	currentPlaybackMode = mode;
	currentSong->arrangementYScroll = scroll;
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::EnableArrangerLoop, was);
	CHECK_TRUE(muted);
	CHECK_TRUE(unmuted);
	CHECK_TRUE(currentSong->arrangerLoop.on);
}

// From the Push: Mute held and the first key below the display, pressed and let go in one go.
TEST(CommandPath, MuteHeldAndATracksKeyMutesItFromThePush) {
	if (!ready) {
		return;
	}
	openClipView();
	engine_status::Status status{};
	engine_status::collect(status);
	link->engine(status);
	link->fromPush({0xB0, 60, 127});
	link->fromPush({0xB0, kFirstLowerKey, 127});
	link->fromPush({0xB0, kFirstLowerKey, 0});
	link->fromPush({0xB0, 60, 0});
	runFirmware(2);
	CHECK_FALSE(clipOf(0)->activeIfNoSolo);
	CHECK_TRUE(clipOf(1)->activeIfNoSolo);
}

// With the Deluge's sticky Shift on, a tap of Shift alone latches it. Shift and Mute on the Mix page is no such tap, though
// the firmware sees only Shift: it lets go of Shift with the button, wherever the scheduler stands.
TEST(CommandPath, ShiftUsedForTheMixPagesMuteIsNotLatched) {
	if (!ready) {
		return;
	}
	openClipView();
	auto const was = runtimeFeatureSettings.get(RuntimeFeatureSettingType::ShiftIsSticky);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::ShiftIsSticky, RuntimeFeatureStateToggle::On);
	int latched = 0;
	for (int i = 0; i < 20; i++) {
		time->run(0.0005 * (i + 1));
		link->fromPush({0xB0, kShift, 127});
		link->fromPush({0xB0, kMute, 127});
		link->fromPush({0xB0, kMute, 0});
		link->fromPush({0xB0, kShift, 0});
		runFirmware(4);
		latched += Buttons::isShiftButtonPressed();
		Buttons::clearShiftSticky();
		link->fromPush({0xB0, kMute, 127}); // Mute itself latched: again, and it is not
		link->fromPush({0xB0, kMute, 0});
	}
	link->fromPush({0xB0, kShift, 127});
	link->fromPush({0xB0, kShift, 0});
	runFirmware(4);
	bool const aTapLatches = Buttons::isShiftButtonPressed();
	Buttons::clearShiftSticky();
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::ShiftIsSticky, was);
	CHECK_EQUAL(0, latched);
	CHECK_TRUE(aTapLatches);
}
