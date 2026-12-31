/* SPDX-License-Identifier: GPL-3.0-or-later */
// Where a Sound keeps its hosted engine (hosted_engine.h): empty in the Deluge's own synth modes. The one thing the
// engine patch adds to a Sound, so that making, freeing and choosing the engine stay on this side.
#pragma once

#include "control_curves.h"
#include "hosted_engine.h"

namespace hosted {

/// The hosted engines. A new one is a value here, a row in kEngines and a case in Slot::set(): no engine patch
/// line. The values are not saved; a file names its engine by savedName.
enum class Kind : uint8_t { NONE, FM1_8P, BASS_303, MINI, DRUM, RXL, M24 };

struct EngineInfo {
	Kind kind;
	const char* savedName; ///< in a song or preset file: hostedEngine="fm1-8p". Never changes once files exist
	const char* menuName;  ///< its option in the synth mode menu, and its name on a display
};
inline constexpr EngineInfo kEngines[] = {
    {Kind::FM1_8P, "fm1-8p", "FM1-8P"},
    {Kind::BASS_303, "303", "303"}, // Open303 (bass303/open303_hosted.h)
    {Kind::MINI, "mini", "MINI"},   // DeluQ's own three-oscillator monosynth (mini/mini_hosted.h)
    {Kind::DRUM, "drum", "DRUM"},   // DeluQ's own drum synth voice (drum/drum_hosted.h)
    {Kind::RXL, "rxl", "RXL"},      // the second drum synth: metal, FM and clicks (rxl/rxl_hosted.h)
    {Kind::M24, "m24", "M24"},      // many models in one synth (m24/m24_hosted.h)
};
inline constexpr int32_t kNumEngines = sizeof kEngines / sizeof kEngines[0];

/// The engine a file names: NONE for a name this build doesn't know (a later DeluQ's engine).
Kind kindOfSavedName(const char* savedName);
/// Its row; nullptr for NONE.
const EngineInfo* infoOf(Kind kind);

/// There is no synth mode for a hosted engine: a Sound with one is in the Deluge's FM mode (no Deluge filter, noise
/// or osc types) and the Slot says which engine plays it. In the synth mode menu each engine is an option of its
/// own, the engines in kEngines' order from option `at` on, the Deluge's later modes after them. These map between
/// the menu's option and (the Sound's mode number, its engine); the menu (engine patch 0019) holds no list.
namespace menu {
constexpr int32_t optionOf(int32_t mode, Kind kind, int32_t at) {
	for (int32_t i = 0; i < kNumEngines; i++) {
		if (kEngines[i].kind == kind) {
			return at + i;
		}
	}
	return mode < at ? mode : mode + kNumEngines;
}
constexpr Kind kindOf(int32_t option, int32_t at) {
	return (option >= at && option < at + kNumEngines) ? kEngines[option - at].kind : Kind::NONE;
}
/// `hostMode`: the mode a hosted sound is in (SynthMode::FM's number).
constexpr int32_t modeOf(int32_t option, int32_t at, int32_t hostMode) {
	return option < at ? option : option < at + kNumEngines ? hostMode : option - kNumEngines;
}
/// Puts the engines' names into the menu's options, from `at` on.
template <typename Options>
void addNames(Options& options, int32_t at) {
	for (int32_t i = 0; i < kNumEngines; i++) {
		options.insert(options.begin() + at + i, kEngines[i].menuName);
	}
}
} // namespace menu

/// The Deluge's side of the live controls (hosted_engine.h): eight ordinary unpatched params of a Sound, "hosted
/// control 1 to 8" (engine patch 0020), whose names here are all the firmware knows of them.
namespace control {
/// In a song or a preset. Never change once files exist.
inline constexpr const char* kFileNames[Engine::kControls] = {
    "hostedControl1", "hostedControl2", "hostedControl3", "hostedControl4",
    "hostedControl5", "hostedControl6", "hostedControl7", "hostedControl8",
};
/// On a screen that doesn't know the sound (the engine's own names are Engine::controlInfo's).
inline constexpr const char* kPlainNames[Engine::kControls] = {
    "Hosted 1", "Hosted 2", "Hosted 3", "Hosted 4", "Hosted 5", "Hosted 6", "Hosted 7", "Hosted 8",
};
/// Which control a file's name is, 0 to 7, or -1.
constexpr int32_t indexOfFileName(const char* name) {
	for (int32_t control = 0; control < Engine::kControls; control++) {
		const char* a = name;
		const char* b = kFileNames[control];
		while (*a != 0 && *a == *b) {
			a++;
			b++;
		}
		if (*a == 0 && *b == 0) {
			return control;
		}
	}
	return -1;
}
} // namespace control

/// Alive while the audio routine runs: AudioEngine::routine() holds one (engine patch 0019). The trap that keeps
/// an engine from being made or freed there (Slot::set).
class InAudioRoutine {
public:
	InAudioRoutine() { depth_++; }
	~InAudioRoutine() { depth_--; }
	InAudioRoutine(const InAudioRoutine&) = delete;
	InAudioRoutine& operator=(const InAudioRoutine&) = delete;
	[[nodiscard]] static bool now() { return depth_ > 0; }

private:
	static inline int32_t depth_ = 0;
};

class Slot {
public:
	Slot() = default;
	~Slot();
	Slot(const Slot&) = delete;
	Slot& operator=(const Slot&) = delete;
	/// Another number for every slot ever made: tells a sound from a later one that was given the same memory.
	[[nodiscard]] uint32_t serial() const { return serial_; }

	/// Makes the engine of `kind`, or frees the one there for NONE; the same kind again keeps the engine and its
	/// sound. It allocates: never from the audio routine, and not while the audio routine may be rendering this
	/// Sound (a mode change or a file load, as for the Sound's other state). Without memory the slot stays empty and
	/// the Sound is a plain FM synth. Trapped: a call inside the audio routine (InAudioRoutine), or while this slot renders, does
	/// nothing but count itself (refusedSets()), so a wrong caller costs a mode change and never the audio.
	void set(Kind kind);
	/// How many hostedRecord texts an engine has refused since start-up (each kept, see savedRecord()).
	[[nodiscard]] static uint32_t unreadRecords() { return unread_; }
	/// Room for a "hosted..." tag's name with its closing 0; a longer one is no tag of ours.
	static constexpr size_t kMaxTagName = 32;
	/// How many set() calls the trap has refused since start-up: 0 unless something is wrong.
	[[nodiscard]] static uint32_t refusedSets() { return refused_; }

	/// A hosted control's param value that means "nobody has set it": the control plays the record's own value, so a
	/// preset or song from before the controls, and a new sound, play as their records. A knob's steps are 2^25
	/// apart, so a knob never stands on it, and no engine's patchPosition() gives it.
	static constexpr int32_t kUnset = curve::kUnsetMarker;
	/// Whether a control's param is unset: the marker, on a param with no automation. Such a param is not saved, so
	/// a song or preset of plain sounds is the file it was before the controls.
	[[nodiscard]] static constexpr bool isUnset(int32_t value, bool automated) { return !automated && value == kUnset; }
	/// The engine's name for a control, for a screen; nullptr for an empty slot or a control the engine doesn't use.
	[[nodiscard]] const char* controlName(int32_t control) const {
		const char* name = engine_ != nullptr ? engine_->controlInfo(control).name : "";
		return name[0] != 0 ? name : nullptr;
	}
	/// What a screen needs of a control: its name, whether it has a center, its choices. Nameless for an empty slot.
	[[nodiscard]] ControlInfo controlInfo(int32_t control) const {
		return engine_ != nullptr ? engine_->controlInfo(control) : ControlInfo{"", false, 0};
	}
	/// Whether a control does nothing with the sound loaded (Engine::controlIdle()).
	[[nodiscard]] bool controlIdle(int32_t control) const { return engine_ != nullptr && engine_->controlIdle(control); }
	/// A control's value at a position as a screen shows it ("1.20 kHz"), with a closing 0; "" for an empty slot.
	void controlText(int32_t control, int32_t position, std::span<char> text) const {
		if (engine_ != nullptr) {
			engine_->controlText(control, position, text);
		}
		else if (!text.empty()) {
			text[0] = 0;
		}
	}
	/// Why a control is idle (Engine::controlIdleWhy()); "" for none.
	[[nodiscard]] const char* controlIdleWhy(int32_t control) const {
		return engine_ != nullptr ? engine_->controlIdleWhy(control) : "";
	}

	/// The engine's settings (Engine::settingPages() and on): none for an empty slot.
	[[nodiscard]] int32_t settingPages() const {
		return engine_ != nullptr ? std::min(engine_->settingPages(), Engine::kSettingPages) : 0;
	}
	[[nodiscard]] const char* settingPageName(int32_t page) const {
		return page >= 0 && page < settingPages() ? engine_->settingPageName(page) : "";
	}
	/// Nameless for a slot the page leaves empty, and for a page there isn't.
	[[nodiscard]] SettingInfo settingInfo(int32_t page, int32_t slot) const {
		return isSetting(page, slot) ? engine_->settingInfo(page, slot) : SettingInfo{"", 0, -1, false};
	}
	[[nodiscard]] int32_t setting(int32_t page, int32_t slot) const {
		return isSetting(page, slot) ? engine_->setting(page, slot) : 0;
	}
	/// The setting as the sound was loaded (a record read from a file, or the engine's first sound): what a reset
	/// goes back to, and what a screen marks a change against. In memory only: a sound saved and loaded again is
	/// then the loaded one.
	[[nodiscard]] int32_t loadedSetting(int32_t page, int32_t slot) const {
		return isSetting(page, slot) ? engine_->settingHome(page, slot, loaded_[page][slot]) : 0;
	}
	/// Sets it; false if there is no such setting or it has that value already. A player's edit, as
	/// controlsEdited(). No allocation.
	bool setSetting(int32_t page, int32_t slot, int32_t value);
	void settingText(int32_t page, int32_t slot, int32_t value, std::span<char> text) const {
		if (isSetting(page, slot)) {
			engine_->settingText(page, slot, value, text);
		}
		else if (!text.empty()) {
			text[0] = 0;
		}
	}
	[[nodiscard]] const char* settingIdle(int32_t page, int32_t slot) const {
		return isSetting(page, slot) ? engine_->settingIdle(page, slot) : nullptr;
	}
	/// A control that is a map of models (Engine::places()): how many places, what each is, and which one a param value
	/// plays, unset too.
	[[nodiscard]] int32_t places(int32_t control) const { return engine_ != nullptr ? engine_->places(control) : 0; }
	[[nodiscard]] PlaceInfo placeInfo(int32_t control, int32_t place) const {
		return place >= 0 && place < places(control) ? engine_->placeInfo(control, place) : PlaceInfo{"", "", ""};
	}
	[[nodiscard]] int32_t placeOf(int32_t control, int32_t paramValue) const {
		return places(control) > 0 ? engine_->placeOf(control, mapPosition(control, paramValue)) : 0;
	}
	[[nodiscard]] int32_t placePosition(int32_t control, int32_t place) const {
		return places(control) > 0 ? engine_->placePosition(control, place) : 0;
	}
	/// While one of these lives, what the slot says of names, texts, places and settings is of the sound with its map at
	/// that param value (a held step's, or one the audio hasn't had yet).
	class Look {
	public:
		Look(const Slot& slot, int32_t mapValue) : engine_(slot.engine_) {
			if (engine_ != nullptr) {
				const int32_t position = slot.mapPosition(0, mapValue);
				engine_->look(&position);
			}
		}
		~Look() {
			if (engine_ != nullptr) {
				engine_->look(nullptr);
			}
		}
		Look(const Look&) = delete;
		Look& operator=(const Look&) = delete;

	private:
		Engine* engine_;
	};
	/// The loaded sound's name, as the engine has it; "" for an empty slot.
	[[nodiscard]] const char* soundName() const { return engine_ != nullptr ? engine_->name() : ""; }
	/// The eight controls' param values, as the Sound has them now: before each render and each note-on. The engine
	/// hears only of a change. No allocation.
	void applyControls(std::span<const int32_t, Engine::kControls> positions);
	/// A player has turned a control (not automation playing): the sound is no longer the one a kept, unreadable
	/// record stood for, so that text is not saved again; the engine's own record is, with the controls beside it.
	/// No allocation and nothing freed: callable from anywhere.
	void controlsEdited() { keptStale_ = keptStale_ || (engine_ != nullptr && keptRecord_ != nullptr); }
	/// Where a control stands: its param value, or for an unset one the record's position. For a screen.
	[[nodiscard]] int32_t controlPosition(int32_t control, int32_t paramValue) const {
		return (paramValue == kUnset && engine_ != nullptr) ? engine_->patchPosition(control) : paramValue;
	}

	/// The engine's renderAdd, with the slot marked as rendering meanwhile; nothing for an empty slot.
	void renderAdd(int32_t* stereo, size_t frames) {
		if (engine_ != nullptr) {
			rendering_ = true;
			engine_->renderAdd(stereo, frames);
			rendering_ = false;
		}
	}
	[[nodiscard]] Kind kind() const { return kind_; }
	/// What a file says of this slot. There is something to save with an engine, and also with none when the file this
	/// sound came from named an engine this build doesn't have (a later DeluQ's): its name, record, sound revision and
	/// voice count are kept as read and written back, so that build still finds its sound. Such a sound plays here as
	/// the plain FM synth the rest of its file describes. The kept text goes at the next set() (a mode chosen here).
	[[nodiscard]] bool saved() const { return engine_ != nullptr || keptName_ != nullptr; }
	/// The engine's name in a file; "" when there is nothing to save.
	[[nodiscard]] const char* savedName() const;
	/// The record as text: the engine's, written into `scratch` (kMaxRecordText always fits), or the kept one;
	/// nullptr for none. A record the engine could not read is a kept one too: the engine plays its first sound, and
	/// the text is written back as it was, so a save never puts the default in place of a sound that didn't load.
	[[nodiscard]] const char* savedRecord(std::span<char> scratch) const;
	/// The engine's sound revision and voice count, or the kept ones; -1 for none.
	[[nodiscard]] int32_t savedSoundRevision() const;
	[[nodiscard]] int32_t savedVoices() const;
	/// A "hosted..." tag or attribute of a sound's file: hostedEngine makes that engine, hostedRecord loads its sound
	/// (text that isn't a record leaves the engine's first sound), in either order. With an engine, any other tag is
	/// skipped: hostedSoundRevision and hostedVoices are for readers of the file, and a later DeluQ's tags are not this
	/// build's. An unknown engine's name makes none, and the four tags are kept (saved()). True when the slot holds an
	/// engine afterwards. It allocates, as set() does.
	bool readTag(const char* name, const char* value);
	/// Whether there was no memory for what a file's tags asked for: the engine, or a text to keep. The sound isn't the file's
	/// then, and a save would lose it, so whoever reads the file gives it up. To be asked after each readTag().
	[[nodiscard]] bool outOfMemory() const { return outOfMemory_; }
	/// How often that has been so for any slot. An engine's memory is the host's, so room made in the firmware's gives none of it:
	/// who reads a file and sees this go up need not try again.
	[[nodiscard]] static uint32_t timesOutOfMemory() { return timesOutOfMemory_; }

	/// For tests of what a host does with an engine no build has yet (more pages of settings than DRUM's): the slot
	/// takes this engine as its own, in place of any it had, and frees it as its own. Its kind is NONE, so no file
	/// names it. Never from the audio routine.
	void adoptForTest(Engine* made);

	/// For tests: while one lives there is no memory for an engine, or for the texts a slot keeps.
	enum class Lack : uint8_t { NOTHING, ENGINES, TEXTS };
	class NoMemoryForTest {
	public:
		explicit NoMemoryForTest(Lack lack) { lack_ = lack; }
		~NoMemoryForTest() { lack_ = Lack::NOTHING; }
		NoMemoryForTest(const NoMemoryForTest&) = delete;
		NoMemoryForTest& operator=(const NoMemoryForTest&) = delete;
	};

	[[nodiscard]] Engine* get() const { return engine_; }
	Engine* operator->() const { return engine_; }
	explicit operator bool() const { return engine_ != nullptr; }
	/// A note or a tail is out: false for an empty slot.
	[[nodiscard]] bool sounding() const { return engine_ != nullptr && engine_->sounding(); }

	/// The sound as a song's text (hex of the engine's record, with a closing 0), into `text`: the characters
	/// written, 0 for an empty slot or too little room. kMaxRecordText always fits.
	static constexpr size_t kMaxRecordText = 2 * 512 + 1;
	size_t recordText(std::span<char> text) const;
	/// Loads such text; false, and the sound as it was, for an empty slot or text that isn't a record.
	bool loadRecordText(const char* text);

private:
	/// The map's own position is the record's, whatever is looked at.
	[[nodiscard]] int32_t mapPosition(int32_t control, int32_t paramValue) const {
		return paramValue == kUnset && engine_ != nullptr ? engine_->patchPosition(control) : paramValue;
	}
	void dropKept();
	/// Memory of its own; nullptr for a text far too long to be a record, or without memory (outOfMemory()).
	char* copyOf(const char* text);
	void noMemory() {
		outOfMemory_ = true;
		timesOutOfMemory_++;
	}
	void forgetApplied();
	/// The settings as they are now are the loaded sound's.
	void settingsLoaded();
	[[nodiscard]] bool isSetting(int32_t page, int32_t slot) const {
		return page >= 0 && page < settingPages() && slot >= 0 && slot < Engine::kSettingsAPage;
	}

	static inline uint32_t made_ = 0;
	uint32_t serial_ = ++made_;
	Engine* engine_ = nullptr;
	Kind kind_ = Kind::NONE;
	char* keptName_ = nullptr;   ///< an engine this build doesn't have, as its file named it
	char* keptRecord_ = nullptr; ///< a record read with no engine to take it
	bool keptStale_ = false; ///< the kept record is no longer this sound: a control has been moved since
	int32_t applied_[Engine::kControls] = {kUnset, kUnset, kUnset, kUnset, kUnset, kUnset, kUnset, kUnset};
	int16_t loaded_[Engine::kSettingPages][Engine::kSettingsAPage] = {};
	int32_t keptSoundRevision_ = -1;
	int32_t keptVoices_ = -1;
	bool outOfMemory_ = false;
	volatile bool rendering_ = false;
	static inline Lack lack_ = Lack::NOTHING; ///< NoMemoryForTest
	static inline uint32_t refused_ = 0;
	static inline uint32_t unread_ = 0;
	static inline uint32_t timesOutOfMemory_ = 0;

	/// Loads the record into the engine, or keeps the text if the engine refuses it. Takes over `owned` if given.
	void loadOrKeep(const char* text, char* owned);
};

} // namespace hosted
