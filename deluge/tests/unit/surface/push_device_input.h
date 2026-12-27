// What the Push 2's Device page (push_device_page.h; the design: docs/ux/push-device-page.md) shows of the selected
// track's synth, read from the engine by the firmware's thread: the eight live controls of a hosted synth, or what the
// Deluge's two gold knobs turn on a track without one. Plain bytes with no padding and no pointers, as
// engine_status::Status, so it can be published the same way. A text that doesn't fill its array ends at the first 0,
// and lower case is shown as capitals, the font's only letters. All zeros is a page with nothing on it but the first
// track's name. No firmware headers.
#pragma once
#include "engine_status.h"
#include <cstdint>
#include <type_traits>

namespace surface::device {

/// How a control came by its value (design, section 3).
enum class State : uint8_t {
	unset,      ///< The preset's own: never set, no automation
	set,        ///< Turned, or saved so
	automated,  ///< It has automation
	overridden, ///< It has automation, and a turn is overriding it for now (AutoParam::getOverridingTime())
};

/// One of a hosted synth's live controls (hosted::ControlInfo and what goes with it).
struct Control {
	/// Where it is: 0 (the bottom) to 1 (the top), or for a bipolar one -1 to 1; positionOf() makes it. What is out of
	/// range is shown at the nearer end.
	/// A double: a float is a hair off some of the engine's values, and the hair is a pixel where the place on the bar
	/// is a half (a setting 28 of 63 past its center)
	double position;
	double preset;   ///< Where the preset has it, likewise
	char name[12];   ///< ControlInfo::name, at most 8 characters; empty: a slot the synth doesn't use
	char text[16];   ///< controlText() at the position: "442 Hz", "1:86 2:100", or why it does nothing: "GATE", "--"
	uint8_t choices; ///< ControlInfo::choices: 0 continuous, else the number of positions
	bool bipolar;    ///< ControlInfo::bipolar
	bool idle;       ///< It does nothing in this sound: its name and text are dim, with no bar
	State state;
	/// Idle: why, in the bar's place ("MIX NOISE", at most 9 characters); empty for a synth that says it in text
	char why[16];
};

/// A Deluge param value, the whole signed 32-bit range, as Control::position and preset have it.
constexpr double positionOf(int32_t value, bool bipolar) {
	double const fromCenter = double(value) / 2147483648.0;
	return bipolar ? fromCenter : (fromCenter + 1) / 2;
}

/// A knob's position, 0 to 128 (engine_status::Track::volume), likewise.
constexpr double positionOfKnob(int position, bool bipolar) {
	return bipolar ? position / 64.0 - 1 : position / 128.0;
}

/// What one of the Deluge's gold knobs turns, as the Deluge shows it (design, section 7).
struct GoldKnob {
	int16_t number;   ///< What its popup shows (View::calculateKnobPosForDisplay()): 0 to 50, or -25 to 25 for a pan
	char name[27];    ///< getParamDisplayName(), "LPF frequency"; empty: it turns nothing
	uint8_t position; ///< The knob's, 0 to 128
	bool bipolar;     ///< Its bar starts at the center (isParamBipolar())
	bool pan;         ///< Its number is shown with a side: L13, C, R25
};

/// Whose params the gold knobs turn: the page's line says it.
enum class Whose : uint8_t {
	none,  ///< Nobody's: on a CV track always, elsewhere when the Deluge has nothing under them
	track, ///< A synth's or audio track's
	kit,   ///< A kit's, in its clip view with Affect Entire on
	drum,  ///< The selected drum's, there with Affect Entire off
	midi,  ///< A MIDI track's CCs
	song,  ///< The song's, in song view and the Arranger: not the selected track's
	songOff, ///< Nobody's there, with the song's Affect Entire off: Shift + Device gives them the song
};

/// What the page has over its track's color bar.
enum class Shows : uint8_t {
	nothing,   ///< Not known yet
	controls,  ///< A hosted synth's
	goldKnobs, ///< No hosted synth
};

inline constexpr int kSettingPages = 3;

/// A synth whose first control is a map of its models (engine_status::Device::places): what stands where is hosted_maps.h's.
struct Map {
	uint8_t engine; ///< hosted::Kind
	uint8_t places; ///< 0: no map
	uint8_t place;  ///< The model that plays
	uint8_t before; ///< The one it was as the encoder was touched
	bool letGo;     ///< And knobs set by hand have been let go of since, which undo brings back
	uint8_t spare[3];
};

/// The song, which the page can show in the sound's place (docs/ux/push-song-compressor.md).
struct Song {
	static constexpr int kControls = 6;
	Control controls[kControls]; ///< Its compressor's: encoder i turns controls[i]. As settings: never automated
	GoldKnob gold[2]; ///< Outside a clip's view: what the Deluge's gold knobs turn there
	Whose whose;      ///< There: song or songOff
	bool clipView;    ///< A clip's view is up: the gold knobs are the clip's
	bool step;        ///< A step is held in it: the song's controls turn nothing
	bool masterGlue;  ///< The second compressor is on too, which the meter doesn't count
	int16_t reduction; ///< Taken off now, tenths of a dB
	int16_t held;      ///< The most of it in the last 1.5 s (reduction_hold.h)
	char off[16];      ///< Why nothing is taken off: "NO THRESH"; empty while the compressor is on
};

struct Input {
	/// The selected track, as engine_status::Status::currentTrack: an index into its tracks, whose name, color and
	/// place in the grid the page shows. Out of range: none, SELECT A TRACK BELOW.
	int32_t track;
	Shows shows;
	Whose whose;
	bool step; ///< A step is held in the clip: the controls are at its own values, which a turn changes
	bool drum; ///< The hosted synth is on a kit's drum: the page says how to get to the kit
	char engine[12];     ///< The hosted synth's menuName, "FM1-8P"; empty: the track's kind, "SYNTH"
	char preset[32];     ///< The drum's name, for a kit's drum with a hosted synth; empty: the track's name
	/// How many pages of settings the synth has beside its controls (design: docs/ux/push-device-page-2.md): 0 for
	/// most, and the page is then as it was, without keys
	uint8_t pages;
	uint8_t clips;   ///< How many clips the track has: with more than one the page says whose a turn is
	bool recordOn;   ///< Record is on: a setting's page says that nothing of it is recorded
	char pageNames[kSettingPages][7]; ///< The settings' pages, "SHAPE"; the controls' own is MAIN
	uint8_t spare[4];    ///< The controls hold doubles: they start at a multiple of 8
	Control controls[8]; ///< With Shows::controls: encoder i turns controls[i]
	/// The settings, page by page: as controls, but never automated. set: not the sound's as it was loaded
	Control settings[kSettingPages][8];
	GoldKnob gold[2];    ///< With Shows::goldKnobs: the upper knob, encoder 1, and the lower, encoder 2
	engine_status::KitDrums drums; ///< The kit's, for the keys below while they are the drums' (Hand::drums)
	uint8_t spare2[5];
	Song song;
	Map map;
};
static_assert(std::is_trivially_copyable_v<Input>);
static_assert(sizeof(Control) == 8 + 8 + 12 + 16 + 4 + 16 && sizeof(GoldKnob) == 2 + 27 + 3);
static_assert(sizeof(Song) == Song::kControls * sizeof(Control) + 2 * sizeof(GoldKnob) + 8 + 16, "no padding");
static_assert(sizeof(Input) == 8 + 12 + 32 + 24 + 4 + (1 + kSettingPages) * 8 * sizeof(Control) + 2 * sizeof(GoldKnob)
                                    + sizeof(engine_status::KitDrums) + 5 + sizeof(Song) + sizeof(Map),
              "no padding");

} // namespace surface::device
