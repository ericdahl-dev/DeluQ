#include "hosted_command_engine.h"
#include "command_path_engine.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/view.h"
#include "control_curves.h"
#include "hosted_slot.h"
#include "mix_command.h"
#include "mix_command_engine.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/kit.h"
#include "model/instrument/midi_instrument.h"
#include "model/note/note_row.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "modulation/params/param_node.h"
#include "modulation/params/param_set.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "util/functions.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace params = deluge::modulation::params;

namespace hosted_command {
namespace {

constexpr int kControls = engine_status::Device::kControls;
static_assert(kControls == hosted::Engine::kControls);

// Each encoder between two turns: the steps are the surface's, the positions the firmware's.
mix_command::Carry carries[kControls]{};
mix_command::CenterStop centers[kControls]{}; ///< For a control with a center
int32_t settingSteps[kControls]{};          ///< For a control with settings: steps short of the next one
/// The sound those are for: another one's steps short of a position aren't this one's.
Sound const* carriedFor = nullptr;

void forgetTurns() {
	std::ranges::fill(carries, mix_command::Carry{});
	std::ranges::fill(centers, mix_command::CenterStop{});
	std::ranges::fill(settingSteps, 0);
}

/// The sound the page's encoders turn: the current clip's track, if it is a synth with a hosted engine, or that kit's
/// selected drum, if it has one and Affect Entire is off (as the Deluge's gold knobs turn the drum then).
struct Target {
	Sound* sound = nullptr;
	Clip* clip = nullptr;
	int32_t track = -1; ///< In the song's outputs
	ModControllable* controllable = nullptr;
	ParamManager* params = nullptr; ///< The clip's, or for a drum its row's
	NoteRow* row = nullptr;         ///< A drum's row in the clip
	int32_t rowIndex = 0;
	char const* drumName = nullptr; ///< For a drum
};
Target target() {
	Clip* const clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr;
	if (clip == nullptr || clip->output == nullptr) {
		return {};
	}
	Target at{.clip = clip, .track = 0};
	for (Output const* o = currentSong->firstOutput; o != nullptr && o != clip->output; o = o->next) {
		at.track++;
	}
	if (clip->output->type == OutputType::SYNTH) {
		auto* const sound = static_cast<SoundInstrument*>(clip->output);
		at.sound = sound;
		at.controllable = sound;
		at.params = &clip->paramManager;
	}
	else if (clip->output->type == OutputType::KIT) {
		auto* const kitClip = static_cast<InstrumentClip*>(clip);
		Drum* const drum = static_cast<Kit*>(clip->output)->selectedDrum;
		if (kitClip->affectEntire || drum == nullptr || drum->type != DrumType::SOUND) {
			return {};
		}
		auto* const sound = static_cast<SoundDrum*>(drum);
		at.row = kitClip->getNoteRowForDrum(drum, &at.rowIndex);
		if (at.row == nullptr) {
			return {}; // The drum has no row in this clip
		}
		at.sound = sound;
		at.controllable = sound;
		at.params = &at.row->paramManager;
		at.drumName = sound->drumName.c_str();
	}
	else {
		return {};
	}
	if (!at.sound->hosted_ || at.params->getUnpatchedParamSet() == nullptr) {
		return {};
	}
	return at;
}

/// The model stack a param of that sound is found with.
ModelStackWithThreeMainThings* stackOf(Target const& at, char* memory) {
	ModelStackWithTimelineCounter* const withClip = setupModelStackWithTimelineCounter(memory, currentSong, at.clip);
	return at.row != nullptr ? withClip->addNoteRow(at.rowIndex, at.row)->addOtherTwoThings(at.controllable, at.params)
	                         : withClip->addOtherTwoThingsButNoNoteRow(at.controllable, at.params);
}

/// A param value as the knob position an unpatched param's knob shows, -64 to 64 (ParamSet::paramValueToKnobPos()).
int32_t knobOf(int32_t value) {
	return std::clamp<int32_t>(int32_t((int64_t(value) + (1 << 24)) >> 25), -64, 64);
}

/// What the Deluge's two gold knobs turn now, and whose it is: as View::modEncoderAction() finds the param, and as its
/// popup names and numbers it (View::displayModEncoderValuePopup()).
void describeGoldKnobs(engine_status::Device& device) {
	using Whose = engine_status::Device::Whose;
	ModelStackWithThreeMainThings& active = view.activeModControllableModelStack;
	if (active.modControllable == nullptr || active.song != currentSong) {
		// In a kit's clip with Affect Entire off and no drum to turn: still the drum's place. In song view or the
		// Arranger, nobody's because the song's Affect Entire is off. Otherwise nobody's
		device.whose = !rootUIIsClipMinderScreen()          ? Whose::songOff
		               : device.kit && !device.affectEntire ? Whose::drum
		                                                    : Whose::none;
		return;
	}
	TimelineCounter* const counter = active.getTimelineCounterAllowNull();
	Output* const output =
	    counter != nullptr && counter != currentSong ? static_cast<Clip*>(counter)->output : nullptr;
	device.whose = output == nullptr                        ? Whose::song
	               : output->type == OutputType::KIT        ? (active.modControllable == output->toModControllable()
	                                                               ? Whose::kit
	                                                               : Whose::drum)
	               : output->type == OutputType::MIDI_OUT   ? Whose::midi
	               : output->type == OutputType::CV         ? Whose::none
	                                                        : Whose::track;
	if (device.whose == Whose::none) {
		return;
	}
	for (int knob = 0; knob < 2; knob++) {
		char memory[MODEL_STACK_MAX_SIZE];
		copyModelStack(memory, &active, sizeof(ModelStackWithThreeMainThings));
		ModelStackWithAutoParam* const param = active.modControllable->getParamFromModEncoder(
		    1 - knob, reinterpret_cast<ModelStackWithThreeMainThings*>(memory), false);
		if (param == nullptr || param->autoParam == nullptr || param->paramCollection == nullptr) {
			continue; // It turns nothing here
		}
		engine_status::GoldKnob& gold = device.gold[knob];
		params::Kind const kind = param->paramCollection->getParamKind();
		int32_t const id = param->paramId;
		if (kind == params::Kind::PATCH_CABLE) {
			ParamDescriptor descriptor;
			descriptor.data = id;
			snprintf(gold.name, sizeof gold.name, "%s->%s", sourceToStringShort(descriptor.getBottomLevelSource()),
			         params::getPatchedParamShortName(descriptor.getJustTheParam(), view.activeAudioControls()));
		}
		else if (kind == params::Kind::MIDI && output != nullptr && output->type == OutputType::MIDI_OUT) {
			std::string_view const name = static_cast<MIDIInstrument*>(output)->getNameFromCC(id);
			if (!name.empty()) {
				snprintf(gold.name, sizeof gold.name, "%.*s", int(name.size()), name.data());
			}
			else {
				snprintf(gold.name, sizeof gold.name, "CC %d", int(id));
			}
		}
		else if (kind == params::Kind::EXPRESSION) {
			snprintf(gold.name, sizeof gold.name, "%s",
			         id == X_PITCH_BEND ? "Pitch bend" : id == Z_PRESSURE ? "Channel pressure" : "Mod wheel");
		}
		else {
			snprintf(gold.name, sizeof gold.name, "%s", params::getParamDisplayName(kind, id, view.activeAudioControls()));
		}
		// On a held step the value there, as a turn would start from (View::modEncoderAction_existentParam())
		int32_t const value = view.modLength != 0 && param->timelineCounterIsSet()
		                          ? param->autoParam->getValuePossiblyAtPos(int32_t(view.modPos), param)
		                          : param->paramCollection->getValueForControl(param);
		int32_t position = param->paramCollection->paramValueToKnobPos(value, param) + kKnobPosOffset;
		if (kind == params::Kind::PATCH_CABLE) {
			position = View::convertPatchCableKnobPosToIndicatorLevel(position);
		}
		position = std::clamp<int32_t>(position, 0, kMaxKnobPos);
		gold.position = static_cast<uint8_t>(position);
		gold.number = static_cast<int16_t>(view.calculateKnobPosForDisplay(kind, id, position));
		gold.bipolar = params::isParamBipolar(kind, id);
		gold.pan = params::isParamPan(kind, id);
	}
}

// What describe() made last, and what it made it from.
struct Seen {
	Sound const* sound = nullptr;
	uint8_t engine = 0;
	int32_t positions[kControls]{};
	engine_status::Device device{};
} seen;
uint32_t made = 0;

} // namespace

void forgetSong() {
	forgetTurns();
	carriedFor = nullptr;
	seen = {};
}

uint32_t described() {
	return made;
}

void describe(engine_status::Device& device) {
	std::memset(&device, 0, sizeof device);
	if (Clip const* const clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr;
	    clip != nullptr && clip->output != nullptr && clip->output->type == OutputType::KIT) {
		device.kit = true;
		device.affectEntire = static_cast<InstrumentClip const*>(clip)->affectEntire;
	}
	Target const at = target();
	if (at.sound == nullptr) {
		if (currentSong != nullptr) {
			describeGoldKnobs(device);
		}
		if (seen.sound != nullptr || std::memcmp(&device, &seen.device, sizeof device) != 0) {
			seen = {};
			seen.device = device;
			made++;
		}
		return;
	}
	// A step held in this clip (as mix_command::HeldStep has it): what is shown is that step's
	bool const heldStep =
	    view.modLength != 0 && view.activeModControllableModelStack.getTimelineCounterAllowNull() == at.clip
	    && (at.row == nullptr || view.activeModControllableModelStack.modControllable == at.controllable);
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithThreeMainThings* const stack = stackOf(at, memory);
	Sound const* const sound = at.sound;
	hosted::Slot const& slot = sound->hosted_;
	UnpatchedParamSet* const set = at.params->getUnpatchedParamSet();
	char const* const name = at.drumName != nullptr ? at.drumName : slot.soundName();
	using State = engine_status::DeviceControl::State;
	int32_t positions[kControls];
	State states[kControls];
	bool overridden[kControls];
	bool same = seen.device.heldStep == heldStep;
	for (int i = 0; i < kControls; i++) {
		AutoParam& param = set->params[params::UNPATCHED_HOSTED_1 + i];
		int32_t value = param.getCurrentValue();
		if (heldStep) {
			char withParam[MODEL_STACK_MAX_SIZE];
			copyModelStack(withParam, stack, sizeof(ModelStackWithThreeMainThings));
			ModelStackWithAutoParam* const here = reinterpret_cast<ModelStackWithThreeMainThings*>(withParam)
			                                          ->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + i);
			value = here != nullptr && here->autoParam != nullptr
			            ? here->autoParam->getValuePossiblyAtPos(int32_t(view.modPos), here)
			            : value;
		}
		bool const automated = param.isAutomated();
		// A turn by hand with Record off plays over the automation until that takes the param back (engine patch 0048 lets
		// the time be read)
		overridden[i] = automated && param.getOverridingTime() != 0;
		states[i] = automated ? State::automated : value == hosted::Slot::kUnset ? State::unset : State::set;
		positions[i] = slot.controlPosition(i, value); // the marker plays the sound's own, automated or not
		same = same && states[i] == seen.device.controls[i].state && overridden[i] == seen.device.controls[i].overridden
		       && slot.controlIdle(i) == seen.device.controls[i].idle;
	}
	auto const engine = static_cast<uint8_t>(slot.kind());
	if (same && seen.sound == sound && seen.engine == engine && std::ranges::equal(positions, seen.positions)
	    && std::strncmp(name, seen.device.soundName, sizeof seen.device.soundName - 1) == 0) {
		device = seen.device;
		return;
	}
	device.engine = engine;
	device.heldStep = heldStep;
	hosted::EngineInfo const* const info = hosted::infoOf(slot.kind());
	snprintf(device.engineName, sizeof device.engineName, "%s", info != nullptr ? info->menuName : "");
	snprintf(device.soundName, sizeof device.soundName, "%s", name);
	for (int i = 0; i < kControls; i++) {
		engine_status::DeviceControl& control = device.controls[i];
		hosted::ControlInfo const about = slot.controlInfo(i);
		if (about.name[0] == 0) {
			continue; // The engine doesn't use it
		}
		snprintf(control.name, sizeof control.name, "%s", about.name);
		slot.controlText(i, positions[i], control.text);
		control.value = positions[i];
		control.presetValue = slot.controlPosition(i, hosted::Slot::kUnset);
		control.position = static_cast<uint8_t>(knobOf(positions[i]) + 64);
		control.preset = static_cast<uint8_t>(knobOf(slot.controlPosition(i, hosted::Slot::kUnset)) + 64);
		control.idle = slot.controlIdle(i);
		control.bipolar = about.bipolar;
		control.choices = about.choices;
		control.state = states[i];
		control.overridden = overridden[i];
	}
	seen.sound = sound;
	seen.engine = engine;
	std::ranges::copy(positions, seen.positions);
	seen.device = device;
	made++;
}

} // namespace hosted_command

namespace command_path {

bool act(TurnHosted const& command) {
	using namespace hosted_command;
	Target const at = target();
	if (at.sound == nullptr || command.control < 0 || command.control >= kControls || command.track != at.track
	    || command.engine != static_cast<uint8_t>(at.sound->hosted_.kind())
	    || at.sound->hosted_.controlName(command.control) == nullptr) {
		return false; // Another track by now, or another engine, or none
	}
	hosted::Slot& slot = at.sound->hosted_;
	if (slot.controlIdle(command.control) || command.steps == 0) {
		return false; // Nothing would be heard: nothing is written
	}
	if (carriedFor != at.sound) {
		forgetTurns();
		carriedFor = at.sound;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	// Found again for each turn: the seam may move the stack to a take of the clip (arrangement recording)
	auto const param = [&]() -> ModelStackWithAutoParam* {
		Target const now = target();
		if (now.sound != at.sound) {
			return nullptr;
		}
		ModelStackWithAutoParam* const found =
		    stackOf(now, memory)->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + command.control);
		return found != nullptr && found->autoParam != nullptr ? found : nullptr;
	};
	ModelStackWithAutoParam* turned = param();
	if (turned == nullptr) {
		return false;
	}
	// A control automated while still the preset's own (a step held on a fresh preset, or a recorded turn) keeps the
	// marker as its clip value, and the firmware's automation is offsets from the clip value. A plain turn moves the clip
	// value, here from the marker in the middle of the range to the preset's place and on, and the automation would jump
	// that far with it. So first the clip value becomes the preset's place with the automation kept where it plays, and
	// what rested on the marker becomes the preset's place too: nothing of that is heard. Then the turn moves all of it,
	// as any param's.
	bool const stepHeld = view.modLength != 0
	                      && view.activeModControllableModelStack.getTimelineCounterAllowNull()
	                             == turned->getTimelineCounterAllowNull();
	if (!stepHeld && !ParamCollection::recordsAutomation(turned->getTimelineCounterAllowNull())
	    && turned->autoParam->isAutomated() && turned->autoParam->getClipValue() == hosted::Slot::kUnset) {
		AutoParam& param = *turned->autoParam;
		int32_t const place = slot.controlPosition(command.control, hosted::Slot::kUnset);
		param.setClipValueKeepingCurve(place);
		for (int32_t i = 0; i < param.nodeCount(); i++) {
			ParamNode const* const node = param.nodeAt(i);
			if (param.getNodeValue(node) == hosted::Slot::kUnset) {
				param.setNodeAtPos(node->pos, place, node->interpolated);
			}
		}
		if (param.getCurrentValue() == hosted::Slot::kUnset) {
			param.setCurrentValueWithNoReversionOrRecording(turned, place);
		}
		param.clipValueChangedLocally(nullptr);
	}
	// Where the seam will start from: on a held step the value there (View::modEncoderAction_existentParam()). A control
	// nobody has set holds the marker, which as a knob position is the middle; its turn starts from where the sound has
	// the control, so the seam is asked for the way from the middle to there as well. One edit, and one undo back to unset.
	int32_t value = 0;
	{
		mix_command::HeldStep const held(*turned);
		value = view.modLength != 0 ? turned->autoParam->getValuePossiblyAtPos(int32_t(view.modPos), turned)
		                            : turned->paramCollection->getValueForControl(turned);
	}
	int32_t const position = slot.controlPosition(command.control, value);
	int32_t const start = knobOf(position);
	hosted::ControlInfo const about = slot.controlInfo(command.control);
	int32_t first = 0;
	int32_t then = 0;
	if (about.choices > 1) {
		int32_t& waiting = settingSteps[command.control];
		if ((waiting > 0 && command.steps < 0) || (waiting < 0 && command.steps > 0)) {
			waiting = 0; // Turned back
		}
		waiting += command.steps;
		int32_t const settings = waiting / kStepsASetting;
		waiting -= settings * kStepsASetting;
		int32_t const now = hosted::curve::choice(position, about.choices);
		int32_t const to = std::clamp<int32_t>(now + settings, 0, about.choices - 1);
		first = to == now ? 0 : knobOf(hosted::curve::choicePosition(to, about.choices)) - start;
	}
	else if (about.bipolar) {
		mix_command::CenterStop::Turn const turn = centers[command.control].turn(command.steps, start);
		first = turn.first;
		then = turn.then;
	}
	else {
		first = carries[command.control].positions(command.steps);
	}
	first = std::clamp<int32_t>(start + first, -64, 64) - start;
	if (first == 0 && then == 0) {
		return false;
	}
	{
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, start + first - knobOf(value));
	}
	if (then != 0 && (turned = param()) != nullptr) {
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, then);
	}
	slot.controlsEdited();
	return true;
}

bool act(ResetHosted const& command) {
	using namespace hosted_command;
	Target const at = target();
	if (at.sound == nullptr || command.control < 0 || command.control >= kControls || command.track != at.track
	    || command.engine != static_cast<uint8_t>(at.sound->hosted_.kind())) {
		return false;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* const param =
	    stackOf(at, memory)->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + command.control);
	if (param == nullptr || param->autoParam == nullptr
	    || hosted::Slot::isUnset(param->autoParam->getCurrentValue(), param->autoParam->isAutomated())) {
		return false; // Nothing set, nothing automated: nothing to put back
	}
	// As the Deluge deletes a gold knob's automation (View::modEncoderButtonAction()): the param as it was is kept for
	// undo, whole, so the value set after it comes back with the automation in one step
	Action* const action = actionLogger.getNewAction(ActionType::AUTOMATION_DELETE, ActionAddition::NOT_ALLOWED);
	param->autoParam->deleteAutomation(action, param);
	param->autoParam->setCurrentValueWithNoReversionOrRecording(param, hosted::Slot::kUnset);
	actionLogger.closeAction(ActionType::AUTOMATION_DELETE);
	at.clip->instrumentBeenEdited();
	forgetTurns();
	at.sound->hosted_.controlsEdited();
	return true;
}

bool act(NewEdit const& /*command*/) {
	actionLogger.closeAction(ActionType::PARAM_UNAUTOMATED_VALUE_CHANGE);
	return false;
}

} // namespace command_path
