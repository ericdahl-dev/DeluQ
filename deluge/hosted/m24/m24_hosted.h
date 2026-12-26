/* SPDX-License-Identifier: GPL-3.0-or-later */
// M24: many sound models in one synth, as a hosted engine (../hosted_engine.h). The models are open source by another
// hand, brought to 44100 Hz (PIN.md); the voice around them (m24_voice.h), the notes and all below are DeluQ's.
//
// The first control is a map: it chooses a model, and with it what the next three controls and the eighth are. A model
// comes with a home sound: a control nobody has set plays the record's own value while the record's model is chosen, and
// the home of any other. A note keeps the model it began with, and that model's homes; the next one has the new model.
//
// Notes: up to 8 voices (the VOICES setting), a note-on per voice; the same key again takes its own voice again. With one
// voice, notes that overlap are tied: the pitch moves (GLIDE) and the envelope goes on, but for the models that are
// struck. A voice taken from a sounding note fades that one out within 3 ms beside the new one. Pedal, bend by 2 semitones,
// velocity to level. choke() is that same fade, allSoundOff() a cut.
//
// Float: single precision, no libm in a render but one powf (models/dsp/physical_modelling/string.cc), numbers fading to
// nothing flushed while it renders. Built with -ffp-contract=off (and SSE math on a PC). A voice renders 12 frames at a
// time from its own note-on, so the samples do not depend on how the caller cuts time.
#pragma once

#include "../hosted_engine.h"
#include "m24_labels.h"
#include "m24_voice.h"

namespace hosted {

class M24 final : public Engine {
public:
	enum Param : int32_t {
		// the live controls
		kModel,   // a model's number (m24_labels.h), 1..63; one this build can't play is kept, and another heard
		kKnob2,   // 0..1000, as the next six: the model's own three
		kKnob3,
		kKnob4,
		kEnv,     // 500 none: how far a note's fall moves knob 3. The drums: pitch, 24 semitones each way
		kDecay,
		kSustain,
		kSecond,  // the first output alone to the second alone
		// the settings
		kAttack,  // 0 none, 1..127: 1 ms to 4.1 s
		kRelease, // 0 as the decay, 1..127: 10 ms to 8 s
		kDarken,  // 0..100
		kVelTone, // 0..100
		kVoices,  // 0..7: 1 to 8
		kGlide,   // 0 none, 1..127: 1 ms to 4.1 s
		kFine,    // 0..127: -50 to +49 cents, 64 none
		kLevel,   // 0..127, 96 plain
		kByHand,  // a bit for each setting that was set by hand, and so doesn't follow the model
		kParamCount
	};
	static constexpr int32_t kSettings = 8;
	static constexpr int32_t kMostVoices = 8;
	static constexpr int32_t kSoundRevision = 1;
	/// "M24", a version, the model, seven controls of two bytes, eight settings and kByHand
	static constexpr size_t kRecordBytes = 28;
	static int32_t paramMax(int32_t id);

	[[nodiscard]] ControlInfo controlInfo(int32_t control) const override;
	[[nodiscard]] int32_t patchPosition(int32_t control) const override;
	[[nodiscard]] bool controlIdle(int32_t control) const override;
	[[nodiscard]] const char* controlIdleWhy(int32_t control) const override;
	void setControl(int32_t control, int32_t position) override;
	void releaseControl(int32_t control) override;
	void controlText(int32_t control, int32_t position, std::span<char> text) const override;

	[[nodiscard]] int32_t places(int32_t control) const override { return control == kModel ? m24::places() : 0; }
	[[nodiscard]] PlaceInfo placeInfo(int32_t control, int32_t place) const override;
	[[nodiscard]] int32_t placeOf(int32_t control, int32_t position) const override;
	[[nodiscard]] int32_t placePosition(int32_t control, int32_t place) const override;
	void look(const int32_t* mapPosition) override;
	/// A control's position for a model's number, and back
	static int32_t positionOfNumber(int32_t number);
	static int32_t numberAt(int32_t position);

	[[nodiscard]] int32_t settingPages() const override { return 1; }
	[[nodiscard]] const char* settingPageName(int32_t page) const override { return page == 0 ? "SHAPE" : ""; }
	[[nodiscard]] SettingInfo settingInfo(int32_t page, int32_t slot) const override;
	[[nodiscard]] int32_t setting(int32_t page, int32_t slot) const override;
	void setSetting(int32_t page, int32_t slot, int32_t value) override;
	[[nodiscard]] int32_t settingHome(int32_t page, int32_t slot, int32_t loaded) const override;
	void settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const override;
	[[nodiscard]] const char* settingIdle(int32_t page, int32_t slot) const override;

	struct Preset {
		const char* name;
		uint8_t number;
		uint16_t controls[7]; ///< kKnob2 and on
		uint8_t settings[kSettings];
	};
	static constexpr int32_t kPresets = 32;
	static const Preset kPreset[kPresets];
	/// Sets preset 0..kPresets-1; false for any other index.
	bool loadPreset(int32_t index);

	/// Starts with preset 0. Its voices' memory is part of it, about 17 KB each.
	M24();

	void noteOn(int32_t note, int32_t velocity) override;
	void noteOff(int32_t note) override;
	void allNotesOff() override;
	void choke() override;
	void allSoundOff() override;
	void sustainPedal(bool down) override;
	void pitchBend(int32_t bend) override;
	[[nodiscard]] int32_t paramCount() const override { return kParamCount; }
	void setParam(int32_t id, int32_t value) override;
	[[nodiscard]] int32_t param(int32_t id) const override { return (id >= 0 && id < kParamCount) ? record_[id] : 0; }
	void renderAdd(int32_t* stereo, size_t frames) override;
	[[nodiscard]] bool sounding() const override;
	[[nodiscard]] int32_t voiceLimit() const override { return own(kVoices, chosen()) + 1; }
	[[nodiscard]] size_t maxRecordBytes() const override { return kRecordBytes; }
	size_t save(std::span<uint8_t> record) const override;
	bool load(std::span<const uint8_t> record) override;
	[[nodiscard]] int32_t soundRevision() const override { return kSoundRevision; }
	[[nodiscard]] const char* name() const override { return "M24"; }

private:
	struct Note {
		m24::Voice voice;
		bool on = false;    ///< it sounds, or has yet to
		bool down = false;  ///< its key
		bool held = false;  ///< its key, or the pedal
		int32_t key = 0;
		uint32_t dice = 0;  ///< its own random numbers, so that voices don't draw from each other
		uint32_t since = 0; ///< larger: later
		float pitch = 0.0f, target = 0.0f;
		float velocity = 0.0f, tone = 0.0f;
		float left[m24::Voice::kBlock], right[m24::Voice::kBlock];
		int32_t rest = 0;   ///< frames of those still to come
		float gains[4] = {}; ///< first and second output to left, then to right: as the last block ended
		bool fresh = false;  ///< the gains start where they are wanted
		float offset[2] = {}; ///< what of left and right doesn't move, taken away
	};
	static constexpr int32_t kFade = 11 * m24::Voice::kBlock; ///< 3 ms

	int16_t record_[kParamCount]; ///< the sound as loaded or set: what save() writes
	int16_t loaded_[kSettings];   ///< the settings as loaded, and which of them were set by hand then
	int16_t loadedByHand_ = 0;
	int32_t live_[kControls];     ///< what a live control plays, if it is set
	bool controlSet_[kControls] = {};
	int32_t shown_ = 0; ///< the model looked at (look()), or 0

	Note notes_[kMostVoices];
	uint8_t arpeggio_[m24::Voice::kArpeggioBytes] = {};
	uint32_t clock_ = 0;
	uint8_t keys_[16]; ///< with one voice: the keys down, the latest last
	int32_t keyCount_ = 0;
	bool pedal_ = false;
	float bend_ = 0.0f;
	/// What is left of voices that were taken: a ring, added to the output
	float fadeLeft_[kFade], fadeRight_[kFade];
	int32_t fadeAt_ = 0, fadeRest_ = 0;

	[[nodiscard]] int32_t chosen() const { return controlSet_[kModel] ? live_[kModel] : record_[kModel]; }
	[[nodiscard]] int32_t shown() const { return shown_ != 0 ? shown_ : chosen(); }
	/// A control's or a setting's own value with that model chosen: the record's, or the model's home
	[[nodiscard]] int32_t own(int32_t id, int32_t number) const;
	/// And what plays: a live control's value, if it is set
	[[nodiscard]] int32_t playing(int32_t control, int32_t number) const {
		return controlSet_[control] ? live_[control] : own(control, number);
	}
	void setRecord(const int32_t (&values)[kParamCount]);
	void strike(Note& note, int32_t key, int32_t velocity, bool tied);
	void release(Note& note);
	void fade(Note& note);
	void block(Note& note);
	[[nodiscard]] float pitchOf(int32_t key, int32_t number) const;
};

} // namespace hosted
