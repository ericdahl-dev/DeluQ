#include "song_compressor_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "dsp/compressor/rms_feedback.h"
#include "gui/ui/ui.h"
#include "gui/views/view.h"
#include "hosted_command_engine.h"
#include "memory/general_memory_allocator.h"
#include "mix_command.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/consequence/consequence.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "scheduler_api.h"
#include "util/functions.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <utility>

namespace song_compressor {
namespace {

using command_path::SongControl;
constexpr int kControls = engine_status::SongPage::kControls;
static_assert(kControls == int(SongControl::blend) + 1);

/// A knob's positions, 0 to this, each 2^24 of the firmware's value; the last is the largest value there is. RATIO stops one
/// short, as the Deluge's menu does: at the very end the firmware's ratio is a division by zero.
constexpr int32_t kTop = 128;
constexpr int32_t mostOf(SongControl control) {
	return control == SongControl::ratio ? kTop - 1 : kTop;
}

int32_t get(RMSFeedbackCompressor& compressor, SongControl control) {
	switch (control) {
	case SongControl::threshold: return compressor.getThreshold();
	case SongControl::ratio: return compressor.getRatio();
	case SongControl::attack: return compressor.getAttack();
	case SongControl::release: return compressor.getRelease();
	case SongControl::sidechainHpf: return compressor.getSidechain();
	case SongControl::blend: return compressor.getBlend();
	}
	return 0;
}
void set(RMSFeedbackCompressor& compressor, SongControl control, int32_t value) {
	switch (control) {
	case SongControl::threshold: compressor.setThreshold(value); break;
	case SongControl::ratio: compressor.setRatio(value); break;
	case SongControl::attack: compressor.setAttack(value); break;
	case SongControl::release: compressor.setRelease(value); break;
	case SongControl::sidechainHpf: compressor.setSidechain(value); break;
	case SongControl::blend: compressor.setBlend(value); break;
	}
}

/// The knob position a value is at. What is past the last step is the end, as the firmware's own BLEND has it.
int32_t positionOf(int32_t value) {
	return value > (127 << 24) ? kTop : std::max<int32_t>(value, 0) >> 24;
}
int32_t valueOf(int32_t position) {
	return position >= kTop ? ONE_Q31 : position << 24;
}

using Values = std::array<int32_t, kControls>;
Values valuesOf(Song* song) {
	Values values{};
	for (int i = 0; i < kControls; i++) {
		values[size_t(i)] = get(song->globalEffectable.compressor, SongControl(i));
	}
	return values;
}

Values loaded{};                                  ///< The song's six as it was loaded or made
std::array<mix_command::Carry, kControls> carries{}; ///< Each encoder's steps short of a position

void forgetTurns() {
	carries.fill({});
}

/// Why the compressor does nothing, or empty. BLEND first: with none of it in the mix the threshold doesn't matter.
char const* offOf(Values const& values) {
	return positionOf(values[size_t(SongControl::blend)]) == 0       ? "NO BLEND"
	       : positionOf(values[size_t(SongControl::threshold)]) == 0 ? "NO THRESH"
	                                                                 : "";
}
/// Whether a control does nothing while the compressor is off. Never THRESH and BLEND, each of which can be the one that
/// switches it on: were each to wait for the other, a song with both at 0 couldn't be.
bool waits(SongControl control) {
	return control != SongControl::threshold && control != SongControl::blend;
}

/// A step is held in a clip's view: a turn is meant for the step, and the song has none.
bool stepHeld() {
	return view.modLength != 0;
}

/// The value as the firmware's formulas have it (rms_feedback.h), but for the threshold, which has no unit there.
void say(SongControl control, int32_t value, char (&text)[16]) {
	int32_t const position = positionOf(value);
	double const part = double(value) / ONE_Q31f;
	auto const whole = [](double x) { return int(std::floor(x + 0.5)); };
	switch (control) {
	case SongControl::threshold:
		position == 0 ? snprintf(text, sizeof text, "OFF")
		              : snprintf(text, sizeof text, "%d", std::max(1, int(position) * 50 / 128));
		break;
	case SongControl::ratio: {
		if (position >= kTop) { // A gold knob of the Deluge gets there
			snprintf(text, sizeof text, "INF:1");
			break;
		}
		double const ratio = 1 / (0.5 - part / 2);
		ratio < 9.95 ? snprintf(text, sizeof text, "%d.%d:1", whole(ratio * 10) / 10, whole(ratio * 10) % 10)
		             : snprintf(text, sizeof text, "%d:1", whole(ratio));
		break;
	}
	case SongControl::attack: {
		int const tenths = whole((0.5 + (std::exp(2 * part) - 1) * 10) * 10);
		snprintf(text, sizeof text, "%d.%d ms", tenths / 10, tenths % 10);
		break;
	}
	case SongControl::release:
		snprintf(text, sizeof text, "%d ms", whole(50 + (std::exp(2 * part) - 1) * 50));
		break;
	case SongControl::sidechainHpf:
		position == 0 ? snprintf(text, sizeof text, "OFF")
		              : snprintf(text, sizeof text, "%d Hz", std::max(1, whole((std::exp(1.5 * part) - 1) * 30)));
		break;
	case SongControl::blend:
		snprintf(text, sizeof text, "%d %%", position == 0 ? 0 : std::max(1, int(position) * 100 / 128));
		break;
	}
}

/// The largest reading of the last tenth of a second and of the one before it: whoever reads the state ten times a second
/// misses none, however often it is published between.
constexpr double kSpan = 0.1;
struct Window {
	uint8_t now = 0, before = 0;
	double since = 0;
} window;

/// The knobs as last described, so their texts are made again only when one has moved.
struct Seen {
	bool any = false;
	Values values{}, loaded{};
	engine_status::DeviceControl controls[kControls]{};
} seen;

/// A knob as it was before an edit, for undo: it is no param of the Deluge's, so none of the firmware's own consequences keeps
/// it. Reverting swaps it with the value there, so the same one undoes and redoes. The firmware wipes its log as a song
/// goes; it is checked all the same.
class ConsequenceSongCompressor final : public Consequence {
public:
	static constexpr uint8_t kType = 201; ///< None of Consequence's own, nor a hosted setting's (200)
	ConsequenceSongCompressor(Song* song, SongControl control, int32_t value)
	    : song_(song), control_(control), value_(value) {
		type = kType;
	}
	[[nodiscard]] bool isFor(SongControl control) const { return control == control_; }
	Error revert(TimeType /*time*/, ModelStack* /*modelStack*/) override {
		if (song_ == currentSong) {
			RMSFeedbackCompressor& compressor = song_->globalEffectable.compressor;
			int32_t const now = get(compressor, control_);
			set(compressor, control_, value_);
			value_ = now;
			forgetTurns();
		}
		return Error::NONE;
	}

private:
	Song* song_;
	SongControl control_;
	int32_t value_;
};

/// The knob as it is now goes into that undo step, unless the step has an older value of it. Without the memory the edit is
/// made all the same, and can't be undone.
void keepForUndo(Action* action, SongControl control) {
	if (action == nullptr) {
		return; // Recording into the Arranger: the firmware keeps no step then
	}
	for (Consequence* has = action->firstConsequence; has != nullptr; has = has->next) {
		if (has->type == ConsequenceSongCompressor::kType
		    && static_cast<ConsequenceSongCompressor*>(has)->isFor(control)) {
			return;
		}
	}
	if (void* const memory = GeneralMemoryAllocator::get().allocLowSpeed(sizeof(ConsequenceSongCompressor))) {
		action->addConsequence(new (memory) ConsequenceSongCompressor(
		    currentSong, control, get(currentSong->globalEffectable.compressor, control)));
	}
}
} // namespace

void newSong() {
	forgetTurns();
	seen = {};
	window = {};
	loaded = currentSong != nullptr ? valuesOf(currentSong) : Values{};
}

void sample() {
	double const now = getSystemTime();
	if (double const past = now - window.since; past >= kSpan) {
		window.before = past < 2 * kSpan ? window.now : 0;
		window.now = 0;
		window.since = now;
	}
	if (currentSong != nullptr) {
		window.now = std::max(window.now, currentSong->globalEffectable.compressor.gainReduction);
	}
}

void describe(engine_status::SongPage& page, engine_status::Device const& device) {
	std::memset(&page, 0, sizeof page);
	if (currentSong == nullptr) {
		return;
	}
	sample();
	Values const values = valuesOf(currentSong);
	char const* const off = offOf(values);
	if (!seen.any || seen.values != values || seen.loaded != loaded) {
		constexpr char const* kNames[kControls] = {"THRESH", "RATIO", "ATTACK", "RELEASE", "SC HPF", "BLEND"};
		seen = {.any = true, .values = values, .loaded = loaded};
		for (size_t i = 0; i < kControls; i++) {
			engine_status::DeviceControl& control = seen.controls[i];
			snprintf(control.name, sizeof control.name, "%s", kNames[i]);
			say(SongControl(i), values[i], control.text);
			// The knob's 0 to 2^31 over the whole 32-bit range, as a control's
			control.value = static_cast<int32_t>(2 * int64_t(values[i]) - (int64_t{1} << 31));
			control.presetValue = static_cast<int32_t>(2 * int64_t(loaded[i]) - (int64_t{1} << 31));
			control.position = static_cast<uint8_t>(positionOf(values[i]));
			control.preset = static_cast<uint8_t>(positionOf(loaded[i]));
			control.idle = off[0] != 0 && waits(SongControl(i));
			control.state = values[i] != loaded[i] ? engine_status::DeviceControl::State::set
			                                       : engine_status::DeviceControl::State::unset;
			snprintf(control.why, sizeof control.why, "%s", control.idle ? off : "");
		}
	}
	std::memcpy(page.controls, seen.controls, sizeof page.controls);
	snprintf(page.off, sizeof page.off, "%s", off);
	// The firmware's number is nepers times 16 (its comment takes a neper for 4 dB, but the gain is exp() of it): 0.5429 dB
	page.reduction = static_cast<int16_t>((int32_t(std::max(window.now, window.before)) * 5429 + 500) / 1000);
	page.masterGlue = runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::MasterGlue);
	page.clipView = rootUIIsClipMinderScreen();
	page.stepHeld = stepHeld();
	if (page.clipView) {
		return; // The gold knobs are the clip's
	}
	if (device.engine == 0) {
		page.whose = device.whose;
		std::memcpy(page.gold, device.gold, sizeof page.gold);
	}
	else {
		hosted_command::describeGoldKnobs(page.whose, page.gold);
	}
}

} // namespace song_compressor

namespace command_path {

bool act(TurnSong const& command) {
	using namespace song_compressor;
	RMSFeedbackCompressor& compressor = currentSong->globalEffectable.compressor;
	if (stepHeld() || (waits(command.control) && offOf(valuesOf(currentSong))[0] != 0)) {
		return false;
	}
	size_t const i = size_t(command.control);
	int32_t const now = positionOf(get(compressor, command.control));
	int32_t const turned = carries[i].positions(command.steps);
	int32_t const to = std::clamp<int32_t>(now + turned, 0, mostOf(command.control));
	if (turned == 0 || to == now || (turned > 0 && to < now)) { // The last: RATIO past its end, by a gold knob
		return false;
	}
	keepForUndo(actionLogger.getNewAction(ActionType::PARAM_UNAUTOMATED_VALUE_CHANGE, ActionAddition::ALLOWED),
	            command.control);
	// Back at the loaded position it is the loaded value exactly, which needn't be a whole position
	set(compressor, command.control, to == positionOf(loaded[i]) ? loaded[i] : valueOf(to));
	return true;
}

bool act(ResetSong const& command) {
	using namespace song_compressor;
	RMSFeedbackCompressor& compressor = currentSong->globalEffectable.compressor;
	int32_t const own = loaded[size_t(command.control)];
	if (stepHeld() || get(compressor, command.control) == own) {
		return false; // Nothing changed: nothing to put back
	}
	keepForUndo(actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED), command.control);
	set(compressor, command.control, own);
	actionLogger.closeAction(ActionType::MISC);
	forgetTurns();
	return true;
}

} // namespace command_path
