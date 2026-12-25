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
#include "host_main.h"
#include "gui/ui/ui.h"
#include "gui/ui/load/load_song_ui.h"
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
#include "processing/engines/audio_engine.h"
#include "note_repeat_engine.h"
#include "push_mix_page.h"
#include "simulated_time.h"
#include "surface_link.h"
#include "extern.h"
#include <cstdlib>
#include <memory>
#include <optional>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
struct SilentPush : surface::Push2Io {
	void send(surface::MidiMessage /*message*/) override {}
	void sendSysex(std::span<uint8_t const> /*message*/) override {}
};
constexpr uint8_t kFirstStep = 36; ///< The Push 2's note for the Deluge's pad (0, 0)
constexpr uint8_t kMix = 112;
constexpr uint8_t kFirstTrackEncoder = 71;
} // namespace

TEST_GROUP(CommandPath) {
	SilentPush push;
	std::unique_ptr<surface::Link> link;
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
		link = std::make_unique<surface::Link>(push);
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
		turnVolume(-30); // before the task has seen the new song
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
	link->tracks(surface::mix::trackKeys(status));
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
	link->tracks(surface::mix::trackKeys(status));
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
		link->tracks(surface::mix::trackKeys(status));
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
