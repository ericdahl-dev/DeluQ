// The Push 2's Master knob in the running firmware (master_command_engine.h; docs/ux/push-everyday.md section 2): what the
// Push sends through the surface link, the firmware's own scheduler and views, and what became of the song. Needs the
// card's song (HEADLESS_CARD), which opens in clip view on a synth clip.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "engine_status.h"
#include "extern.h"
#include "gui/menu_item/integer_range.h"
#include "gui/menu_item/runtime_feature/settings.h"
#include "gui/ui/browser/browser.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/menus.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "headless_song.h"
#include "hid/buttons.h"
#include "hid/led/pad_leds.h"
#include "host_main.h"
#include "master_command_engine.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/non_audio_instrument.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_set.h"
#include "note_repeat_engine.h"
#include "offline_render.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "preset_from_the_card.h"
#include "push_on_link.h"
#include "simulated_time.h"
#include <cstdlib>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace deluge::gui { // menus.cpp's own, which its header doesn't declare
extern menu_item::runtime_feature::Settings runtimeFeatureSettingsMenu;
extern menu_item::IntegerRange defaultTempoMenu;
} // namespace deluge::gui

using engine_status::Master;

namespace {
constexpr uint8_t kFirstStep = 36; ///< The Push 2's note for the Deluge's pad (0, 0)
constexpr uint8_t kMasterPush = 28;
constexpr uint8_t kShift = 49;
constexpr uint8_t kSession = 51;
constexpr uint8_t kNoteView = 50;
constexpr uint8_t kPlay = 85;
constexpr uint8_t kUndo = 119;
constexpr uint8_t kScale = 58;
constexpr uint8_t kMidi = 24;

Master master() {
	Master now{};
	master_command::collect(now);
	return now;
}
int volume() {
	return master().volume;
}
/// The song's volume parameter as a render would take it now, whatever the knob shows.
int32_t heardVolume() {
	return currentSong->paramManager.getUnpatchedValueForRender(deluge::modulation::params::UNPATCHED_VOLUME);
}
bool volumeAutomated() {
	return currentSong->paramManager.getUnpatchedParamSet()
	    ->params[deluge::modulation::params::UNPATCHED_VOLUME]
	    .isAutomated();
}
} // namespace

TEST_GROUP(MasterCommand) {
	std::unique_ptr<PushOnLink> link;
	std::optional<SimulatedTime> time; ///< As CommandPath's: the order of what the tasks do is the same on any machine
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0);
		time.emplace([] {});
		link = std::make_unique<PushOnLink>();
		note_repeat::install();
		command_path::install();
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		run(40); // over 0.3 s: the knob, as the last test left it, has rested
		CHECK(getRootUI() == &instrumentClipView);
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		playbackHandler.recording = RecordingMode::OFF;
		playbackHandler.endPlayback();
		currentPlaybackMode = &session;
		AudioEngine::audioRoutineLocked = false; // where a test rendered itself
		command_path::uninstall();
		note_repeat::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
	}
	void run(int slices = 10) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441 * 2;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	void turn(int steps) { link->fromPush({0xB0, 79, uint8_t(steps < 0 ? 128 + steps : steps)}); }
	void touch(bool on) { link->fromPush({0x90, 8, uint8_t(on ? 127 : 0)}); }
	void button(uint8_t cc, bool on) { link->fromPush({0xB0, cc, uint8_t(on ? 127 : 0)}); }
	void press(uint8_t cc) {
		button(cc, true);
		run(2);
		button(cc, false);
		run();
	}
	void pad(uint8_t note, bool on) { link->fromPush({uint8_t(on ? 0x90 : 0x80), note, uint8_t(on ? 100 : 0)}); }
};

// Two knob positions for three steps, as the Mix page's; undone as a whole; and no preset moved.
TEST(MasterCommand, OutsideMenusItIsTheSongsVolumeAndUndoTakesItBack) {
	if (!ready) {
		return;
	}
	Output* const track = getCurrentClip()->output;
	int const before = volume();
	CHECK(before > 20);
	touch(true);
	turn(-15);
	run();
	turn(-3);
	run();
	touch(false);
	CHECK_EQUAL(before - 12, volume());
	POINTERS_EQUAL(track, getCurrentClip()->output);
	CHECK(getCurrentUI() == getRootUI()); // nothing opened
	press(kUndo);
	CHECK_EQUAL(before, volume());
}

// In a menu it is SELECT; and the hand that goes on turning as the menu closes doesn't turn the song down.
TEST(MasterCommand, InAMenuItIsSelectAndDoesNotSpillIntoTheVolumeAsThatCloses) {
	if (!ready) {
		return;
	}
	int const before = volume();
	touch(true);
	press(kMasterPush);
	CHECK(getCurrentUI() == &soundEditor);
	CHECK(master().does == Master::Does::menu);
	MenuItem* const first = soundEditor.getCurrentMenuItem();
	turn(8);
	run(2);
	CHECK_EQUAL(before, volume());
	POINTERS_EQUAL(first, soundEditor.getCurrentMenuItem()); // still that menu, a line on
	soundEditor.exitCompletely();
	CHECK(master().does == Master::Does::volume);
	for (int i = 0; i < 5; i++) {
		turn(-15);
		run(1);
	}
	CHECK_EQUAL(before, volume());
	run(35); // it rests
	turn(-15);
	run();
	CHECK_EQUAL(before - 10, volume());
	press(kMasterPush);
	turn(8);
	run(2);
	soundEditor.exitCompletely();
	touch(false);
	touch(true); // lifted
	turn(-15);
	run();
	CHECK_EQUAL(before - 20, volume());
	touch(false);
}

// In a menu the panel says OPEN only where a press opens something: not on a toggle, which it switches, nor on a value, which
// it leaves.
TEST(MasterCommand, InAMenuAPressOpensOnlyWhatOpens) {
	if (!ready) {
		return;
	}
	auto const enter = [this](MenuItem const* menu) {
		CHECK(soundEditor.setup(nullptr, menu));
		CHECK(openUI(&soundEditor));
		run(2);
		CHECK(master().does == Master::Does::menu);
	};
	enter(&settingsRootMenu);
	CHECK(master().press == Master::Press::open);
	MenuItem* const settings = soundEditor.getCurrentMenuItem();
	press(kMasterPush);
	CHECK(getCurrentUI() == &soundEditor);
	CHECK(soundEditor.getCurrentMenuItem() != settings); // it did
	soundEditor.exitCompletely();

	enter(&deluge::gui::runtimeFeatureSettingsMenu); // its first line is a toggle
	CHECK(master().press == Master::Press::none);
	MenuItem* const features = soundEditor.getCurrentMenuItem();
	press(kMasterPush);
	POINTERS_EQUAL(features, soundEditor.getCurrentMenuItem());
	press(kMasterPush); // as it was
	soundEditor.exitCompletely();

	enter(&deluge::gui::defaultTempoMenu); // a value
	CHECK(master().press == Master::Press::none);
	soundEditor.exitCompletely();
	run(35);
}

// In a browser: LOAD on a file and OPEN on a folder, whichever browser; where one saves SAVE, also for a name that is no
// file yet.
TEST(MasterCommand, InABrowserAPressLoadsSavesOrOpens) {
	if (!ready) {
		return;
	}
	FRESULT const made = f_mkdir("SONGS/HEADLESS A"); // beside the song that is loaded
	CHECK(made == FR_OK || made == FR_EXIST);
	auto const seen = [this](Browser& browser, Master::Press onAFile) {
		currentUIMode = UI_MODE_NONE;
		CHECK(openUI(&browser));
		for (int i = 0; i < 200 && currentUIMode != UI_MODE_NONE; i++) {
			run(1); // it scrolls in
		}
		CHECK_EQUAL(UI_MODE_NONE, currentUIMode);
		int files = 0;
		int folders = 0;
		for (int i = 0; i < 12; i++) {
			FileItem const* const item = Browser::getCurrentFileItem();
			bool const folder = item != nullptr && item->isFolder;
			(folder ? folders : files)++;
			CHECK(master().press == (folder ? Master::Press::open : onAFile));
			browser.selectEncoderAction(i < 3 ? -1 : 1); // a few before the song, then past it
			run(1);
		}
		CHECK(files > 0);
		CHECK(folders > 0);
	};
	seen(loadSongUI, Master::Press::load);
	loadSongUI.close();
	seen(saveSongUI, Master::Press::save);
	saveSongUI.close();
	f_unlink("SONGS/HEADLESS A");
}

// A step held: the turn is SELECT's, for that step, wherever the scheduler stands and even with the step let go at once:
// the firmware reads that only once the turn is taken (turns_in_order.h).
TEST(MasterCommand, WithAStepHeldItIsSelectForAsLongAsTheTurnWasMade) {
	if (!ready) {
		return;
	}
	int const before = volume();
	for (int i = 0; i < 12; i++) {
		time->run(0.0007 * (i + 1));
		pad(kFirstStep, true);
		run(3);
		CHECK(master().does == Master::Does::held);
		turn(-16);
		pad(kFirstStep, false);
		run(4);
		CHECK_EQUAL(before, volume());
		run(40);
	}
	CHECK(master().does == Master::Does::volume);
	button(kScale, true); // and a button the Deluge knows
	run(2);
	CHECK(master().does == Master::Does::held);
	button(kScale, false);
	run();
}

// In Note view the pads held are notes: the volume, and nothing with Shift.
TEST(MasterCommand, ANotePlayedInNoteViewIsNotAHold) {
	if (!ready) {
		return;
	}
	press(kNoteView);
	run(30);
	CHECK(getRootUI() == &deluge::gui::keyboardScreen);
	int const before = volume();
	pad(kFirstStep + 18, true);
	run(3);
	CHECK(isUIModeActive(UI_MODE_AUDITIONING));
	CHECK(master().does == Master::Does::volume);
	CHECK(master().why == Master::Why::padsHeld);
	turn(-15);
	run(3);
	CHECK_EQUAL(before - 10, volume());
	pad(kFirstStep + 18, false);
	run();
}

// Shift + Master in a clip is the preset, and on a MIDI track the channel: a detent on, as SELECT alone was, with the song's
// volume as it was. Shift let go afterward isn't latched.
TEST(MasterCommand, WithShiftItIsTheClipsPresetOrChannel) {
	if (!ready) {
		return;
	}
	int const before = volume();
	CHECK(master().shift == Master::Shift::preset);
	press(kMidi);
	Output* const track = getCurrentClip()->output;
	CHECK(track->type == OutputType::MIDI_OUT);
	CHECK(master().shift == Master::Shift::channel);
	int const channel = static_cast<NonAudioInstrument*>(track)->getChannel();
	button(kShift, true);
	run(2);
	CHECK(master().shiftHeld);
	turn(8);
	run();
	CHECK(Buttons::isShiftButtonPressed());
	button(kShift, false);
	run();
	CHECK_FALSE(Buttons::isShiftButtonPressed());
	CHECK_EQUAL(before, volume());
	CHECK_EQUAL(channel + 1, static_cast<NonAudioInstrument*>(getCurrentClip()->output)->getChannel());
}

// The preset itself, read from the card: two of the card's own, straight in SYNTHS (it comes with none there), and a detent
// goes to one, the next to the other.
TEST(MasterCommand, WithShiftTheClipsPresetIsLoadedFromTheCard) {
	if (!ready) {
		return;
	}
	char const* const files[] = {"SYNTHS/MASTER ONE.XML", "SYNTHS/MASTER TWO.XML"};
	std::string const text = presetXml("type=\"sine\"", "0x00000000");
	for (char const* const file : files) {
		writeToCard(file, text.data(), text.size());
	}
	int const before = volume();
	std::string names[2];
	button(kShift, true);
	run(2);
	CHECK(master().shift == Master::Shift::preset);
	for (std::string& name : names) {
		turn(8);
		run(30);
		name = getCurrentClip()->output->name.get();
	}
	button(kShift, false);
	run();
	for (char const* const file : files) {
		f_unlink(file);
	}
	STRCMP_CONTAINS("MASTER", names[0].c_str());
	STRCMP_CONTAINS("MASTER", names[1].c_str());
	CHECK(names[0] != names[1]);
	CHECK(getCurrentClip()->output->type == OutputType::SYNTH);
	CHECK_EQUAL(before, volume());
	CHECK_FALSE(Buttons::isShiftButtonPressed());
}

// With Record on while the arrangement plays, a turn is recorded: played again, the song is as loud as it was up to there, and
// from there as it was turned. In song view a turn with Record on is no automation, as the song's knobs are on the Deluge:
// its automation is the arrangement's. No track sounds, so this renders on a PC too.
TEST(MasterCommand, WithRecordOnATurnIsRecordedInTheArrangementAndPlaysBack) {
	if (!ready) {
		return;
	}
	auto const turnNow = [this](int steps) {
		turn(steps);
		link->pump();
		command_path::poll();
	};
	currentPlaybackMode = &session;
	playbackHandler.playbackState = PLAYBACK_CLOCK_INTERNAL_ACTIVE;
	playbackHandler.ticksLeftInCountIn = 0;
	playbackHandler.recording = RecordingMode::NORMAL;
	int const shown = volume();
	turnNow(-3);
	playbackHandler.recording = RecordingMode::OFF;
	playbackHandler.playbackState = 0;
	CHECK_EQUAL(shown - 2, volume());
	CHECK_FALSE(volumeAutomated());

	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		output->mutedInArrangementMode = true;
	}
	Clip* const clip = getCurrentClip();
	auto& instances = clip->output->clipInstances;
	ClipInstance* const instance = instances.getElement(instances.insertAtKey(0));
	instance->clip = clip;
	instance->length = 64 * clip->loopLength; // so the arrangement goes on
	currentSong->lastClipInstanceEnteredStartPos = 0;
	AudioEngine::audioRoutineLocked = true; // only this renders
	auto const play = [](double seconds) {
		for (size_t frames = 0; frames < size_t(seconds * kSampleRate);) {
			frames += offline_render::window().size();
		}
	};

	int32_t const loud = heardVolume();
	playbackHandler.setupPlaybackUsingInternalClock();
	CHECK(arrangement.hasPlaybackActive());
	play(0.5);
	playbackHandler.recording = RecordingMode::NORMAL;
	turnNow(-30);
	int32_t const quiet = heardVolume();
	CHECK(quiet < loud);
	CHECK(volumeAutomated());
	play(0.5);
	playbackHandler.recording = RecordingMode::OFF;
	playbackHandler.endPlayback();

	playbackHandler.setupPlaybackUsingInternalClock();
	CHECK(arrangement.hasPlaybackActive());
	play(0.25);
	CHECK_EQUAL(loud, heardVolume());
	play(0.45);
	CHECK_EQUAL(quiet, heardVolume());
}

// In the automation view one detent is one parameter, not the five that SELECT goes with the Deluge's Shift.
TEST(MasterCommand, WithShiftInTheAutomationViewItIsOneParameterADetent) {
	if (!ready) {
		return;
	}
	changeRootUI(&automationView);
	run(30);
	CHECK(getRootUI() == &automationView);
	auto const after = [this](int detents, bool shift) {
		getCurrentClip()->lastSelectedParamID = deluge::modulation::params::kNoParamID;
		if (shift) {
			button(kShift, true);
			run(2);
			turn(8 * detents);
			run(3);
			button(kShift, false);
			run();
		}
		else {
			getCurrentUI()->selectEncoderAction(int8_t(detents)); // the Deluge's own, without Shift
		}
		return getCurrentClip()->lastSelectedParamID;
	};
	CHECK(master().shift == Master::Shift::parameter);
	int const one = after(1, false);
	CHECK(one != deluge::modulation::params::kNoParamID);
	CHECK_EQUAL(one, after(1, true));
	CHECK(master().does == Master::Does::volume);
}

// Song view. Stopped there is no next section; playing, the one told is the one a turn launches, and once that is armed the
// turn is how many loops until then. Without Shift it launches nothing.
TEST(MasterCommand, WithShiftInSongViewItIsTheNextSectionThenTheLoops) {
	if (!ready) {
		return;
	}
	press(kSession);
	run(60);
	CHECK(getRootUI() == &sessionView);
	CHECK(master().why == Master::Why::notPlaying);
	auto& clips = currentSong->sessionClips;
	for (int c = 0; c < clips.getNumElements(); c++) { // section 1 plays, all of it, and section 2 follows
		clips.getClipAtIndex(c)->section = c == 0 ? 0 : 1;
		clips.getClipAtIndex(c)->activeIfNoSolo = c == 0;
	}
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeGrid;
	press(kPlay);
	CHECK(session.hasPlaybackActive());
	turn(20);
	run(3);
	CHECK_EQUAL(0, session.launchEventAtSwungTickCount);
	run(35);
	button(kShift, true);
	run(2);
	CHECK(master().shift == Master::Shift::section);
	CHECK_EQUAL(2, master().section);
	turn(8);
	run(2);
	CHECK(session.launchEventAtSwungTickCount != 0);
	CHECK_EQUAL(1, session.lastSectionArmed);
	Master const armed = master();
	CHECK(armed.shift == Master::Shift::loops);
	CHECK_EQUAL(2, armed.section);
	CHECK_FALSE(armed.thenStops);
	turn(8);
	run(1);
	CHECK_EQUAL(armed.loops + 1, master().loops);
	button(kShift, false);
	run();
}

// The section told is the one Session::armNextSection() arms, or neither has one, over many songs in both layouts: the
// search is told apart from the arming only by reading, so the two are compared here.
TEST(MasterCommand, TheNextSectionToldIsTheOneArmed) {
	if (!ready) {
		return;
	}
	press(kSession);
	run(60);
	press(kPlay);
	CHECK(session.hasPlaybackActive());
	auto& clips = currentSong->sessionClips;
	std::minstd_rand random(1);
	int sections = 0;
	int stops = 0;
	for (int i = 0; i < 3000; i++) {
		session.cancelAllArming();
		session.cancelAllLaunchScheduling();
		currentSong->sessionLayout =
		    i % 2 == 0 ? SessionLayoutType::SessionLayoutTypeRows : SessionLayoutType::SessionLayoutTypeGrid;
		for (int s = 0; s < 6; s++) {
			currentSong->sections[s].num_repetitions = random() % 4 == 0 ? LAUNCH_EXCLUSIVE : int(random() % 3);
		}
		uint8_t const playing = uint8_t(random() % 6);
		for (int c = 0; c < clips.getNumElements(); c++) {
			Clip* const clip = clips.getClipAtIndex(c);
			clip->section = uint8_t(random() % 6);
			clip->activeIfNoSolo = clip->section == playing;
			clip->soloingInSessionMode = false;
		}
		Master const told = master();
		int const current = session.getCurrentSection();
		if (current >= SECTION_OUT_OF_RANGE) {
			CHECK(told.why == Master::Why::noOneSection);
			continue;
		}
		session.armNextSection(current, 1);
		bool any = false;
		for (int c = 0; c < clips.getNumElements(); c++) {
			any |= clips.getClipAtIndex(c)->section == session.lastSectionArmed;
		}
		if (session.lastSectionArmed < kMaxNumSections && any) {
			CHECK(told.shift == Master::Shift::section);
			CHECK_EQUAL(session.lastSectionArmed + 1, told.section);
			sections++;
		}
		else {
			CHECK(told.shift == Master::Shift::stop);
			CHECK_EQUAL(current + 1, told.section);
			stops++;
		}
	}
	CHECK(sections > 100);
	CHECK(stops > 100);
}
