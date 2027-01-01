// The Push 2's Device page (the design: docs/ux/push-device-page.md): the eight live controls of the synth on the
// selected track, one under each encoder: its name, its value, a bar with the preset's own place on it, and AUTO. The
// top strip says what is being turned: the track's number, the synth and the preset. A track without a hosted synth
// shows what the Deluge's two gold knobs turn. The readouts, the name keys, the popup and the dock are the Mix page's
// (push_page.h).
//
// Display only, and pure. There is no model of its own: what the two pages share over time (the readouts, NO SONG, the
// popup) is the Mix page's Model's, which follows the engine whichever page shows. pageOf() puts the engine's controls
// (push_device_input.h) in its place; render() draws the result.
#pragma once
#include "engine_status.h"
#include "push2_frame.h"
#include "push_device_input.h"
#include "push_mix_page.h"
#include "push_page.h"
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace surface::device {

using push_page::Pixels;

/// What the player's hands are on, as the surface knows it.
struct Hand {
	std::optional<int> touched; ///< An encoder, 0 to 7
	bool mute = false;          ///< Mute is held, or latched
	bool solo = false;          ///< Solo is held
	bool remove = false;        ///< Delete is held
	bool shift = false;         ///< Shift is held
	int page = 0;               ///< The page shown: 0 MAIN, the controls; 1 and up the synth's pages of settings
	/// The page was just chosen, or first turned since it or the sound changed: for 1.5 s it says whose a turn is
	bool whose = false;
	/// The keys below are the kit's drums, this one the first (docs/ux/push-device-page-2.md section 6); else the tracks
	bool drums = false;
	int firstDrum = 0;
	bool song = false; ///< The song is shown, not a sound (docs/ux/push-song-compressor.md)
	int songPage = 0;  ///< Its page: 0 COMP, 1 KNOBS
	bool exportKey = false; ///< There is an exporter: the song's pages have the key EXPORT (docs/ux/push-export-page.md)
	bool map = false;  ///< The synth's first control is turned: the map of its models is shown
	/// HAZE's page is shown (push_haze_page.h), its columns the shares of the kit's drums, and its seventh key says BACK
	bool haze = false;
	bool hazeDrums = false;
	bool back = false;
	/// HAZE is frozen, and letting go of Convert ends it: on every page
	bool frozen = false;
	bool freezeEnds = false;
	/// The map has gone, another model was chosen on it, and a knob is automated: for 1.5 s it says that that stays
	bool autoStays = false;
	bool operator==(Hand const&) const = default;
};

/// What stands in the preset's place in the top strip.
struct Notice {
	std::string words;
	uint16_t color = 0;
	bool box = false;        ///< Black on a box of the color: something is held. Else plain words: how the track is
	bool wholeStrip = false; ///< It takes the number's and the synth's place too
	/// On a page with keys: it stays, so the drum's name stays beside it (NO AUTO, MUTED); else it takes the name's place
	bool lasting = false;
	bool operator==(Notice const&) const = default;
};
/// The one thing said in the preset's place, by the design's order (section 2, "What stands in the preset's place"), or
/// nothing: the preset.
std::optional<Notice> noticeOf(Input const& input, engine_status::Track const& track,
                               engine_status::Status const& status, Hand const& hand);

/// The page as shown: everything render() draws.
struct Page : push_page::Strip {
	std::string message; ///< "SELECT A TRACK BELOW", "NO SONG" or "STARTING" in the middle, or empty
	bool shown = false;  ///< A track: without one there is only the message
	std::string number;  ///< Its place in the Session grid, from 1; empty for one that isn't in it
	std::string engine;  ///< "FM1-8P", "SYNTH"
	std::string preset;  ///< Cut to fit when drawn
	std::optional<Notice> notice; ///< In the preset's place
	uint16_t color = 0;  ///< The track's, trackColor(), full
	bool dimmed = false; ///< The engine wouldn't play the track: its color bar dims, its controls don't
	Input input{};       ///< The controls or the gold knobs
	bool cv = false;     ///< A CV track: what the page says when the gold knobs turn nothing
	std::optional<int> touched; ///< The encoder a hand is on, 0 to 7
	std::array<push_page::NameKey, push_page::kColumns> keys{};
	/// A synth with settings (docs/ux/push-device-page-2.md): the pages' keys in the strip's first columns, MAIN and the
	/// synth's own. Empty for a synth without, whose page is as it was
	struct PageKey {
		std::string name;
		bool changed = false; ///< Something on it isn't the sound's own: a square after its word
	};
	std::vector<PageKey> pageKeys;
	/// Where the names in the strip begin: after the pages' keys, or after the three of the song's
	int namesLeft = 0;
	/// A synth with a map of models (hosted_maps.h), turned: every place in its columns, a group each, in place of the controls
	struct Place {
		std::string_view group, name, line;
	};
	std::vector<Place> map; ///< Empty: the controls
	int pageShown = 0; ///< Which of them: its columns are input.controls, or input.settings[pageShown - 1]
	/// In the bank's place, while the keys are the kit's drums: "DRUMS 1/2" over the button that goes to the next eight, or
	/// "DRUMS" when these are all, and the button does nothing
	std::string drums;
	bool moreDrums = false;
	bool songKey = false; ///< SONG over the seventh button, in the BPM's place: there is a song
	bool song = false;    ///< And it is shown: engine is "SONG", preset its name, input.song its controls
	bool exportKey = false; ///< EXPORT over the eighth button: on the song, where there is an exporter
	std::string popup; ///< The popup banner's text, or empty
	bool dock = false; ///< The OLED's picture in the middle (and no banner)
};

/// The page for what the Mix page's model shows now, the state it shows it from (mix::Model::status()), the engine's
/// controls, and what the hands are on.
Page pageOf(mix::Page const& mix, engine_status::Status const& status, Input const& input, Hand const& hand);

/// Draws the page on black into pixels, the dock with oled in it.
void render(Page const& page, OledImage oled, Pixels pixels);

/// Where a control's position is on its bar's 100 pixels: 0 to 99, a bipolar one's center 50. The nearer end for what
/// is out of range, the bottom for what isn't a number.
int barPlace(double position, bool bipolar);

/// How far a gain reduction reaches along its meter's 220 pixels: 20 a dB to 8 dB, where glue is, then 5 a dB to 20.
int reductionPlace(int tenths);

} // namespace surface::device
