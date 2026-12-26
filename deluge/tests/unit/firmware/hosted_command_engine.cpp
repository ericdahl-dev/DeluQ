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
#include "memory/general_memory_allocator.h"
#include "model/clip/clip.h"
#include "model/clip/clip_array.h"
#include "model/consequence/consequence.h"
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
#include "playback/playback_handler.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "util/functions.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <new>
#include <utility>

namespace params = deluge::modulation::params;

namespace hosted_command {
namespace {

constexpr int kControls = engine_status::Device::kControls;
static_assert(engine_status::Device::kSettingPages == hosted::Engine::kSettingPages);
static_assert(kControls == hosted::Engine::kControls);

// Each encoder between two turns: the steps are the surface's, the positions the firmware's.
mix_command::Carry carries[kControls]{};
mix_command::CenterStop centers[kControls]{}; ///< For a control with a center
int32_t settingSteps[kControls]{};          ///< For a control with settings: steps short of the next one
/// The sound those are for: another one's steps short of a position aren't this one's.
Sound const* carriedFor = nullptr;

/// And the page: 0 the controls, 1 and up a page of settings.
int carriedPage = 0;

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

/// A step is held in that sound's clip (as mix_command::HeldStep has it): a control's turn is then that step's.
bool stepHeldIn(Target const& at) {
	return view.modLength != 0 && view.activeModControllableModelStack.getTimelineCounterAllowNull() == at.clip
	       && (at.row == nullptr || view.activeModControllableModelStack.modControllable == at.controllable);
}

/// Whether the song still has that sound: a track's, or a drum's of one of its kits.
bool songHas(Sound const* sound) {
	if (currentSong == nullptr) {
		return false;
	}
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type == OutputType::SYNTH && static_cast<Sound*>(static_cast<SoundInstrument*>(output)) == sound) {
			return true;
		}
		if (output->type == OutputType::KIT) {
			for (Drum* drum = static_cast<Kit*>(output)->firstDrum; drum != nullptr; drum = drum->next) {
				if (drum->type == DrumType::SOUND && static_cast<Sound*>(static_cast<SoundDrum*>(drum)) == sound) {
					return true;
				}
			}
		}
	}
	return false;
}

/// How many clips that clip's track has, itself counted; at most 255.
uint8_t clipsOf(Clip const* clip) {
	int32_t clips = 0;
	for (ClipArray* array : {&currentSong->sessionClips, &currentSong->arrangementOnlyClips}) {
		for (int32_t i = 0; i < array->getNumElements(); i++) {
			clips += array->getClipAtIndex(i)->output == clip->output;
		}
	}
	return static_cast<uint8_t>(std::min<int32_t>(clips, 255));
}

/// A setting of a hosted engine as it was before an edit, for undo: a setting is no param of the Deluge's, so none of its
/// own consequences keeps it. Reverting swaps it with the value there, so the same one undoes and redoes. Should the
/// sound be gone from the song by then (its drum deleted, its track's preset changed), it does nothing.
class ConsequenceHostedSetting final : public Consequence {
public:
	static constexpr uint8_t kType = 200; ///< None of Consequence's own
	ConsequenceHostedSetting(Sound* sound, hosted::Kind kind, int32_t page, int32_t place, int32_t value)
	    : sound_(sound), serial_(sound->hosted_.serial()), kind_(kind), page_(page), place_(place), value_(value) {
		type = kType;
	}
	[[nodiscard]] bool isFor(Sound const* sound, int32_t page, int32_t place) const {
		return sound == sound_ && page == page_ && place == place_;
	}
	Error revert(TimeType /*time*/, ModelStack* /*modelStack*/) override {
		if (!songHas(sound_) || sound_->hosted_.serial() != serial_ || sound_->hosted_.kind() != kind_) {
			return Error::NONE;
		}
		int32_t const now = sound_->hosted_.setting(page_, place_);
		sound_->hosted_.setSetting(page_, place_, value_);
		value_ = now;
		forgetTurns();
		return Error::NONE;
	}

private:
	Sound* sound_;
	uint32_t serial_; ///< Its slot's: another sound may have been given its memory since
	hosted::Kind kind_;
	int32_t page_;
	int32_t place_;
	int32_t value_;
};

/// The setting as it is now goes into that undo step, unless the step has an older value of it already. Without the
/// memory the edit is made all the same, and can't be undone.
void keepForUndo(Action* action, Sound* sound, int32_t page, int32_t place) {
	if (action == nullptr) {
		return; // Recording into the Arranger, or not on a view: the firmware keeps no step then
	}
	for (Consequence* has = action->firstConsequence; has != nullptr; has = has->next) {
		if (has->type == ConsequenceHostedSetting::kType
		    && static_cast<ConsequenceHostedSetting*>(has)->isFor(sound, page, place)) {
			return;
		}
	}
	if (void* const memory = GeneralMemoryAllocator::get().allocLowSpeed(sizeof(ConsequenceHostedSetting))) {
		action->addConsequence(new (memory) ConsequenceHostedSetting(sound, sound->hosted_.kind(), page, place,
		                                                             sound->hosted_.setting(page, place)));
	}
}

/// A map of models turned by hand (hosted::Engine::places()): another model is another sound, so the controls that were set
/// by hand are let go of in the same undo step, and play that model's home. This is what they were when the encoder was
/// touched, so that a turn back to where it was brings them back as well.
struct Chosen {
	Sound* sound = nullptr;
	uint32_t serial = 0;
	Clip const* clip = nullptr;
	int32_t mapWas = 0;   ///< The map's param then, set or not
	int32_t placeWas = 0;
	int32_t were[kControls]{};
	bool letGo[kControls]{};
	[[nodiscard]] bool isFor(Target const& at) const {
		return sound != nullptr && sound == at.sound && serial == at.sound->hosted_.serial() && clip == at.clip;
	}
	[[nodiscard]] bool any() const { return std::ranges::any_of(letGo, std::identity{}); }
} chosen;

/// A setting's value as a place on a bar, over the whole 32-bit range as a control's param value is: a stepped one in the
/// middle of its cell, one with a center there exactly at its center value.
int32_t placeOf(hosted::SettingInfo const& about, int32_t value) {
	if (about.values < 2) {
		return 0;
	}
	if (about.stepped) {
		return hosted::curve::choicePosition(value, about.values);
	}
	if (about.center > 0 && about.center < about.values - 1) {
		uint64_t const half = uint64_t{1} << 31;
		return hosted::curve::down(value <= about.center
		                               ? uint64_t(value) * half / uint64_t(about.center)
		                               : half + uint64_t(value - about.center) * (half - 1)
		                                            / uint64_t(about.values - 1 - about.center));
	}
	return hosted::curve::linearPosition(value, 0, about.values - 1);
}

/// The model stack a param of that sound is found with.
ModelStackWithThreeMainThings* stackOf(Target const& at, char* memory) {
	ModelStackWithTimelineCounter* const withClip = setupModelStackWithTimelineCounter(memory, currentSong, at.clip);
	return at.row != nullptr ? withClip->addNoteRow(at.rowIndex, at.row)->addOtherTwoThings(at.controllable, at.params)
	                         : withClip->addOtherTwoThingsButNoNoteRow(at.controllable, at.params);
}

/// The engine has the controls as they stand now: a sound that is silent isn't rendered, and would answer for the ones it
/// had last. As a setting's turn, from where nothing else calls the engine.
void applyNow(Target const& at) {
	int32_t values[kControls];
	for (int i = 0; i < kControls; i++) {
		values[i] = at.params->getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + i].getCurrentValue();
	}
	at.sound->hosted_.applyControls(values);
}

/// The current clip is a kit's, with Affect Entire off: the gold knobs are for the selected drum.
bool kitsDrum() {
	Clip const* const clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr;
	return clip != nullptr && clip->output != nullptr && clip->output->type == OutputType::KIT
	       && !static_cast<InstrumentClip const*>(clip)->affectEntire;
}

/// A param value as the knob position an unpatched param's knob shows, -64 to 64 (ParamSet::paramValueToKnobPos()).
int32_t knobOf(int32_t value) {
	return std::clamp<int32_t>(int32_t((int64_t(value) + (1 << 24)) >> 25), -64, 64);
}


// What describe() made last, and what it made it from.
struct Seen {
	Sound const* sound = nullptr;
	uint8_t engine = 0;
	int32_t positions[kControls]{};
	int16_t settings[engine_status::Device::kSettingPages][kControls]{};
	int16_t loaded[engine_status::Device::kSettingPages][kControls]{};
	char const* idle[engine_status::Device::kSettingPages][kControls]{};
	char const* why[kControls]{};
	engine_status::Device device{};
} seen;
uint32_t made = 0;

} // namespace

/// What the Deluge's two gold knobs turn now, and whose it is: as View::modEncoderAction() finds the param, and as its
/// popup names and numbers it (View::displayModEncoderValuePopup()).
void describeGoldKnobs(engine_status::Device::Whose& whose, engine_status::GoldKnob (&golds)[2]) {
	using Whose = engine_status::Device::Whose;
	ModelStackWithThreeMainThings& active = view.activeModControllableModelStack;
	if (active.modControllable == nullptr || active.song != currentSong) {
		// In a kit's clip with Affect Entire off and no drum to turn: still the drum's place. In song view or the
		// Arranger, nobody's because the song's Affect Entire is off. Otherwise nobody's
		whose = !rootUIIsClipMinderScreen() ? Whose::songOff : kitsDrum() ? Whose::drum : Whose::none;
		return;
	}
	TimelineCounter* const counter = active.getTimelineCounterAllowNull();
	Output* const output =
	    counter != nullptr && counter != currentSong ? static_cast<Clip*>(counter)->output : nullptr;
	whose = output == nullptr                      ? Whose::song
	        : output->type == OutputType::KIT      ? (active.modControllable == output->toModControllable() ? Whose::kit
	                                                                                                        : Whose::drum)
	        : output->type == OutputType::MIDI_OUT ? Whose::midi
	        : output->type == OutputType::CV       ? Whose::none
	                                               : Whose::track;
	if (whose == Whose::none) {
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
		engine_status::GoldKnob& gold = golds[knob];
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

void forgetSong() {
	forgetTurns();
	carriedFor = nullptr;
	chosen = {};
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
	device.recordOn = playbackHandler.recording != RecordingMode::OFF;
	Target const at = target();
	if (at.sound == nullptr) {
		if (currentSong != nullptr) {
			describeGoldKnobs(device.whose, device.gold);
		}
		if (seen.sound != nullptr || std::memcmp(&device, &seen.device, sizeof device) != 0) {
			seen = {};
			seen.device = device;
			made++;
		}
		return;
	}
	// A step held in this clip (as mix_command::HeldStep has it): what is shown is that step's
	bool const heldStep = stepHeldIn(at);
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
	// Of a synth with a map, all that is told is of the model shown: a held step's own, if it has one
	int32_t mapValue = set->params[params::UNPATCHED_HOSTED_1].getCurrentValue();
	if (heldStep && slot.places(0) > 0) {
		char withParam[MODEL_STACK_MAX_SIZE];
		copyModelStack(withParam, stack, sizeof(ModelStackWithThreeMainThings));
		ModelStackWithAutoParam* const here = reinterpret_cast<ModelStackWithThreeMainThings*>(withParam)
		                                          ->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1);
		if (here != nullptr && here->autoParam != nullptr) {
			mapValue = here->autoParam->getValuePossiblyAtPos(int32_t(view.modPos), here);
		}
	}
	hosted::Slot::Look const look(slot, mapValue);
	int32_t const places = slot.places(0);
	int32_t const place = slot.placeOf(0, mapValue);
	bool const turned = places > 0 && chosen.isFor(at);
	int32_t const placeBefore = turned ? chosen.placeWas : place;
	bool const letGo = turned && placeBefore != place && chosen.any();
	bool same = seen.device.heldStep == heldStep && seen.device.recordOn == device.recordOn
	            && seen.device.place == place && seen.device.placeBefore == placeBefore && seen.device.letGo == letGo;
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
	constexpr int kPages = engine_status::Device::kSettingPages;
	int16_t settings[kPages][kControls];
	int16_t loaded[kPages][kControls];
	char const* idle[kPages][kControls];
	char const* why[kControls];
	uint8_t const clips = clipsOf(at.clip);
	same = same && clips == seen.device.clips;
	for (int i = 0; i < kControls; i++) {
		why[i] = slot.controlIdleWhy(i);
		same = same && why[i] == seen.why[i];
		for (int page = 0; page < kPages; page++) {
			settings[page][i] = static_cast<int16_t>(slot.setting(page, i));
			loaded[page][i] = static_cast<int16_t>(slot.loadedSetting(page, i));
			idle[page][i] = slot.settingIdle(page, i);
			same = same && settings[page][i] == seen.settings[page][i] && loaded[page][i] == seen.loaded[page][i]
			       && idle[page][i] == seen.idle[page][i];
		}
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
		if (about.name[0] == 0 && places == 0) {
			continue; // The engine doesn't use it. Of a map another model may, and it keeps its place meanwhile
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
		snprintf(control.why, sizeof control.why, "%s", control.idle ? why[i] : "");
	}
	if (places > 0) { // On a bar the map is its places, not the numbers its param holds
		engine_status::DeviceControl& map = device.controls[0];
		map.value = hosted::curve::linearPosition(place, 0, places - 1);
		map.presetValue = hosted::curve::linearPosition(slot.placeOf(0, hosted::Slot::kUnset), 0, places - 1);
		map.position = static_cast<uint8_t>(knobOf(map.value) + 64);
		map.preset = static_cast<uint8_t>(knobOf(map.presetValue) + 64);
		device.places = static_cast<uint8_t>(places);
		device.place = static_cast<uint8_t>(place);
		device.placeBefore = static_cast<uint8_t>(placeBefore);
		device.letGo = letGo;
	}
	device.clips = clips;
	device.settingPages = static_cast<uint8_t>(slot.settingPages());
	for (int page = 0; page < device.settingPages; page++) {
		snprintf(device.pageNames[page], sizeof device.pageNames[page], "%s", slot.settingPageName(page));
		for (int i = 0; i < kControls; i++) {
			hosted::SettingInfo const about = slot.settingInfo(page, i);
			if (about.name[0] == 0) {
				continue; // The page leaves it empty
			}
			engine_status::DeviceControl& setting = device.settings[page][i];
			snprintf(setting.name, sizeof setting.name, "%s", about.name);
			slot.settingText(page, i, settings[page][i], setting.text);
			setting.value = placeOf(about, settings[page][i]);
			setting.presetValue = placeOf(about, loaded[page][i]);
			setting.position = static_cast<uint8_t>(knobOf(setting.value) + 64);
			setting.preset = static_cast<uint8_t>(knobOf(setting.presetValue) + 64);
			setting.idle = idle[page][i] != nullptr;
			setting.bipolar = !about.stepped && about.center > 0 && about.center < about.values - 1;
			setting.choices = about.stepped ? static_cast<uint8_t>(about.values) : 0;
			setting.state = settings[page][i] != loaded[page][i] ? State::set : State::unset;
			snprintf(setting.why, sizeof setting.why, "%s", setting.idle ? idle[page][i] : "");
		}
	}
	std::memcpy(seen.settings, settings, sizeof settings);
	std::memcpy(seen.loaded, loaded, sizeof loaded);
	std::memcpy(seen.idle, idle, sizeof idle);
	std::memcpy(seen.why, why, sizeof why);
	seen.sound = sound;
	seen.engine = engine;
	std::ranges::copy(positions, seen.positions);
	seen.device = device;
	made++;
}

namespace {

/// A setting turned (TurnHosted with a page): the sound's own value, in every clip. Not a step's, so with one held
/// nothing is turned; not recorded; one undo step with the other unrecorded turns of this touch.
bool turnSetting(Target const& at, command_path::TurnHosted const& command) {
	hosted::Slot& slot = at.sound->hosted_;
	int32_t const page = command.page - 1;
	int32_t const place = command.control;
	hosted::SettingInfo const about = slot.settingInfo(page, place);
	if (about.name[0] == 0 || about.values < 2 || slot.settingIdle(page, place) != nullptr || command.steps == 0
	    || stepHeldIn(at)) {
		return false;
	}
	if (carriedFor != at.sound || carriedPage != command.page) {
		forgetTurns();
		carriedFor = at.sound;
		carriedPage = command.page;
	}
	int32_t const now = slot.setting(page, place);
	int32_t moved = 0;
	if (about.stepped) {
		int32_t& waiting = settingSteps[place];
		if ((waiting > 0 && command.steps < 0) || (waiting < 0 && command.steps > 0)) {
			waiting = 0; // Turned back
		}
		waiting += command.steps;
		moved = waiting / kStepsASetting;
		waiting -= moved * kStepsASetting;
	}
	else if (about.center > 0 && about.center < about.values - 1) {
		// The stop counts in knob positions about a center, 64 either way: a setting's values are those, one for one
		mix_command::CenterStop::Turn const turn = centers[place].turn(command.steps, now - about.center);
		moved = turn.first + turn.then;
	}
	else {
		moved = carries[place].positions(command.steps);
	}
	int32_t const to = std::clamp<int32_t>(now + moved, 0, about.values - 1);
	if (to == now) {
		return false;
	}
	keepForUndo(actionLogger.getNewAction(ActionType::PARAM_UNAUTOMATED_VALUE_CHANGE, ActionAddition::ALLOWED), at.sound,
	            page, place);
	slot.setSetting(page, place, to);
	at.clip->instrumentBeenEdited();
	return true;
}

/// A setting put back to the sound as it was loaded (ResetHosted with a page): one undo step.
bool resetSetting(Target const& at, command_path::ResetHosted const& command) {
	hosted::Slot& slot = at.sound->hosted_;
	int32_t const page = command.page - 1;
	int32_t const place = command.control;
	if (slot.settingInfo(page, place).name[0] == 0 || slot.setting(page, place) == slot.loadedSetting(page, place)) {
		return false; // Nothing changed: nothing to put back
	}
	keepForUndo(actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED), at.sound, page, place);
	slot.setSetting(page, place, slot.loadedSetting(page, place));
	actionLogger.closeAction(ActionType::MISC);
	at.clip->instrumentBeenEdited();
	forgetTurns();
	return true;
}

/// A live control's param, if it is set or automated; else null.
ModelStackWithAutoParam* setControl(Target const& at, int control, char* memory) {
	ModelStackWithAutoParam* const param =
	    stackOf(at, memory)->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + control);
	return param == nullptr || param->autoParam == nullptr
	               || hosted::Slot::isUnset(param->autoParam->getCurrentValue(), param->autoParam->isAutomated())
	           ? nullptr
	           : param;
}

/// It plays the sound's own value again, its automation deleted. As the Deluge deletes a gold knob's
/// (View::modEncoderButtonAction()): the param as it was is kept for undo, whole, so the value set after it comes back with
/// the automation in one step.
void unset(ModelStackWithAutoParam* param, Action* action) {
	param->autoParam->deleteAutomation(action, param);
	param->autoParam->setCurrentValueWithNoReversionOrRecording(param, hosted::Slot::kUnset);
}

/// Whether a turn of that param would be written as automation: Record on, or a step held.
bool automates(ModelStackWithAutoParam const* param) {
	TimelineCounter* const counter = param->getTimelineCounterAllowNull();
	return (view.modLength != 0 && view.activeModControllableModelStack.getTimelineCounterAllowNull() == counter)
	       || ParamCollection::recordsAutomation(counter);
}

/// The controls but the map that are set and have no automation, unset into that undo step.
bool letGoOfControls(Target const& at, Action* action) {
	bool any = false;
	for (int control = 1; control < kControls; control++) {
		char memory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* const param = setControl(at, control, memory);
		if (param == nullptr || param->autoParam->isAutomated()) {
			continue;
		}
		chosen.were[control] = param->autoParam->getCurrentValue();
		chosen.letGo[control] = true;
		unset(param, action);
		any = true;
	}
	return any;
}

/// The map's param has just gone from one place to another by hand, no automation written.
void choseAnother(Target const& at, ModelStackWithAutoParam* map, int32_t mapWas, int32_t placeWas, int32_t place) {
	if (!chosen.isFor(at)) {
		chosen = {.sound = at.sound,
		          .serial = at.sound->hosted_.serial(),
		          .clip = at.clip,
		          .mapWas = mapWas,
		          .placeWas = placeWas};
	}
	if (place == chosen.placeWas) { // Back where it was at the touch: so is everything
		map->autoParam->setCurrentValueWithNoReversionOrRecording(map, chosen.mapWas);
		for (int control = 1; control < kControls; control++) {
			if (!std::exchange(chosen.letGo[control], false)) {
				continue;
			}
			char memory[MODEL_STACK_MAX_SIZE];
			ModelStackWithAutoParam* const param =
			    stackOf(at, memory)->getUnpatchedAutoParamFromId(params::UNPATCHED_HOSTED_1 + control);
			if (param != nullptr && param->autoParam != nullptr) {
				param->autoParam->setCurrentValueWithNoReversionOrRecording(param, chosen.were[control]);
			}
		}
	}
	else {
		letGoOfControls(at, actionLogger.getNewAction(ActionType::PARAM_UNAUTOMATED_VALUE_CHANGE, ActionAddition::ALLOWED));
	}
}

} // namespace
} // namespace hosted_command

namespace command_path {

bool act(TurnHosted const& command) {
	using namespace hosted_command;
	Target const at = target();
	if (at.sound == nullptr || command.control < 0 || command.control >= kControls || command.track != at.track
	    || command.engine != static_cast<uint8_t>(at.sound->hosted_.kind())) {
		return false; // Another track by now, or another engine, or none
	}
	if (command.page != 0) {
		return turnSetting(at, command);
	}
	if (at.sound->hosted_.controlName(command.control) == nullptr) {
		return false;
	}
	hosted::Slot& slot = at.sound->hosted_;
	if (carriedPage != 0) {
		forgetTurns();
		carriedPage = 0;
	}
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
	int32_t const places = slot.places(command.control);
	hosted::Slot::Look const look(slot, places > 0 ? value : at.params->getUnpatchedParamSet()
	                                                             ->params[params::UNPATCHED_HOSTED_1]
	                                                             .getCurrentValue());
	int32_t const position = slot.controlPosition(command.control, value);
	int32_t const start = knobOf(position);
	hosted::ControlInfo const about = slot.controlInfo(command.control);
	int32_t first = 0;
	int32_t then = 0;
	int32_t const placeWas = slot.placeOf(command.control, value);
	int32_t place = placeWas;
	if (about.choices > 1 || places > 0) {
		int32_t& waiting = settingSteps[command.control];
		if ((waiting > 0 && command.steps < 0) || (waiting < 0 && command.steps > 0)) {
			waiting = 0; // Turned back
		}
		waiting += command.steps;
		int32_t const settings = waiting / kStepsASetting;
		waiting -= settings * kStepsASetting;
		if (places > 0) {
			place = std::clamp<int32_t>(placeWas + settings, 0, places - 1);
			first = place == placeWas ? 0 : knobOf(slot.placePosition(command.control, place)) - start;
		}
		int32_t const now = hosted::curve::choice(position, about.choices);
		int32_t const to = std::clamp<int32_t>(now + settings, 0, about.choices - 1);
		first = places > 0 ? first : to == now ? 0 : knobOf(hosted::curve::choicePosition(to, about.choices)) - start;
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
	bool const byHand = places > 0 && !automates(turned);
	if (byHand && turned->autoParam->isAutomated()) {
		// Its automation holds models by number: moved up or down with the turn, as another param's is, it would be other
		// models at random. The hand's plays until the automation has the next one
		turned->autoParam->setCurrentValueWithNoReversionOrRecording(turned, slot.placePosition(command.control, place));
		applyNow(at);
		return true;
	}
	{
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, start + first - knobOf(value));
	}
	if (then != 0 && (turned = param()) != nullptr) {
		mix_command::HeldStep const held(*turned);
		view.modEncoderActionForParam(turned, then);
	}
	if (byHand && (turned = param()) != nullptr) {
		choseAnother(target(), turned, value, placeWas, place);
	}
	if (places > 0) {
		applyNow(target());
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
	if (command.page != 0) {
		return resetSetting(at, command);
	}
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* const param = setControl(at, command.control, memory);
	if (param == nullptr) {
		return false; // Nothing set, nothing automated: nothing to put back
	}
	Action* const action = actionLogger.getNewAction(ActionType::AUTOMATION_DELETE, ActionAddition::NOT_ALLOWED);
	unset(param, action);
	if (at.sound->hosted_.places(command.control) > 0) { // Another model by hand, as a turn is
		letGoOfControls(at, action);
		chosen = {};
		applyNow(at);
	}
	actionLogger.closeAction(ActionType::AUTOMATION_DELETE);
	at.clip->instrumentBeenEdited();
	forgetTurns();
	at.sound->hosted_.controlsEdited();
	return true;
}

bool act(ResetDrum const& command) {
	using namespace hosted_command;
	Target const at = target();
	if (at.sound == nullptr || at.row == nullptr || command.track != at.track
	    || command.engine != static_cast<uint8_t>(at.sound->hosted_.kind())) {
		return false;
	}
	hosted::Slot& slot = at.sound->hosted_;
	Action* action = nullptr;
	bool any = false;
	// One step for all of it, made only once there is something to put back
	auto const step = [&] {
		if (!std::exchange(any, true)) {
			action = actionLogger.getNewAction(ActionType::AUTOMATION_DELETE, ActionAddition::NOT_ALLOWED);
		}
		return action;
	};
	for (int control = 0; control < kControls; control++) {
		char memory[MODEL_STACK_MAX_SIZE];
		if (ModelStackWithAutoParam* const param = setControl(at, control, memory); param != nullptr) {
			unset(param, step());
		}
	}
	for (int32_t page = 0; page < slot.settingPages(); page++) {
		for (int32_t place = 0; place < kControls; place++) {
			if (slot.settingInfo(page, place).name[0] != 0 && slot.setting(page, place) != slot.loadedSetting(page, place)) {
				keepForUndo(step(), at.sound, page, place);
				slot.setSetting(page, place, slot.loadedSetting(page, place));
			}
		}
	}
	if (!any) {
		return false;
	}
	actionLogger.closeAction(ActionType::AUTOMATION_DELETE);
	at.clip->instrumentBeenEdited();
	forgetTurns();
	slot.controlsEdited();
	return true;
}

bool act(NewEdit const& /*command*/) {
	hosted_command::chosen = {};
	actionLogger.closeAction(ActionType::PARAM_UNAUTOMATED_VALUE_CHANGE);
	return false;
}

} // namespace command_path
