/*
 * Copyright (c) 2014-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */
#pragma once
#include "definitions_cxx.hpp"
#include "gui/menu_item/selection.h"
#include "gui/ui/sound_editor.h"
#include "gui/views/view.h"
#include "hid/display/display.h" // DeluQ patch 0145
#include "model/clip/instrument_clip.h"
#include "model/instrument/kit.h"
#include "model/model_stack.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "processing/sound/sound.h"
#include "processing/sound/sound_drum.h"
#include <array>

namespace deluge::gui::menu_item {
class SynthModeSelection final : public Selection {
public:
	using Selection::Selection;
	// DeluQ patch 0019: each hosted engine is an option of its own (hosted::menu, deluge/hosted), before the physical
	// mode's; a sound with one is in the FM mode
	void readCurrentValue() override {
		this->setValue(hosted::menu::optionOf(util::to_underlying(soundEditor.currentSound->synthMode),
		                                      soundEditor.currentSound->hosted_.kind(), kHostedAt));
	}
	static constexpr int32_t kHostedAt = util::to_underlying(::SynthMode::PHYSICAL);
	bool usesAffectEntire() override { return true; }
	void writeCurrentValue() override {
		// DeluQ patch 0019: the option's mode (FM for a hosted engine's) and its engine, none for the Deluge's own
		const int32_t option = this->getValue();
		const hosted::Kind engine = hosted::menu::kindOf(option, kHostedAt);
		auto current_value = static_cast<::SynthMode>(
		    hosted::menu::modeOf(option, kHostedAt, util::to_underlying(::SynthMode::FM)));
		bool noEngine = false; // DeluQ patch 0145: a sound got no memory for its hosted engine
		// If affect-entire button held, do whole kit
		if (currentUIMode == UI_MODE_HOLDING_AFFECT_ENTIRE_IN_SOUND_EDITOR && soundEditor.editingKitRow()) {

			Kit* kit = getCurrentKit();
			InstrumentClip* clip = getCurrentInstrumentClip();

			for (Drum* thisDrum = kit->firstDrum; thisDrum != nullptr; thisDrum = thisDrum->next) {
				// Note: we need to apply the same filtering as stated in the isRelevant() function
				if (thisDrum->type == DrumType::SOUND) {
					auto* soundDrum = static_cast<SoundDrum*>(thisDrum);
					// Note: we need to apply the same filtering as stated in the isRelevant() function
					if (soundDrum->sources[0].oscType <= kLastRingmoddableOscType
					    && soundDrum->sources[1].oscType <= kLastRingmoddableOscType) {
						// A drum with no row in this clip has no params here, so it gets no model stack
						char modelStackMemory[MODEL_STACK_MAX_SIZE];
						ModelStackWithThreeMainThings* drumStack =
						    clip->getNoteRowForDrum(soundDrum) != nullptr
						        ? getModelStackFromSoundDrum(modelStackMemory, soundDrum)
						        : nullptr;
						soundDrum->changeSynthMode(current_value, currentSong, drumStack);
						soundDrum->hosted_.set(engine); // DeluQ patch 0019
						noEngine |= soundDrum->hosted_.kind() != engine; // DeluQ patch 0145
					}
				}
			}
		}
		// Or, the normal case of just one sound
		else {
			char modelStackMemory[MODEL_STACK_MAX_SIZE];
			soundEditor.currentSound->changeSynthMode(current_value, currentSong,
			                                          soundEditor.getCurrentModelStack(modelStackMemory));
			// DeluQ patch 0019: the option's engine, then the option the sound really has: FM, had the engine not been made
			soundEditor.currentSound->hosted_.set(engine);
			noEngine = soundEditor.currentSound->hosted_.kind() != engine; // DeluQ patch 0145
			readCurrentValue();
		}
		// DeluQ patch 0145: and why, as FM came up without a word
		engineRefused_ = noEngine;
		if (engineRefused_) {
			display->displayError(Error::INSUFFICIENT_RAM);
		}
		view.setKnobIndicatorLevels();
	}
	// DeluQ patch 0145: so a horizontal menu leaves the error showing, not the mode's name
	[[nodiscard]] bool lastEditRefused() const override { return engineRefused_; }

	/// One name per SynthMode, in enum order (the option index is the enum value)
	static constexpr std::array kOptionNames{
	    l10n::String::STRING_FOR_SUBTRACTIVE,    // SynthMode::SUBTRACTIVE
	    l10n::String::STRING_FOR_FM,             // SynthMode::FM
	    l10n::String::STRING_FOR_RINGMOD,        // SynthMode::RINGMOD
	    l10n::String::STRING_FOR_VIRTUAL_ANALOG, // SynthMode::VIRTUAL_ANALOG
	    l10n::String::STRING_FOR_PHYSICAL,       // SynthMode::PHYSICAL
	};
	static_assert(kOptionNames.size() == kNumSynthModes);
	// The physical mode's option is last, so leaving it out leaves the others' indices as they are
	static_assert(util::to_underlying(::SynthMode::PHYSICAL) == kNumSynthModes - 1);

	deluge::vector<std::string_view> getOptions(OptType optType) override {
		(void)optType;
		deluge::vector<std::string_view> options;
		for (l10n::String name : kOptionNames) {
			options.push_back(l10n::getView(name));
		}
		hosted::menu::addNames(options, kHostedAt); // DeluQ patch 0019: the hosted engines, by their own names
		if (!physicalSelectable()) {
			options.pop_back();
		}
		return options;
	}

	bool isRelevant(ModControllableAudio* modControllable, int32_t whichThing) const override {
		Sound* sound = static_cast<Sound*>(modControllable);
		return (sound->sources[0].oscType <= kLastRingmoddableOscType
		        && sound->sources[1].oscType <= kLastRingmoddableOscType);
	}

private:
	/// The physical mode can be chosen once it's turned on in the community features. A sound already in it (loaded
	/// from a file) shows it either way, and can be switched out of it
	[[nodiscard]] static bool physicalSelectable() {
		return runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::EnablePhysicalEngine)
		       || (soundEditor.currentSound != nullptr && soundEditor.currentSound->synthMode == ::SynthMode::PHYSICAL);
	}

	// DeluQ patch 0145: whether the last switch into a hosted engine's mode left out the engine, showing why
	bool engineRefused_ = false;
};
} // namespace deluge::gui::menu_item
