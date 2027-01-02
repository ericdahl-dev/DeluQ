// The scroll command (scroll_command.h) in the running firmware: Page Left and Right on the Push 2 (CC 62 and 63,
// Push 2 doc, MIDI Implementation Chart) go through the surface link, and the Command path's task on the firmware's own
// scheduler (command_path_engine.h) scrolls the view that is up: one bar a press at any zoom (docs/push2-ux-spec.md
// 7.1, Q3). Needs the card's song (HEADLESS_CARD), which opens in clip view on a synth clip at 96 ticks a quarter
// note: a bar is 384 ticks. Nothing renders: with no sound card the audio routine has nothing to fill, so a voice that a pad
// pressed here starts makes no sound.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "headless_song.h"
#include "host_main.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/buttons.h"
#include "memory/general_memory_allocator.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "processing/audio_output.h"
#include "model/time_signature.h"
#include "modulation/params/param.h"
#include "model/settings/runtime_feature_settings.h"
#include "processing/engines/audio_engine.h"
#include "scroll_command.h"
#include "push_on_link.h"
#include <chrono>
#include <cstdlib>
#include <memory>
#include <thread>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
constexpr uint8_t kPageLeft = 62;
constexpr uint8_t kPageRight = 63;
constexpr int32_t kBar = 384;

} // namespace

TEST_GROUP(ScrollCommand) {
	std::unique_ptr<PushOnLink> link;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		link = std::make_unique<PushOnLink>();
		command_path::install();
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		command_path::uninstall();
		link.reset();
	}

	/// The card's song in clip view, its clip this many bars long, at this many ticks a column, scrolled to the start.
	void openClipView(int bars, int32_t ticksAColumn) {
		loadHeadlessSong();
		CHECK(getRootUI() == &instrumentClipView);
		currentSong->setClipLength(getCurrentClip(), bars * kBar, nullptr);
		currentSong->xZoom[NAVIGATION_CLIP] = ticksAColumn;
		currentSong->xScroll[NAVIGATION_CLIP] = 0;
	}
	/// Plays what waits on the link, and runs the firmware long enough to take it and finish a scroll's animation. The
	/// firmware's UI timers, which the animation runs on, count the samples played, and with no sound card none are: the
	/// count is moved on here, as the card would move it. And so are the voices started since the last render, which each
	/// render counts from 0: the engine starts 4 at most between two renders and keeps the next notes for the one that
	/// follows, so the pads pressed here, never rendered, would leave a later test's note waiting for good (Dex
	/// ivchytsu). (Not run(): that is CppUTest's own, Utest::run().)
	void runFirmware() {
		for (int i = 0; i < 40; i++) {
			link->pump(); // Also drains the pads' colors, which the animation waits to have room for
			host_main::run(0.01);
			AudioEngine::audioSampleTimer += 441 * 2;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
		CHECK_FALSE(isUIModeActive(UI_MODE_HORIZONTAL_SCROLL));
	}
	void press(uint8_t cc) {
		link->fromPush({0xB0, cc, 127});
		link->fromPush({0xB0, cc, 0});
		runFirmware();
	}
	static int32_t clipScroll() { return currentSong->xScroll[NAVIGATION_CLIP]; }
	static int32_t arrangerScroll() { return currentSong->xScroll[NAVIGATION_ARRANGEMENT]; }
	/// The Arranger, its arrangement one instance of the clip this many bars long, at this many ticks a column.
	void openArranger(int bars, int32_t ticksAColumn) {
		openClipView(1, 24);
		Clip* clip = getCurrentClip();
		int32_t const index = clip->output->clipInstances.insertAtKey(0);
		ClipInstance* instance = clip->output->clipInstances.getElement(index);
		instance->clip = clip;
		instance->length = bars * kBar;
		currentSong->xZoom[NAVIGATION_ARRANGEMENT] = ticksAColumn;
		currentSong->xScroll[NAVIGATION_ARRANGEMENT] = 0;
		changeRootUI(&arrangerView);
	}
	/// The velocity of the clip's first note at the start of its loop, or -1 with none.
	static int firstStepVelocity() {
		InstrumentClip* clip = getCurrentInstrumentClip();
		for (int32_t i = 0; i < clip->noteRows.getNumElements(); i++) {
			NoteRow* row = clip->noteRows.getElement(i);
			if (row->notes.getNumElements() > 0 && row->notes.getElement(0)->pos == 0) {
				return row->notes.getElement(0)->velocity;
			}
		}
		return -1;
	}
};

// The song's own zoom, 24 ticks a column: a bar is the 16 columns on screen. The test the ticket asks for: CC 63
// scrolls a view.
TEST(ScrollCommand, PageRightAndLeftScrollTheClipViewABar) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	press(kPageRight);
	CHECK_EQUAL(2 * kBar, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(kBar, clipScroll());
}

// Zoomed in, 6 ticks a column, the screen is a quarter of a bar: a press is still a bar.
TEST(ScrollCommand, ZoomedInAPageIsStillOneBar) {
	if (!ready) {
		return;
	}
	openClipView(4, 6);
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(0, clipScroll());
}

// Zoomed out, 48 ticks a column, the screen is two bars: a press is still a bar.
TEST(ScrollCommand, ZoomedOutAPageIsStillOneBar) {
	if (!ready) {
		return;
	}
	openClipView(4, 48);
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	press(kPageRight);
	CHECK_EQUAL(2 * kBar, clipScroll());
}

// 768 ticks a column: a column is two bars, and a scroll position is a whole column.
TEST(ScrollCommand, WhereAColumnIsLongerThanABarAPageIsOneColumn) {
	if (!ready) {
		return;
	}
	openClipView(64, 768);
	press(kPageRight);
	CHECK_EQUAL(768, clipScroll());
}

// Later stops on the clip's last bar, as the X encoder stops on its last screen; earlier stops at the start, also from
// a position within the first bar.
TEST(ScrollCommand, AClipsEndsStopThePages) {
	if (!ready) {
		return;
	}
	openClipView(2, 6);
	press(kPageRight);
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	currentSong->xScroll[NAVIGATION_CLIP] = 96;
	press(kPageLeft);
	CHECK_EQUAL(0, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(0, clipScroll());
}

// Presses faster than the scroll's animation are all taken, one after another.
TEST(ScrollCommand, TwoQuickPressesAreTwoBars) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	link->fromPush({0xB0, kPageRight, 127});
	link->fromPush({0xB0, kPageRight, 0});
	press(kPageRight);
	runFirmware();
	CHECK_EQUAL(2 * kBar, clipScroll());
}

// Shift + X turn changes a clip's length (ClipView::horizontalEncoderAction()): with Shift (CC 49) held, a page does
// neither that nor scroll, even pressed at once after it; released, the pages scroll again. The firmware's own shift
// decides, not the surface (docs/push2-ux-spec.md, macro rule 4).
TEST(ScrollCommand, WithShiftHeldAPageDoesNothing) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	link->fromPush({0xB0, 49, 127});
	press(kPageRight);
	CHECK_EQUAL(0, clipScroll());
	CHECK_EQUAL(4 * kBar, getCurrentClip()->loopLength);
	link->fromPush({0xB0, 49, 0});
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
}

// Sticky shift: a tap of Shift leaves it on with the button up (Buttons::commandToggleShift()), and with the
// LightShiftLed setting off its LED stays dark (deluge.cpp). The page is blocked by the shift itself, which the SHIFT
// LED the surface sees doesn't show.
TEST(ScrollCommand, WithShiftStuckAndItsLedDarkAPageDoesNothing) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	auto const stickyBefore = runtimeFeatureSettings.get(RuntimeFeatureSettingType::ShiftIsSticky);
	auto const ledBefore = runtimeFeatureSettings.get(RuntimeFeatureSettingType::LightShiftLed);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::ShiftIsSticky, RuntimeFeatureStateToggle::On);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::LightShiftLed, RuntimeFeatureStateToggle::Off);
	link->fromPush({0xB0, 49, 127});
	link->fromPush({0xB0, 49, 0});
	runFirmware();
	bool const stuck = Buttons::isShiftButtonPressed();
	bool const ledLit = link->mirror().led({8, 0});
	press(kPageRight);
	int32_t const scroll = clipScroll();
	Buttons::clearShiftSticky();
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::ShiftIsSticky, stickyBefore);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::LightShiftLed, ledBefore);
	CHECK(stuck);
	CHECK_FALSE(ledLit);
	CHECK_EQUAL(0, scroll);
	CHECK_EQUAL(4 * kBar, getCurrentClip()->loopLength);
}

// With a pad held a page is one X encoder detent, as it was in stage 1 and as the X encoder's turn is (Eric,
// 2026-12-17): in the clip view the first detent shows a held step's velocity and the next changes it, by one
// (InstrumentClipView::horizontalEncoderAction(), adjustVelocity(): it changes the note only while its popup shows),
// and nothing scrolls. Push 2 pad note 36 is the Deluge's pad (0, 0): the clip's first step, on an empty step a note
// made by the press.
TEST(ScrollCommand, WithAPadHeldAPageEditsItsVelocity) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	link->fromPush({0x90, 36, 100});
	runFirmware();
	int const before = firstStepVelocity();
	link->fromPush({0xB0, kPageRight, 127});
	link->fromPush({0xB0, kPageRight, 0});
	press(kPageRight);
	int const after = firstStepVelocity();
	link->fromPush({0x90, 36, 0});
	runFirmware();
	CHECK(before > 0);
	CHECK_EQUAL(before + 1, after);
	CHECK_EQUAL(0, clipScroll());
}

// With the X encoder's push held (CC 26, surface_mapping.cpp) a page is a detent of it too: right halves the ticks a
// column (TimelineView::horizontalEncoderAction()), and nothing scrolls.
TEST(ScrollCommand, WithTheXEncoderHeldAPageZoomsAsADetentDoes) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	link->fromPush({0xB0, 26, 127});
	press(kPageRight);
	link->fromPush({0xB0, 26, 0});
	runFirmware();
	CHECK_EQUAL(12, currentSong->xZoom[NAVIGATION_CLIP]);
	CHECK_EQUAL(0, clipScroll());
}

// The Arranger, whose X encoder scrolls one column a detent (ArrangerView::horizontalScrollOneSquare()): 96 ticks a
// column, so a bar is 4 of them. It stops one column past the arrangement's end: two bars, 768 ticks, so on 768.
TEST(ScrollCommand, InTheArrangerAPageIsOneBarUpToTheSongsEnd) {
	if (!ready) {
		return;
	}
	openArranger(2, 96);
	press(kPageRight);
	CHECK_EQUAL(kBar, arrangerScroll());
	press(kPageRight);
	press(kPageRight);
	CHECK_EQUAL(2 * kBar, arrangerScroll());
	press(kPageLeft);
	CHECK_EQUAL(kBar, arrangerScroll());
	press(kPageLeft);
	press(kPageLeft);
	CHECK_EQUAL(0, arrangerScroll());
	changeRootUI(&sessionView);
}

// Session's rows layout scrolls its clips in time, as far as the longest one goes.
TEST(ScrollCommand, InSessionsRowsAPageIsOneBar) {
	if (!ready) {
		return;
	}
	openClipView(3, 6);
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	changeRootUI(&sessionView);
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	press(kPageRight);
	press(kPageRight);
	CHECK_EQUAL(2 * kBar, clipScroll());
}

// Session's grid has tracks across, not time: a page there is an X encoder detent, as in stage 1
// (SessionView::gridHandleScroll()), and leaves the clips' scroll alone.
TEST(ScrollCommand, InSessionsGridAPageDoesNotScrollTime) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeGrid;
	changeRootUI(&sessionView);
	press(kPageRight);
	CHECK_EQUAL(0, clipScroll());
}

// What the firmware says is possible, for the buttons' LEDs (docs/push2-ux-spec.md 9.2): a 4-bar clip at 24 ticks a
// column, where a screen is a bar. At the start only later; a bar on, both ways; on the last bar only earlier.
TEST(ScrollCommand, TheClipViewSaysWhichWaysItCanScroll) {
	if (!ready) {
		return;
	}
	using scroll_command::Possible;
	openClipView(4, 24);
	runFirmware();
	CHECK((scroll_command::possible() == Possible{false, true, false, true}));
	press(kPageRight);
	CHECK((scroll_command::possible() == Possible{true, true, true, true}));
	press(kPageRight);
	press(kPageRight);
	CHECK_EQUAL(3 * kBar, clipScroll());
	CHECK((scroll_command::possible() == Possible{true, false, true, false}));
}

// Zoomed out, 48 ticks a column, a screen is two bars: on the third of four bars a bar later is still there, a screen
// later isn't.
TEST(ScrollCommand, AScreenLaterCanBePastTheEndWhereABarIsNot) {
	if (!ready) {
		return;
	}
	using scroll_command::Possible;
	openClipView(4, 48);
	currentSong->xScroll[NAVIGATION_CLIP] = 2 * kBar;
	runFirmware();
	CHECK((scroll_command::possible() == Possible{true, true, true, false}));
}

// Session's grid doesn't scroll in time: nothing is possible.
TEST(ScrollCommand, SessionsGridSaysItCanScrollNeitherWay) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeGrid;
	changeRootUI(&sessionView);
	runFirmware();
	CHECK((scroll_command::possible() == scroll_command::Possible{}));
}

// The Arranger: two bars at 96 ticks a column; from the start, later; at its last position (one column past the end,
// 768), only earlier.
TEST(ScrollCommand, TheArrangerSaysWhichWaysItCanScroll) {
	if (!ready) {
		return;
	}
	using scroll_command::Possible;
	openArranger(2, 96);
	runFirmware();
	CHECK((scroll_command::possible() == Possible{false, true, false, true}));
	currentSong->xScroll[NAVIGATION_ARRANGEMENT] = 2 * kBar;
	runFirmware();
	CHECK((scroll_command::possible() == Possible{true, false, true, false}));
}

// The arranger's loop (upstream's community feature) may end past the last clip, and the Arranger scrolls that far then.
TEST(ScrollCommand, TheArrangerCanScrollToWhereItsLoopEnds) {
	if (!ready) {
		return;
	}
	using scroll_command::Possible;
	auto const was = runtimeFeatureSettings.get(RuntimeFeatureSettingType::EnableArrangerLoop);
	openArranger(2, 96);
	currentSong->arrangerLoop.end = 4 * kBar;
	currentSong->xScroll[NAVIGATION_ARRANGEMENT] = 2 * kBar;
	runFirmware();
	Possible const off = scroll_command::possible();
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::EnableArrangerLoop, RuntimeFeatureStateToggle::On);
	runFirmware();
	Possible const on = scroll_command::possible();
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::EnableArrangerLoop, was);
	currentSong->arrangerLoop.resetPoints();
	CHECK((off == Possible{true, false, true, false}));
	CHECK((on == Possible{true, true, true, true}));
}

// Left and Right (CC 44, 45) make one continuous motion (docs/push2-ux-spec.md 7.1): Right from the window's right half
// scrolls the clip view a screen later, 16 columns, and shows its left half; Left from the left half a screen back. At
// 48 ticks a column a screen is 768 ticks, two bars.
TEST(ScrollCommand, TheArrowsScrollTheClipViewAScreenPastTheDelugesEdge) {
	if (!ready) {
		return;
	}
	openClipView(4, 48);
	runFirmware(); // The surface learns a screen later is there
	press(45);
	CHECK_EQUAL(8, link->windowLeft());
	CHECK_EQUAL(0, clipScroll());
	press(45);
	CHECK_EQUAL(0, link->windowLeft());
	CHECK_EQUAL(768, clipScroll());
	press(45);
	press(45); // The clip's last screen: nothing later
	CHECK_EQUAL(8, link->windowLeft());
	CHECK_EQUAL(768, clipScroll());
	press(44);
	press(44);
	CHECK_EQUAL(8, link->windowLeft());
	CHECK_EQUAL(0, clipScroll());
}

// Arrows pressed faster than the firmware takes them: the surface asks for no screen past the last one on the strength
// of what the firmware said before the first scroll. Four presses on a two-screen clip end on the last screen's right
// half.
TEST(ScrollCommand, QuickArrowsStopAtTheLastScreen) {
	if (!ready) {
		return;
	}
	openClipView(4, 48);
	runFirmware();
	for (int i = 0; i < 4; i++) {
		link->fromPush({0xB0, 45, 127});
		link->fromPush({0xB0, 45, 0});
	}
	runFirmware();
	CHECK_EQUAL(768, clipScroll());
	CHECK_EQUAL(8, link->windowLeft());
}

// What follows a Page press waits until the firmware has taken it (front_panel.h): a pad pressed at once after Page is
// read after the scroll, so Page scrolls a bar and is no velocity edit of a pad held.
TEST(ScrollCommand, APadPressedJustAfterAPageComesAfterIt) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	link->fromPush({0xB0, kPageRight, 127});
	link->fromPush({0xB0, kPageRight, 0});
	link->fromPush({0x90, 36, 100});
	runFirmware();
	link->fromPush({0x90, 36, 0});
	runFirmware();
	CHECK_EQUAL(kBar, clipScroll());
}

// A pad held, Page twice, and the pad released at once after: the Pages are read while the pad is down, so they edit
// its velocity (WithAPadHeldAPageEditsItsVelocity), and the release comes after them.
TEST(ScrollCommand, APadReleasedJustAfterAPageComesAfterIt) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	link->fromPush({0x90, 36, 100});
	runFirmware();
	int const before = firstStepVelocity();
	for (int i = 0; i < 2; i++) {
		link->fromPush({0xB0, kPageRight, 127});
		link->fromPush({0xB0, kPageRight, 0});
	}
	link->fromPush({0x90, 36, 0});
	runFirmware();
	CHECK_EQUAL(before + 1, firstStepVelocity());
	CHECK_EQUAL(0, clipScroll());
}

// A clip in 3/4 (Clip::timeSignatureOverride): a bar is 288 ticks, and the grid lays the clip out a bar a page
// (BarPageLayout, bar_page_layout.h): at 24 ticks a column a bar is 12 columns, its page's last 4 grey. Page moves a
// 3/4 bar, onto each bar's page; on the last of 4 bars there is none later.
TEST(ScrollCommand, InThreeFourAPageIsAThreeFourBar) {
	if (!ready) {
		return;
	}
	using scroll_command::Possible;
	constexpr int32_t kThreeFour = 288;
	openClipView(3, 24); // 1152 ticks: four 3/4 bars
	getCurrentClip()->timeSignatureOverride = TimeSignature{.beats = 3, .unit = 4};
	runFirmware();
	press(kPageRight);
	CHECK_EQUAL(kThreeFour, clipScroll());
	press(kPageRight);
	press(kPageRight);
	CHECK_EQUAL(3 * kThreeFour, clipScroll());
	CHECK((scroll_command::possible() == Possible{true, false, true, false}));
	press(kPageRight);
	CHECK_EQUAL(3 * kThreeFour, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(2 * kThreeFour, clipScroll());
	getCurrentClip()->timeSignatureOverride.reset();
}

// Zoomed out in 3/4, 48 ticks a column, two bars fit on a page and a page starts every other bar: Page moves to the
// next page, two bars, as the X encoder does, not into the middle of one.
TEST(ScrollCommand, InThreeFourZoomedOutAPageIsTheNextPage) {
	if (!ready) {
		return;
	}
	constexpr int32_t kThreeFour = 288;
	openClipView(6, 48); // 2304 ticks: eight 3/4 bars
	getCurrentClip()->timeSignatureOverride = TimeSignature{.beats = 3, .unit = 4};
	runFirmware();
	press(kPageRight);
	CHECK_EQUAL(2 * kThreeFour, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(0, clipScroll());
	getCurrentClip()->timeSignatureOverride.reset();
}

// A screen the firmware takes without scrolling (here the clip view moved to its last screen behind the surface's
// back): the surface had moved its window to the next screen's left half, and moves it back.
TEST(ScrollCommand, AScreenRefusedMovesTheWindowBack) {
	if (!ready) {
		return;
	}
	openClipView(4, 48);
	runFirmware();
	press(45);
	CHECK_EQUAL(8, link->windowLeft());
	currentSong->xScroll[NAVIGATION_CLIP] = 768;
	press(45);
	CHECK_EQUAL(768, clipScroll());
	CHECK_EQUAL(8, link->windowLeft());
}

// The automation editor on the synth clip's volume: Page moves a bar, as in the clip view.
TEST(ScrollCommand, InTheAutomationEditorAPageIsOneBar) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	Clip* clip = getCurrentClip();
	clip->lastSelectedParamKind = deluge::modulation::params::Kind::PATCHED;
	clip->lastSelectedParamID = deluge::modulation::params::LOCAL_VOLUME;
	getCurrentInstrumentClip()->lastSelectedOutputType = clip->output->type; // Else opening it resets the param
	automationView.onArrangerView = false;
	changeRootUI(&automationView);
	CHECK(automationView.inAutomationEditor());
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	press(45);
	press(45);
	CHECK_EQUAL(2 * kBar, clipScroll());
	clip->lastSelectedParamID = deluge::modulation::params::kNoParamID;
}

// A scroll the firmware doesn't take (here its task doesn't run: a song loading would do the same) is given up after
// Queue::kLongestHold, so a pad pressed after it isn't held back for good: it reaches the firmware, the view
// unscrolled.
TEST(ScrollCommand, AScrollNotTakenIsGivenUpAndWhatFollowsGoesOn) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	runFirmware();
	link->fromPush({0xB0, kPageRight, 127});
	link->fromPush({0xB0, kPageRight, 0});
	link->fromPush({0x90, 36, 100});
	link->pump();
	std::this_thread::sleep_for(std::chrono::duration<double>(command_path::Queue::kLongestHold + 0.1));
	link->pump();
	runFirmware();
	CHECK(isUIModeActive(UI_MODE_NOTES_PRESSED));
	CHECK_EQUAL(0, clipScroll());
	link->fromPush({0x90, 36, 0});
	runFirmware();
}

// An audio clip, empty, as a new one is (SessionView::createNewAudioClip()), 4 bars long, in its own view at 24 ticks
// a column: Page moves a bar and the arrows a screen, as in a synth's clip view.
TEST(ScrollCommand, InAnAudioClipAPageIsOneBarAndTheArrowsAScreen) {
	if (!ready) {
		return;
	}
	openClipView(1, 24);
	AudioOutput* audio = currentSong->createNewAudioOutput(nullptr);
	CHECK(audio != nullptr);
	void* memory = GeneralMemoryAllocator::get().allocMaxSpeed(sizeof(AudioClip));
	CHECK(memory != nullptr);
	auto* clip = new (memory) AudioClip(); // The song's, which frees it with the song
	clip->loopLength = 4 * kBar;
	char stackMemory[MODEL_STACK_MAX_SIZE];
	ModelStack* stack = setupModelStackWithSong(stackMemory, currentSong);
	CHECK(clip->setOutput(stack->addTimelineCounter(clip), audio) == Error::NONE);
	CHECK(currentSong->sessionClips.insertClipAtIndex(clip, 0) == Error::NONE);
	audio->setActiveClip(stack->addTimelineCounter(clip), PgmChangeSend::NEVER);
	currentSong->setCurrentClip(clip);
	changeRootUI(&audioClipView);
	runFirmware();
	press(kPageRight);
	CHECK_EQUAL(kBar, clipScroll());
	press(45);
	press(45);
	CHECK_EQUAL(2 * kBar, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(kBar, clipScroll());
}

// Session's rows layout at 24 ticks a column: past the right half the arrows scroll the clips a screen (16 columns, a
// bar), and stop where the longest clip ends.
TEST(ScrollCommand, InSessionsRowsTheArrowsScrollAScreen) {
	if (!ready) {
		return;
	}
	openClipView(2, 24);
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	changeRootUI(&sessionView);
	runFirmware();
	press(45);
	press(45);
	CHECK_EQUAL(kBar, clipScroll());
	CHECK_EQUAL(0, link->windowLeft());
	press(45);
	press(45);
	CHECK_EQUAL(kBar, clipScroll()); // The longest clip ends at 2 bars
	CHECK_EQUAL(8, link->windowLeft());
}

// Quick Page presses, each waiting for the last one's animation: each scroll is timed from its own ask, so none is
// given up though all of them together take longer than Queue::kLongestHold (wall-clock time, as on the Push).
TEST(ScrollCommand, ChainedScrollsAreEachTimedFromTheirOwnAsk) {
	if (!ready) {
		return;
	}
	openClipView(6, 24);
	runFirmware();
	for (int i = 0; i < 4; i++) {
		link->fromPush({0xB0, kPageRight, 127});
		link->fromPush({0xB0, kPageRight, 0});
	}
	auto const start = std::chrono::steady_clock::now();
	for (int i = 0; i < 80; i++) {
		link->pump();
		host_main::run(0.01);
		AudioEngine::audioSampleTimer += 441 * 2;
		std::this_thread::sleep_for(std::chrono::milliseconds(15));
	}
	runFirmware();
	CHECK(std::chrono::steady_clock::now() - start
	      > std::chrono::duration<double>(command_path::Queue::kLongestHold));
	CHECK_EQUAL(4 * kBar, clipScroll());
}

// 7/8 at 96 ticks a column: a bar (336 ticks) isn't a whole number of columns, so the grid has no bar page layout and a
// position is a whole column. Page Right goes on to the column at or after each bar line, never back where it was.
TEST(ScrollCommand, InSevenEightAPageGoesOnWhereABarIsNotWholeColumns) {
	if (!ready) {
		return;
	}
	using scroll_command::Possible;
	openClipView(4, 96); // 1536 ticks
	getCurrentClip()->timeSignatureOverride = TimeSignature{.beats = 7, .unit = 8};
	runFirmware();
	press(kPageRight);
	CHECK_EQUAL(384, clipScroll());
	CHECK(scroll_command::possible().laterBar);
	press(kPageRight);
	CHECK_EQUAL(672, clipScroll());
	press(kPageRight);
	CHECK_EQUAL(1056, clipScroll());
	press(kPageLeft);
	CHECK_EQUAL(960, clipScroll()); // The column at or before the bar line before (1008)
}

// A screen asked for when nothing takes scrolls (the firmware's task gone, as at a clean stop): the window, moved on at
// once, goes back.
TEST(ScrollCommand, AScreenNothingTakesMovesTheWindowBack) {
	if (!ready) {
		return;
	}
	openClipView(4, 24);
	runFirmware();
	press(45);
	CHECK_EQUAL(8, link->windowLeft());
	command_path::uninstall();
	link->fromPush({0xB0, 45, 127});
	link->fromPush({0xB0, 45, 0});
	link->pump();
	link->pump();
	CHECK_EQUAL(8, link->windowLeft());
	CHECK_EQUAL(0, clipScroll());
}
