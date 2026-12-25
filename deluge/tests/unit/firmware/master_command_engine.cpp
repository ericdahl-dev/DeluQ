#include "master_command_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "extern.h"
#include "gui/ui/browser/sample_browser.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/root_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/performance_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/encoders.h"
#include "master_command.h"
#include "mix_command.h"
#include "mix_command_engine.h"
#include "model/clip/clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "playback/section_sequence.h"
#include "processing/stem_export/stem_export.h"
#include "scheduler_api.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>

// buttons.cpp's own, which its header doesn't declare.
namespace Buttons {
extern bool shiftCurrentlyPressed;
extern bool buttonStates[NUM_BUTTON_COLS + 1][NUM_BUTTON_ROWS];
} // namespace Buttons

namespace params = deluge::modulation::params;

namespace master_command {
namespace {
using engine_status::Master;

mix_command::Carry volume;
Detents detents;
Spill spill;
Master::Does lastDid = Master::Does::nothing;

/// Whether a button the Deluge knows is held, but for Shift.
bool buttonHeld() {
	for (int x = 0; x < NUM_BUTTON_COLS; x++) {
		for (int y = 0; y < NUM_BUTTON_ROWS; y++) {
			if (Buttons::buttonStates[x][y] && deluge::hid::button::fromXY(x, y) != deluge::hid::button::SHIFT) {
				return true;
			}
		}
	}
	return false;
}

/// The UI modes that no hand holds: a view sliding, zooming or changing to another, and a recording's count-in. Were the
/// knob SELECT in them, a turn as a view opens would load another preset.
constexpr uint32_t kPassing[] = {UI_MODE_HORIZONTAL_ZOOM,
                                 UI_MODE_VERTICAL_SCROLL,
                                 UI_MODE_INSTRUMENT_CLIP_COLLAPSING,
                                 UI_MODE_INSTRUMENT_CLIP_EXPANDING,
                                 UI_MODE_NOTEROWS_EXPANDING_OR_COLLAPSING,
                                 UI_MODE_AUDIO_CLIP_EXPANDING,
                                 UI_MODE_AUDIO_CLIP_COLLAPSING,
                                 UI_MODE_EXPLODE_ANIMATION,
                                 UI_MODE_IMPLODE_ANIMATION,
                                 UI_MODE_ANIMATION_FADE,
                                 UI_MODE_RECORD_COUNT_IN};
bool passing() {
	uint32_t const mode = currentUIMode & ~uint32_t(UI_MODE_HORIZONTAL_SCROLL);
	return mode == UI_MODE_NONE || std::ranges::find(kPassing, mode) != std::end(kPassing);
}

/// Note view with only its playing pads held: they are notes, not a hold.
bool notesPlayed() {
	return getRootUI() == &deluge::gui::keyboardScreen && isUIModeActiveExclusively(UI_MODE_AUDITIONING);
}

/// What the knob does without Shift.
Master::Does does() {
	if (currentSong == nullptr || getRootUI() == nullptr || stemExport.processStarted) {
		return Master::Does::nothing; // Songs are being swapped, or stems exported: the firmware takes no turns then
	}
	if (mix_command::menuOpen()) {
		return Master::Does::menu;
	}
	if (buttonHeld() || !(passing() || notesPlayed())) {
		return Master::Does::held;
	}
	// A default being edited in Performance view: SELECT sets the last pad pressed, let go or not
	if (getRootUI() == &performanceView && performanceView.defaultEditingMode && !performanceView.editingParam
	    && performanceView.lastPadPress.isActive) {
		return Master::Does::held;
	}
	return Master::Does::volume;
}

/// The section Session::armNextSection() would arm after this one, found as it finds it, arming nothing: or nothing, when it
/// would stop every clip. MasterCommand's TheNextSectionToldIsTheOneArmed compares the two.
std::optional<int32_t> sectionAfter(int32_t old) {
	auto& clips = currentSong->sessionClips;
	auto const takesPart = [](int32_t section) { return currentSong->sections[section].num_repetitions != LAUNCH_EXCLUSIVE; };
	int32_t next = -1;
	if (currentSong->sessionLayout == SessionLayoutType::SessionLayoutTypeRows) {
		if (clips.getClipAtIndex(0)->section != old) {
			int32_t before = -1;
			for (int32_t c = 1; c < clips.getNumElements(); c++) {
				if (int32_t const section = clips.getClipAtIndex(c - 1)->section; takesPart(section)) {
					before = section;
				}
				if (clips.getClipAtIndex(c)->section == old && before >= 0) {
					next = before;
					break;
				}
			}
		}
	}
	else {
		std::array<bool, kMaxNumSections> populated{};
		bool const loop = loopSongPlaybackAllowed();
		for (int32_t c = 0; loop && c < clips.getNumElements(); c++) {
			Clip* const clip = clips.getClipAtIndex(c);
			if (clip->section < kMaxNumSections && clip->launchStyle != LaunchStyle::FILL) {
				populated[clip->section] = true;
			}
		}
		next = nextSectionInSequence(old, kMaxNumSections, loop,
		                             [&](int32_t section) { return takesPart(section) && (!loop || populated[section]); });
	}
	if (next < 0) {
		return std::nullopt;
	}
	for (int32_t c = 0; c < clips.getNumElements(); c++) {
		Clip* const clip = clips.getClipAtIndex(c);
		if (clip->section == next && clip->launchStyle != LaunchStyle::FILL) {
			return next;
		}
	}
	return std::nullopt; // Armed with no clip in it: everything stops
}

/// In a menu: what pressing the knob does, the item that is up being a file, a folder, a choice or a menu's.
Master::Press press() {
	UI* const ui = getCurrentUI();
	if (ui->getUIType() == UIType::CONTEXT_MENU) {
		return Master::Press::choose;
	}
	if (ui == &soundEditor) {
		return Master::Press::open;
	}
	if (ui == &loadSongUI || ui == &loadInstrumentPresetUI || ui == &sampleBrowser) {
		FileItem const* const item = Browser::getCurrentFileItem();
		return item == nullptr ? Master::Press::none : item->isFolder ? Master::Press::open : Master::Press::load;
	}
	return Master::Press::none;
}

/// Loops until what is armed happens, and what that is.
void loopsUntil(Master& master) {
	master.shift = Master::Shift::loops;
	master.loops = uint16_t(std::max<int32_t>(session.numRepeatsTilLaunch, 0));
	if (session.switchToArrangementAtLaunchEvent) {
		return;
	}
	// What goes on after it: every clip on is armed to stop, and none that is off to start
	bool goesOn = false;
	for (int32_t c = 0; c < currentSong->sessionClips.getNumElements(); c++) {
		Clip const* const clip = currentSong->sessionClips.getClipAtIndex(c);
		goesOn |= clip->activeIfNoSolo == (clip->armState == ArmState::OFF);
	}
	if (!goesOn) {
		master.thenStops = true;
	}
	else if (session.lastSectionArmed < kMaxNumSections) {
		master.section = uint8_t(session.lastSectionArmed + 1);
	}
}

void inSession(Master& master) {
	if (!session.hasPlaybackActive()) {
		master.why = Master::Why::notPlaying;
		return;
	}
	if (session.launchEventAtSwungTickCount != 0) {
		loopsUntil(master);
		return;
	}
	int32_t const current = session.getCurrentSection();
	if (current >= SECTION_OUT_OF_RANGE) {
		master.why = Master::Why::noOneSection;
		return;
	}
	std::optional<int32_t> const next = sectionAfter(current);
	master.shift = next ? Master::Shift::section : Master::Shift::stop;
	master.section = uint8_t(next.value_or(current) + 1);
}

void inArranger(Master& master) {
	if (session.hasPlaybackActive() && session.launchEventAtSwungTickCount != 0
	    && session.switchToArrangementAtLaunchEvent) {
		loopsUntil(master);
	}
}

/// What a turn does with Shift where it is the volume without.
void withShift(Master& master) {
	RootUI* const root = getRootUI();
	if (notesPlayed()) {
		master.why = Master::Why::padsHeld;
	}
	else if (currentUIMode != UI_MODE_NONE) {
		// Nothing as a view opens or closes
	}
	else if (root == &sessionView || (root == &performanceView && currentSong->lastClipInstanceEnteredStartPos == -1)) {
		inSession(master);
	}
	else if (root == &arrangerView || root == &performanceView) {
		inArranger(master);
	}
	else if (root == &automationView) {
		master.shift = automationView.inNoteEditor() ? Master::Shift::nothing : Master::Shift::parameter;
	}
	else if (root == &audioClipView) {
		master.shift = Master::Shift::mode;
	}
	else if (root == &instrumentClipView || root == &deluge::gui::keyboardScreen) {
		Clip const* const clip = getCurrentClip();
		if (clip == nullptr || clip->output == nullptr) {
			return;
		}
		OutputType const type = clip->output->type;
		master.shift = type == OutputType::MIDI_OUT || type == OutputType::CV ? Master::Shift::channel : Master::Shift::preset;
	}
}

ModelStackWithAutoParam* songVolume(char* memory) {
	return currentSong->setupModelStackWithSongAsTimelineCounter(memory)->getUnpatchedAutoParamFromId(
	    params::UNPATCHED_VOLUME);
}
int32_t knobPosition(ModelStackWithAutoParam* stack) {
	return stack->paramCollection->paramValueToKnobPos(stack->paramCollection->getValueForControl(stack), stack);
}

/// While it lives, the views see no Shift: with it the automation view goes five parameters at a time, and an audio clip
/// changes its track. Only around a turn that waits for nothing, or Shift let go meanwhile would come back.
struct NoShift {
	bool const pressed = std::exchange(Buttons::shiftCurrentlyPressed, false);
	deluge::hid::button::KnownButtons static constexpr kShift = deluge::hid::button::SHIFT;
	bool& state = Buttons::buttonStates[deluge::hid::button::toXY(kShift).x][deluge::hid::button::toXY(kShift).y];
	bool const down = std::exchange(state, false);
	NoShift() = default;
	NoShift(NoShift const&) = delete;
	NoShift& operator=(NoShift const&) = delete;
	~NoShift() {
		Buttons::shiftCurrentlyPressed = pressed;
		state = down;
	}
};

/// Shift + Master: the Deluge's plain SELECT.
void selectWithoutShift(int turned) {
	Buttons::ignoreCurrentShiftForSticky(); // Shift was used: letting go of it doesn't latch it
	auto const by = int8_t(std::clamp(turned, -128, 127)); // As interpretEncoders() narrows it
	if (getRootUI() == &automationView || getRootUI() == &audioClipView) {
		NoShift const hidden;
		getCurrentUI()->selectEncoderAction(by);
	}
	else { // Presets and sections don't look at Shift, and a preset is read from the card
		getCurrentUI()->selectEncoderAction(by);
	}
}

} // namespace

bool changed() {
	static Master::Does toldDoes = Master::Does::nothing;
	static bool toldShift = false;
	Master::Does const now = does();
	bool const shift = Buttons::isShiftButtonPressed();
	return std::exchange(toldDoes, now) != now | std::exchange(toldShift, shift) != shift;
}

void collect(Master& master) {
	master = {};
	master.does = does();
	master.shiftHeld = Buttons::isShiftButtonPressed();
	if (currentSong == nullptr) {
		return;
	}
	alignas(8) char memory[MODEL_STACK_MAX_SIZE];
	master.volume = uint8_t(std::clamp<int32_t>(knobPosition(songVolume(memory)) + 64, 0, 128));
	if (master.does == Master::Does::volume) {
		withShift(master);
	}
	else if (master.does == Master::Does::menu) {
		master.press = press();
	}
}

void forgetSong() {
	volume = {};
	detents = {};
}

} // namespace master_command

namespace command_path {

bool act(TurnMaster const& command, bool songIsGone) {
	using namespace master_command;
	double const now = getSystemTime();
	Master::Does const doing = songIsGone ? Master::Does::nothing : does();
	bool const shifted = doing == Master::Does::volume && Buttons::isShiftButtonPressed();
	if (Master::Does const did = shifted ? Master::Does::nothing : doing; did != lastDid) { // Steps short of a detent are the last's
		lastDid = did;
		detents = {};
		volume = {};
	}
	if (doing != Master::Does::volume || shifted) {
		spill.scrolled(command.grip, now);
	}
	if (shifted) {
		Master master;
		collect(master);
		if (master.shift == Master::Shift::nothing) {
			detents = {};
			return false;
		}
		if (int const turned = detents.take(command.steps); turned != 0) {
			selectWithoutShift(turned);
			return true;
		}
		return false;
	}
	switch (doing) {
	case Master::Does::menu:
	case Master::Does::held:
		// Counted as from the Deluge's own encoder, and taken by its task next, with whatever the firmware looks at then:
		// what is held isn't let go before (turns_in_order.h)
		if (int const turned = detents.take(command.steps); turned != 0) {
			deluge::hid::encoders::select.restore(turned);
		}
		return false;
	case Master::Does::volume: {
		if (spill.drops(command.grip, now)) {
			volume = {};
			return false;
		}
		int32_t const positions = volume.positions(command.steps);
		if (positions == 0) {
			return false;
		}
		alignas(8) char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* const turned = songVolume(memory);
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, positions); // The parameter-edit seam, as the Mix page's volumes
		return true;
	}
	default: return false;
	}
}

} // namespace command_path
