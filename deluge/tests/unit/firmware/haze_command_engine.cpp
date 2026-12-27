#include "haze_command_engine.h"
#include "command_path_engine.h"
#include "drum_command_engine.h"
#include "gui/views/view.h"
#include "haze/haze_song.h"
#include "hid/display/display.h"
#include "memory/general_memory_allocator.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/consequence/consequence.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "scheduler_api.h"
#include <algorithm>
#include <array>
#include <new>

namespace haze_command {
namespace {
using namespace hosted::haze;

constexpr int32_t kStepsOver = 192; ///< Push 2 steps from one end of a control to the other
constexpr int32_t kStepsAValue = 12;
constexpr int32_t kRest = 12;       ///< At a center

Settings loaded; ///< The song's, as it was loaded or made

/// Steps to values of a control, with what is short of one kept.
struct Turning {
	int32_t units = 0;
	int32_t resting = 0;

	/// Where the control is after these steps, from where it is now. perStep and perValue: units. rest: a value it stays at
	/// for kRest steps, or none.
	int32_t to(int32_t from, int32_t steps, int32_t perStep, int32_t perValue, Range range, int32_t rest) {
		int32_t const way = steps < 0 ? -1 : 1;
		if ((units > 0 && way < 0) || (units < 0 && way > 0)) {
			units = 0;
		}
		if (from != rest || lastWay_ != way) {
			resting = 0;
		}
		lastWay_ = way;
		for (int32_t left = std::min(std::abs(steps), 2 * kStepsOver); left > 0; left--) {
			if (resting > 0) {
				resting--;
				continue;
			}
			units += way * perStep;
			int32_t const whole = units / perValue;
			if (whole == 0) {
				continue;
			}
			units -= whole * perValue;
			from = std::clamp<int32_t>(from + whole, range.least, range.most);
			if (from == rest) {
				units = 0;
				resting = kRest;
			}
		}
		return from;
	}

private:
	int32_t lastWay_ = 0;
};
constexpr int32_t kNoRest = INT32_MIN;
std::array<Turning, kControls> turnings;
Turning shareTurning;
SoundDrum const* shareTurned = nullptr;
double tendedAt = 0;

void forgetTurns() {
	turnings.fill({});
	shareTurning = {};
}

/// A step is held in a clip's view: a turn is meant for the step, and HAZE has none.
bool stepHeld() {
	return view.modLength != 0;
}

double sixteenth() {
	return currentSong->getSixteenthNoteLength() * double(playbackHandler.getTimePerInternalTickFloat());
}

/// After any change: the sound made or let go of.
void prepare() {
	currentSong->haze.prepare(anySends(*currentSong));
}

bool isThere(Output const* wanted) {
	for (Output const* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output == wanted) {
			return true;
		}
	}
	return false;
}
Kit* kitOf(SoundDrum const* wanted) {
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type != OutputType::KIT) {
			continue;
		}
		for (Drum const* drum = static_cast<Kit*>(output)->firstDrum; drum != nullptr; drum = drum->next) {
			if (drum->type == DrumType::SOUND && static_cast<SoundDrum const*>(drum) == wanted) {
				return static_cast<Kit*>(output);
			}
		}
	}
	return nullptr;
}

void shareEdited(Kit& kit) {
	kit.beenEdited(); // Keep the kit if another preset is previewed
	refreshShares(kit);
}

/// What HAZE had before an edit, for undo: all its settings, or one track's send, or one drum's share. None of them is a param,
/// so none of the firmware's own consequences keeps them. Reverting swaps it with what is there, so the same one undoes and
/// redoes. The firmware wipes its log as a song goes; that, and that the track or drum is still there, is checked all the same.
class ConsequenceHaze final : public Consequence {
public:
	static constexpr uint8_t kType = 202; ///< None of Consequence's own, nor the song's compressor's (201)
	explicit ConsequenceHaze(Settings const& settings) : settings_(settings) { type = kType; }
	explicit ConsequenceHaze(Output* output) : output_(output), value_(output->hazeSend.amount) { type = kType; }
	explicit ConsequenceHaze(SoundDrum* drum) : drum_(drum), value_(drum->hazeShare.percent) { type = kType; }
	[[nodiscard]] bool isFor(Output const* output, SoundDrum const* drum) const {
		return output == output_ && drum == drum_;
	}
	Error revert(TimeType /*time*/, ModelStack* /*modelStack*/) override {
		if (song_ != currentSong) {
			return Error::NONE;
		}
		if (drum_ != nullptr) {
			if (Kit* const kit = kitOf(drum_)) {
				std::swap(value_, drum_->hazeShare.percent);
				shareEdited(*kit);
			}
		}
		else if (output_ == nullptr) {
			std::swap(settings_, currentSong->haze.settings);
		}
		else if (isThere(output_)) {
			std::swap(value_, output_->hazeSend.amount);
		}
		forgetTurns();
		prepare();
		return Error::NONE;
	}

private:
	Song* song_ = currentSong;
	Settings settings_;
	Output* output_ = nullptr;
	SoundDrum* drum_ = nullptr;
	uint8_t value_ = 0;
};

/// What an edit is about to change goes into that undo step, unless the step has an older one of it. Without the memory the
/// edit is made all the same, and can't be undone.
template <typename What>
void keepForUndo(Action* action, What&& what, Output const* output = nullptr, SoundDrum const* drum = nullptr) {
	if (action == nullptr) {
		return; // Recording into the Arranger: the firmware keeps no step then
	}
	for (Consequence* has = action->firstConsequence; has != nullptr; has = has->next) {
		if (has->type == ConsequenceHaze::kType && static_cast<ConsequenceHaze*>(has)->isFor(output, drum)) {
			return;
		}
	}
	if (void* const memory = GeneralMemoryAllocator::get().allocLowSpeed(sizeof(ConsequenceHaze))) {
		action->addConsequence(new (memory) ConsequenceHaze(what));
	}
}
/// A turn's undo step: one with the other turns of the touch (command_path::NewEdit).
Action* turnsStep() {
	return actionLogger.getNewAction(ActionType::PARAM_UNAUTOMATED_VALUE_CHANGE, ActionAddition::ALLOWED);
}
/// One of its own.
Action* ownStep() {
	return actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
}

SoundDrum* drumAt(int track, int place) {
	Output* const output = track >= 0 && track < currentSong->getNumOutputs() ? currentSong->getOutputFromIndex(track) : nullptr;
	if (output == nullptr || output->type != OutputType::KIT || place < 0) {
		return nullptr;
	}
	Drum* const drum = static_cast<Kit*>(output)->getDrumFromIndexAllowNull(place);
	return drum != nullptr && drum->type == DrumType::SOUND ? static_cast<SoundDrum*>(drum) : nullptr;
}

/// Whether a control does nothing now: all but RETURN while that is off, and FEEDBACK while nothing goes in.
bool idle(Control control) {
	hosted::haze::Part const& haze = currentSong->haze;
	return (haze.settings.off() && control != Control::level) || (haze.frozen() && control == Control::feedback);
}

bool set(Control control, int32_t value, Action* (*step)()) {
	Settings& settings = currentSong->haze.settings;
	if (value == settings.get(control)) {
		return false;
	}
	keepForUndo(step(), settings);
	settings.set(settings.mode, control, value);
	prepare();
	return true;
}
} // namespace

void newSong() {
	forgetTurns();
	shareTurned = nullptr;
	loaded = currentSong != nullptr ? currentSong->haze.settings : Settings{};
}

void tend() {
	if (double const now = getSystemTime(); now - tendedAt >= 0.1 || now < tendedAt) {
		tendedAt = now;
		prepare();
	}
}

bool turnSend(Output& output, int32_t positions) {
	int32_t const to = std::clamp<int32_t>(output.hazeSend.amount + positions, 0, kMostSend);
	if (stepHeld() || !canSend(output) || to == output.hazeSend.amount) {
		return false;
	}
	keepForUndo(turnsStep(), &output, &output);
	output.hazeSend.amount = uint8_t(to);
	prepare();
	return true;
}

State state() {
	hosted::haze::Part const& haze = currentSong->haze;
	State now;
	now.settings = haze.settings;
	now.loaded = loaded;
	now.sends = anySends(*currentSong);
	now.frozen = haze.frozen();
	now.limited = haze.limited();
	now.sixteenth = sixteenth();
	now.timePlays = timeThatPlays(haze.settings.get(Mode::delay, Control::position), now.sixteenth);
	int32_t const loop = haze.settings.get(Mode::delay, Control::size);
	now.loopPlays = timeThatPlays(loop, now.sixteenth, Control::size);
	now.mostStepsBack = mostStepsBack(loop, now.sixteenth);
	now.stepsBack = std::min(haze.stepsBack, now.mostStepsBack);
	return now;
}

void describe(engine_status::Haze& haze) {
	State const now = state();
	Settings const& settings = now.settings;
	haze.mode = uint8_t(settings.mode);
	haze.sends = now.sends;
	haze.frozen = now.frozen;
	haze.limited = now.limited;
	haze.stepHeld = stepHeld();
	Range const times = playableTimes(now.sixteenth, Control::position);
	Range const loops = playableTimes(now.sixteenth, Control::size);
	haze.timeLeast = times.least;
	haze.timeMost = times.most;
	haze.loopLeast = loops.least;
	haze.loopMost = loops.most;
	haze.timePlays = int8_t(now.timePlays);
	haze.loopPlays = int8_t(now.loopPlays);
	haze.stepsBack = uint8_t(std::min<int32_t>(now.stepsBack, 127));
	haze.mostStepsBack = uint8_t(std::min<int32_t>(now.mostStepsBack, 127));
	auto const inMs = [](float samples) { return uint16_t(samples / 44.1f + 0.5f); };
	haze.positionMs = inMs(grainPosition(settings));
	haze.sizeMs = inMs(grainSize(settings));
	int32_t const tone = settings.get(Mode::delay, Control::smooth);
	haze.toneHz = uint16_t((tone > 50 ? toneHighpass(tone) : toneLowpass(tone)) + 0.5f);
	static_assert(engine_status::Haze::kModes == kModes && engine_status::Haze::kControls == kControls);
	for (size_t mode = 0; mode < size_t(kModes); mode++) {
		std::ranges::copy(settings.values[mode], haze.values[mode]);
		std::ranges::copy(now.loaded.values[mode], haze.loaded[mode]);
	}
	int32_t track = 0;
	for (Output const* output = currentSong->firstOutput; output != nullptr && track < engine_status::kMaxTracks;
	     output = output->next) {
		haze.trackSends[track++] = output->hazeSend.amount;
	}
	drum_command::describeShares(haze);
}

} // namespace haze_command

namespace command_path {
using namespace haze_command;

bool act(TurnHaze const& command) {
	if (command.control < 0 || command.control >= kControls || stepHeld() || idle(Control(command.control))) {
		return false;
	}
	hosted::haze::Part& haze = currentSong->haze;
	Control const control = Control(command.control);
	Turning& turning = turnings[size_t(command.control)];
	Range range = rangeOf(haze.settings.mode, control);
	bool const delay = haze.settings.mode == Mode::delay;
	if (delay && control == Control::position && haze.frozen()) {
		range = {0, int8_t(std::min(mostStepsBack(haze.settings.get(Control::size), sixteenth()), 127))};
		int32_t const from = std::min<int32_t>(haze.stepsBack, range.most);
		// Turned back is further back
		haze.stepsBack = turning.to(from, -command.steps, 1, kStepsAValue, range, kNoRest);
		return haze.stepsBack != from;
	}
	if (delay && (control == Control::position || control == Control::size)) {
		// From what sounds to the next that fits, so a turn is always heard
		double const length = sixteenth();
		range = playableTimes(length, control);
		if (range.least > range.most) {
			return false;
		}
		int32_t const plays = timeThatPlays(haze.settings.get(control), length, control);
		int32_t const to = turning.to(plays, command.steps, 1, kStepsAValue, range, kNoRest);
		return to != plays && set(control, to, turnsStep);
	}
	int32_t const rest = control == Control::pitch ? 0 : delay && control == Control::smooth ? 50 : kNoRest;
	return set(control,
	           turning.to(haze.settings.get(control), command.steps, range.most - range.least, kStepsOver, range, rest),
	           turnsStep);
}

bool act(ResetHaze const& command) {
	if (command.control < 0 || command.control >= kControls || stepHeld()) {
		return false;
	}
	hosted::haze::Part& haze = currentSong->haze;
	Control const control = Control(command.control);
	turnings[size_t(command.control)] = {};
	if (haze.settings.mode == Mode::delay && control == Control::position && haze.frozen()) {
		return std::exchange(haze.stepsBack, 0) != 0;
	}
	bool const changed = set(control, loaded.get(haze.settings.mode, control), ownStep);
	actionLogger.closeAction(ActionType::MISC);
	return changed;
}

bool act(ChooseHaze const& command) {
	Settings& settings = currentSong->haze.settings;
	if (command.mode < 0 || command.mode >= kModes || Mode(command.mode) == settings.mode || stepHeld()) {
		return false;
	}
	keepForUndo(ownStep(), settings);
	actionLogger.closeAction(ActionType::MISC);
	settings.mode = Mode(command.mode);
	forgetTurns();
	prepare();
	return true;
}

bool act(FreezeHaze const& command) {
	hosted::haze::Part& haze = currentSong->haze;
	if (command.on == haze.frozen()) {
		return false;
	}
	if (command.on) {
		bool const sends = anySends(*currentSong);
		if (!sends || haze.settings.off()) {
			display->displayPopup(sends ? "HAZE's return is off" : "Nothing to freeze:\nNo track sends");
			return false;
		}
		prepare();
	}
	bool const done = haze.freeze(command.on);
	prepare();
	return done;
}

bool act(TurnShare const& command) {
	SoundDrum* const drum = drumAt(command.track, command.drum);
	if (drum == nullptr || stepHeld()) {
		return false;
	}
	if (std::exchange(shareTurned, drum) != drum) {
		shareTurning = {};
	}
	int32_t const to =
	    shareTurning.to(drum->hazeShare.percent, command.steps, kFullShare, kStepsOver, {0, kFullShare}, kNoRest);
	if (to == drum->hazeShare.percent) {
		return false;
	}
	keepForUndo(turnsStep(), drum, nullptr, drum);
	drum->hazeShare.percent = uint8_t(to);
	shareEdited(*kitOf(drum));
	prepare();
	return true;
}

bool act(ResetShare const& command) {
	SoundDrum* const drum = drumAt(command.track, command.drum);
	if (drum == nullptr || stepHeld() || drum->hazeShare.percent == drum->hazeShare.loaded) {
		return false;
	}
	keepForUndo(ownStep(), drum, nullptr, drum);
	actionLogger.closeAction(ActionType::MISC);
	drum->hazeShare.percent = drum->hazeShare.loaded;
	shareEdited(*kitOf(drum));
	prepare();
	return true;
}

} // namespace command_path
