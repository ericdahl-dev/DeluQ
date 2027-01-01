// The Push 2 surface adapter's core: the Push 2 played as the Deluge's front panel. Pure, no I/O: Push 2 MIDI in
// becomes verbs on the front panel (../firmware/front_panel.h: press, release, turn, scroll, command); what the front
// panel's mirror says changed becomes Push 2 MIDI. The Push side only: the PIC's encoding is the front panel's, and the I/O
// that moves messages to and from the Push 2 is not here.
#pragma once

#include "engine_status.h"
#include "front_panel.h"
#include "push_export_page.h"
#include "push_palette.h"
#include "scroll_command.h"
#include "surface_mapping.h"
#include "touch_strip.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace note_repeat {
class Repeater;
}

namespace surface {

class NoteRepeatPage;

/// One three-byte MIDI message (note on/off, control change).
struct MidiMessage {
	uint8_t status;
	uint8_t data1;
	uint8_t data2;
	bool operator==(const MidiMessage&) const = default;
};

/// The Deluge's encoders, as the surface names them.
using DelugeEncoder = front_panel::Encoder;

/// A track of the Session grid, for its key under the display on the Mix page: black for a column without one.
struct TrackKey {
	bool there = false;
	bool selected = false;       ///< The current clip's track
	bool muted = false;          ///< Muted, or in Session its clip off
	bool soloed = false;
	front_panel::Rgb color{}; ///< The track's, at its brightest
	bool operator==(TrackKey const&) const = default;
};
/// The grid's columns the Push's two windows show, from the Deluge's left edge.
using TrackKeys = std::array<TrackKey, 16>;

/// What Mute and Solo do now, for the display.
struct SwitchHold {
	std::optional<command_path::SwitchTrack::What> what; ///< What a key below the display does to its track; none: not held
	bool latched = false; ///< Mute latched, with Shift: nothing is let go
	bool tap = false;     ///< Letting go now switches the selected track
	bool operator==(SwitchHold const&) const = default;
};

/// What the core asks to be sent to the Push 2.
struct Output {
	std::vector<MidiMessage> toPush;  ///< Messages for the Push 2
	std::vector<std::vector<uint8_t>> sysexToPush; ///< Whole sysex messages for the Push 2, F0 to F7, in order
	/// Setup held and Record pressed: start or stop a WAV take (docs/ux/master-record.md). The Deluge saw nothing.
	bool wavCombo = false;
};

class Core {
public:
	/// repeater: what plays the pads of note repeat (note_repeat_page.h); none, and there is no note repeat.
	/// factoryColors: the Push 2's own palette, if it is known (push_palette.h).
	explicit Core(note_repeat::Repeater* repeater = nullptr,
	              std::optional<PushPalette::Colors> factoryColors = std::nullopt);
	~Core();

	/// When the Push 2 is (re)initialized (opened at boot or after being plugged back in): sends every pad and button
	/// LED black, so nothing an earlier run or Ableton lit stays lit, then shows what the mirror holds (the window's
	/// pads, the sidebar's colors, the lit LEDs, the window arrows), and starts reading its palette, to set it to the
	/// Deluge's colors.
	Output start(front_panel::Mirror const& shown);

	/// At a clean exit: puts the Push 2's own palette back (PushPalette::stop()), then sends every pad and button LED
	/// black. A touch strip bend held is centered, on the panel.
	Output stop(front_panel::FrontPanel& panel);

	/// When the awaited palette reply hasn't come for a while: as PushPalette::retry().
	Output retryPaletteRead();
	/// The Push 2's LED palette: how far its read is, and its factory colors.
	PushPalette const& palette() const { return palette_; }

	/// Where the firmware says the view is among its rows (touch_strip_command.h), as often as it likes: the touch strip
	/// takes it for its LEDs and to keep a swipe within the rows, during a swipe only when it changes.
	Output rowPlace(std::optional<touch_strip_command::RowPlace> place);

	/// A message from the Push 2: what it means on the Deluge is played on the panel.
	Output fromPush(MidiMessage message, front_panel::FrontPanel& panel);

	/// A whole sysex message from the Push 2, F0 to F7.
	Output fromPushSysex(std::span<const uint8_t> message);

	/// The Push 2 gone (unplugged) with presses held: each pad still held released (through note repeat first, as a
	/// release from the Push 2 is), then each button and sidebar button still held, on the panel, so the firmware holds
	/// none of them. None is held after it. A touch strip bend held is centered.
	Output releaseAll(front_panel::FrontPanel& panel);

	/// The tracks under the Mix page's keys, as the engine last said, as often as it likes: their colors on the keys.
	Output tracks(TrackKeys const& tracks);
	/// How many columns the grid those are of has, likewise: what Mute and Solo say with a key's strip.
	void columns(int count) { columns_ = count; }
	/// Which of the song's outputs each of the grid's columns is, and the grid column at the Deluge's left edge
	/// (engine_status::Status::grid, gridScroll), likewise: what a turn, Select, Mute and Solo say with a strip.
	void grid(std::span<uint8_t const> outputs, int scroll) {
		gridSaid_ = true;
		gridScroll_ = scroll;
		grid_.fill(engine_status::kNotListed);
		std::copy_n(outputs.begin(), std::min(outputs.size(), grid_.size()), grid_.begin());
	}
	/// The selected track, as the engine last said, wherever it is in the grid: what a tap of Mute or Solo is for, and what
	/// their lights show. Not there: none.
	Output selected(TrackKey const& track);
	/// Whether the firmware says a track can be selected now (command_path::Says): while it can't, the keys are dark, and
	/// do nothing.
	Output selectable(bool can);
	/// What the encoders turn on the Mix page: the volumes each time it is opened, the pans once chosen.
	command_path::Param mixParam() const { return mixParam_; }

	/// Whether Device opens the Device page (mapping::kDevicePage): off, Device alone is AFFECT ENTIRE.
	void enableDevicePage(bool on) { devicePage_ = on; }
	/// Whether the display shows the Device page (mapping::kDeviceCC): Device turns it on and off; Mix, Automate, Browse
	/// and Setup off. Never with the Mix page. Left by Browse, it comes back when the browser closes (device()'s menu),
	/// unless another page was asked for meanwhile.
	bool deviceShown() const { return deviceShown_; }
	/// The hosted engine of the current track, as the engine last said (engine_status::Status::currentTrack and
	/// Device::engine; engine 0 for none), and whether any of its controls is set or automated: what the page's encoders
	/// turn, and whether Delete has anything to put back. menu: a UI is open over the Deluge's view
	/// (engine_status::Status::menu), a browser among them.
	/// resettable: bit 0 for the controls, bit n for the engine's nth page of settings (one changed since the sound was
	/// loaded). pages: how many pages of settings the engine has (engine_status::Device::settingPages). sound: any
	/// number that is another for another sound on the same track, a kit's other drum. map: the engine's first control is a map
	/// of models (engine_status::Device::places).
	Output device(int track, uint8_t engine, uint8_t resettable, bool menu = false, uint8_t pages = 0,
	              uint32_t sound = 0, bool map = false);
	/// Whether MAIN shows the engine's map of models in its controls' place: from the first step of a turn of the map's encoder
	/// (a touch alone hides nothing) until the finger lifts, another control is turned, or kMapSeconds after the last step where
	/// no touch is felt.
	bool mapShown() const { return deviceShown_ && !songShown() && devicePage() == 0 && mapOpen_; }
	static constexpr double kMapSeconds = 1.5;
	/// The drums of the current track's kit (engine_status::KitDrums): how many have a key, 0 for a track whose keys are the
	/// tracks (no kit, or Affect Entire on), and which is selected, -1 for none. listed: how many there are, for HAZE's page,
	/// where they have keys with Affect Entire on too; -1: count. The keys go to the selected one's eight when it, or the
	/// track, changes. After device().
	Output drums(int count, int selected, int listed = -1);
	/// Whether the keys below the display are the kit's drums (docs/ux/push-device-page-2.md section 6): on the Device page,
	/// but not while Shift, Mute or Solo is held, when they are the tracks. And the drum on the first of them.
	/// On HAZE's page while it shows the drums' shares.
	bool drumKeys() const {
		return deviceShown_ && !songShown() && (!hazeShown() || hazeDrums_) && drumsHere() > 0 && !switching() && !shiftHeld();
	}
	int firstDrum() const { return firstDrum_; }
	/// The song, for the Device page (engine_status::SongPage): whether there is one, whether a clip's view is up, and whether
	/// any of its compressor's knobs is another than the song was loaded with, for Delete's light. After device().
	Output song(bool there, bool clipView, bool set);
	/// Whether the Device page shows the song, not a sound (docs/ux/push-song-compressor.md section 2): asked for with its key,
	/// or by itself in song view and the Arranger, where the selected track has no hosted engine. Not while HAZE's page is up.
	bool songShown() const { return deviceShown_ && !hazePage_ && songThere_ && (songAsked_ || songByItself()); }
	/// HAZE, as the engine last said (engine_status::Haze), as often as it says. After device(), drums() and song().
	Output haze(engine_status::Haze const& said);
	/// Whether the Device page shows HAZE's (docs/ux/push-haze.md section 3): opened by Shift and Convert, from the song's page,
	/// or by the key that says FROZEN; and there, whether by that key, which then says BACK, and whether the encoders are the
	/// shares of the current kit's drums.
	bool hazeShown() const { return deviceShown_ && hazePage_ && songThere_; }
	bool hazeByKey() const { return hazeByKey_; }
	bool hazeDrums() const { return hazeShown() && hazeDrums_; }
	/// Whether HAZE is frozen: as the player has just asked, until the engine has had the time to say so itself (kFreezeSaid).
	bool frozen() const { return frozen_; }
	/// Whether it is held by Convert, and letting go now ends it, no longer being a tap (kTapSeconds).
	bool freezeEnds() const { return frozen_ && convert_ == Convert::froze && !freezeTap(); }
	static constexpr double kFreezeSaid = 0.5;
	static constexpr double kBlinkSeconds = 0.5; ///< Convert's light while a freeze stays: this long bright, then dim
	/// Its page: 0 COMP, 1 KNOBS, the Deluge's gold knobs on the song, which a clip's view has not.
	int songPage() const { return songClipView_ ? 0 : songPage_; }
	static constexpr int kSongControls = 6; ///< COMP's, on the first encoders (command_path::SongControl)
	/// The page of the Device page that shows (docs/ux/push-device-page-2.md section 2): 0 MAIN, the live controls, or
	/// one of the engine's pages of settings, 1 and up, as the first upper keys choose it. Device opens the page on
	/// MAIN. The choice stays from sound to sound; a synth without that page shows MAIN meanwhile.
	int devicePage() const { return deviceEngine_ != 0 && devicePageWanted_ <= devicePages_ ? devicePageWanted_ : 0; }
	/// Whether Shift is held on the Push.
	bool shiftHeld() const;
	/// Counts the moments the page says whose a turn is, this clip's or every clip's: when the page is chosen, and at
	/// the first turn after the page or the sound has changed.
	uint32_t deviceSaid() const { return deviceSaid_; }
	/// The track encoders a finger rests on, bit n for encoder n + 1: the page inverts their names.
	uint8_t touched() const { return touched_; }
	/// Whether a finger rests on Master, and how often it has been turned, touched or let go: for how long its value stays up.
	bool masterTouched() const { return masterTouched_; }
	uint32_t masterMoves() const { return masterMoves_; }
	/// Whether Delete is held on the Device page, and what the lower keys do (as the Mix page's): for the page's notice.
	bool deleteHeld() const { return deleteHeld_; }
	bool muting() const { return muteHeld_ || muteLatched_; }
	bool soloing() const { return soloHeld_; }
	/// Mute or Solo held (or Mute latched), on any page or view: the keys below the display are the tracks' then
	/// (docs/ux/push-everyday.md section 3).
	SwitchHold switchHold() const;
	/// Mute or Solo let go this soon, with no key below the display pressed meanwhile, is a tap: it switches the selected
	/// track.
	static constexpr double kTapSeconds = 0.4;

	/// Whether the display shows the Mix page (mapping::kMixCC), not the OLED: Mix turns it on and off, any other view
	/// button off.
	bool mixShown() const { return mixShown_; }
	/// Which keys below the display are bright, from the left, as their buttons are lit (ledValue()): for their names
	/// round the OLED, where they are the Deluge's.
	std::array<bool, 8> lowerKeysLit() const;
	/// Whether Setup (mapping::kSetupCC) is held: for its LED, which the runner sends with the WAV take's
	/// (take::Take::setupLed()), not the core.
	bool setupHeld() const { return setupHeld_; }
	/// Whether the HDMI screen shows its help page (hdmi_help.h): Shift + Setup, tapped, shows and closes it, and leaves
	/// everything else as it is. Closed when the Push is gone, as nothing else could close it.
	bool helpShown() const { return helpShown_; }
	/// Whether the firmware is in Note view, as note repeat's repeater last saw it (none: never).
	bool inNoteView() const;
	/// The main-grid column shown in the Push 2's leftmost pad column: 0 or 8.
	int windowLeft() const { return windowLeft_; }

	/// Which ways the firmware says the view can scroll (scroll_command.h): the Page buttons' LEDs, dim where a bar
	/// that way is there, and the arrows', dim where there is more grid that way, the next screen included. Sends what
	/// changed. Where the arrows move the window past the Deluge's screen comes from this too. Call it only with what the
	/// firmware said after the scrolls asked for (no scroll waiting: PicFrontPanel::scrollWaiting()): after asking for a
	/// screen, the core takes none to be there past it until told.
	Output scrollable(scroll_command::Possible possible);

	/// Screens asked for that the firmware didn't scroll (scroll_command::screensRefused), earlier and later, since the
	/// last call: the window had moved on to the next screen's half at once, and moves back, as if the arrow had
	/// stopped at the edge.
	Output screensRefused(uint32_t earlier, uint32_t later, front_panel::FrontPanel& panel);

	/// The time now, in seconds on any steady clock, called often (each pump): an arrow held moves the window on by
	/// itself, kArrowRepeatDelay after its press and then every kArrowRepeatEvery, until it is released. And the touch strip
	/// follows the firmware's view: a bend held as Note view is left is centered. And kNothingHeldAfter after the last pad or
	/// button held was let go, the firmware is told once that none is (FrontPanel::nothingHeld()): should a release have
	/// been lost, nothing stays held. Not at once: the next hit would wait behind it.
	Output tick(double now, front_panel::FrontPanel& panel);

	/// The time, for what fromPush() takes as it comes: before each batch of messages.
	void at(double now) { now_ = now; }
	/// Whether the engine asks before loading a song over work that isn't saved (load_question_state.h), as often as it
	/// says: first is the choice a press of Master makes as it opens (0 SAVE, THEN LOAD, 1 LOAD ANYWAY, 2 CANCEL), and
	/// again once a save has failed. While it asks, the Push is the question's (docs/ux/push-everyday.md section 5): the
	/// keys below the display in pairs, Master and Undo answer (command_path::AnswerLoad), and nothing else is played on
	/// the Deluge. Master's turns count once the finger has lifted or rested for kMasterRest, its press and Browse's after
	/// kMasterPressAfter.
	Output loadQuestion(bool asks, int first, bool failed);
	/// The choice Master would press now, as first; for the display.
	int loadChoice() const { return loadChosen_; }
	static constexpr double kMasterRest = 0.3;
	/// Push 2 steps of Master from one choice to the next: about a twenty-fifth of a turn, as the Deluge's own knobs' detents.
	static constexpr int kMasterStepsAChoice = 8;
	static constexpr double kMasterPressAfter = 0.4;
	/// An answer sent that changed nothing for this long can be given again.
	static constexpr double kAnswerWait = 2.0;
	static constexpr double kArrowRepeatDelay = 0.4;
	static constexpr double kArrowRepeatEvery = 0.15;
	static constexpr double kNothingHeldAfter = 0.25;

	/// The export page (push_export_page.h; docs/ux/push-export-page.md). It opens over any page: by New held and Record
	/// pressed, or by upper button 8 on the song's page. While it is open its keys, Master, Undo and encoder 1 are its own, the
	/// view buttons close it and do what they do, and nothing else is played; while an export works, only CANCEL is. What it
	/// asks of the engine goes as command_path::ExportPage.
	/// can: there is an exporter, so the ways in are there. song, job: as the engine says them (export_command.h).
	/// opened: the engine has the page as open, and so has reckoned the choices. refused: its count of starts that yielded no export.
	Output exportSeen(bool can, bool opened, export_page::Song const& song, export_job::State const& job, uint32_t refused,
	                  front_panel::FrontPanel& panel);
	export_page::ExportPage const& exportPage() const { return export_; }
	/// Upper button 8 opens the export page: the song is shown, and there is an exporter.
	bool exportKey() const { return exportCan_ && songShown(); }
	/// New's release reaches the Deluge no sooner than this after its press, once Record was pressed with it: sooner, the
	/// firmware takes it for a tap and opens its save screen.
	static constexpr double kNewReleaseAfter = 0.6;
	static constexpr int kExportStepsAChoice = 8; ///< Of Master and of encoder 1, as the load question's

	/// What changed on the front panel (its mirror now as shown).
	Output fromPanel(front_panel::Changes const& changes, front_panel::Mirror const& shown);

private:
	/// fromPush() but for the button LEDs, which it sends after.
	Output played(MidiMessage message, front_panel::FrontPanel& panel);
	/// A message while the load question is asked, or the release of one it took. Whether it was the question's.
	bool questionTook(MidiMessage message, front_panel::FrontPanel& panel);
	/// The export page's: whether this message was its own, or opened it.
	bool exportTook(MidiMessage message, front_panel::FrontPanel& panel);
	void openExport(front_panel::FrontPanel& panel);
	/// What the page asks of the engine, sent.
	void sendExport(front_panel::FrontPanel& panel);
	std::unique_ptr<NoteRepeatPage> noteRepeat_;
	/// What the touch strip asks for on the panel: rows, as the Y encoder's detents, and a bend, as a command.
	static void play(TouchStrip::Effect const& effect, front_panel::FrontPanel& panel);
	/// The touch strip's sysex into out, or held while a palette reply is awaited.
	void show(TouchStrip::Effect const& effect, Output& out);
	/// The touch strip told of a change of view, if the firmware's changed since it was last told.
	void followView(Output& out, front_panel::FrontPanel& panel);
	/// The touch strip's sysex held while a palette reply is awaited, sent: the latest of each command, in order.
	void sendStripHeld(Output& out);
	/// The Push 2 pad color for main-grid pad (x, y), which must be in the window.
	MidiMessage padColorMessage(front_panel::Mirror const& shown, int x, int y) const;
	/// The Push 2 button color message for sidebar pad (x, y): x 16 (mute) on the upper row, x 17 (audition) on the
	/// scene buttons.
	MidiMessage sidebarColorMessage(front_panel::Mirror const& shown, int x, int y) const;
	/// Whether a clip view is up: the firmware says where the view is among its rows (place_). Its black audition
	/// squares show dim (mapping::sceneValue()).
	bool clipView() const { return place_.has_value(); }
	/// Every pad and every button with an LED black.
	static void blank(Output& out);
	/// The value a button LED the core owns shows now (docs/ux/push-button-leds.md): bright where on, held or active,
	/// dim where it does something, off where it does nothing. The core owns the buttons that stand for the Deluge's
	/// (Repeat is note repeat's in Note view), Mix, the arrows and Page; not Setup (the runner's, with the WAV take) nor
	/// the sidebar (the Deluge's colors, and note repeat's rates).
	uint8_t ledValue(uint8_t cc) const;
	/// The one place the core's button LEDs are sent: each one it owns (ledValue()) whose value is not what was last
	/// sent.
	void showLeds(Output& out);
	/// One of them, if its value changed.
	void showLed(uint8_t cc, Output& out);
	/// The Mix page shown or not. The track encoders' steps short of a detent are dropped either way, so none left from
	/// one meaning fires in the other.
	void showMix(bool shown);
	/// The Mix page's keys above and below the display. Whether it was one's press or release, with nothing more to do.
	bool mixKey(uint8_t cc, bool on, front_panel::FrontPanel& panel);
	/// What the lower keys do to their tracks: mute or solo them while that button is held (or Mute latched), else, with
	/// none, select them.
	std::optional<command_path::SwitchTrack::What> switching() const;
	/// Mute or Solo pressed or let go.
	void switchKey(uint8_t cc, bool on, bool shift, front_panel::FrontPanel& panel);
	/// Whether the keys below the display are the tracks': on a page, and wherever Mute or Solo is held.
	bool lowerKeysTracks() const { return keysShown() || switching(); }
	/// What a key of the Mix page shows: on, can be pressed, or dark.
	uint8_t mixKeyValue(uint8_t cc) const;
	bool songByItself() const { return !songClipView_ && deviceEngine_ == 0; }
	/// All the upper keys, if a page is up and any has another value than before.
	void showUpperKeysIfNew(std::array<uint8_t, 8> const& before, Output& out) const;
	/// The upper keys' values on a page; off it all dark, whatever the Deluge's mute column shows there.
	std::array<uint8_t, 8> upperKeyValues() const;
	/// A key below the display pressed while it is a drum's.
	void drumKey(int key, front_panel::FrontPanel& panel);
	/// The first of the eight drums the selected one is among.
	int eightOfSelected() const { return drumSelected_ >= 0 && drumSelected_ < drumsHere() ? drumSelected_ / 8 * 8 : 0; }
	/// How many drums the page that is up has keys for.
	int drumsHere() const { return hazeShown() ? drumsListed_ : drumCount_; }
	/// The upper keys, as the Mix page has them or, off it, the Deluge's mute column.
	void showUpperKeys(Output& out, front_panel::Mirror const& shown) const;
	/// Whether a pad or a button pressed from the Push 2 is still held for the firmware, note repeat's pads and AFFECT
	/// ENTIRE by Shift + Device too. What only a page here holds (Device, Delete, touched encoders) doesn't count.
	bool anythingHeld() const;
	/// The window 8 columns right or left, past the Deluge's screen a screen that way if the firmware can scroll it.
	void moveWindow(bool right, Output& out, front_panel::FrontPanel& panel);
	/// The pads in the window, as the mirror has them.
	void paintWindow(Output& out, front_panel::FrontPanel& panel) const;

	/// The Device page shown or not, as showMix().
	void showDevice(bool shown);
	/// Whether the keys round the display are a page's: the Mix page's or the Device page's.
	bool keysShown() const { return mixShown_ || deviceShown_; }
	/// Device, with the page enabled. True if the press or release was the host's.
	bool deviceButton(bool on, front_panel::FrontPanel& panel);
	/// Convert pressed or let go: a freeze begun or ended, or with Shift HAZE's page.
	void convert(bool on, front_panel::FrontPanel& panel);
	/// Whether letting go of Convert now would be a tap's end.
	bool freezeTap() const { return freezeTap_ && now_ - frozeAt_ < kTapSeconds; }
	/// Asks for a freeze, or for its end, and takes it as done where it can be.
	void freeze(bool on, front_panel::FrontPanel& panel);
	/// HAZE's page shown, what was there before noted; and left for what was noted, or the OLED.
	void openHaze(bool byKey);
	void goBack();
	/// HAZE's page gone with nothing to go back to any more.
	void leaveHaze();
	/// Whether Delete has anything to put back on HAZE's page as it is now.
	bool hazeResettable() const;
	/// The drum's share encoder i turns (its place in engine_status::Haze::shares), or -1.
	int shareAt(int encoder) const;
	/// Delete or Duplicate pressed or let go.
	void clipButton(uint8_t cc, bool on, front_panel::FrontPanel& panel);
	/// A Push pad pressed or let go: true if Delete or Duplicate held took the press, for the clip in its row.
	bool clipPad(int pad, bool on, front_panel::FrontPanel& panel);
	/// Quantize pressed or let go.
	void quantize(bool on, front_panel::FrontPanel& panel);
	/// A track encoder touched or let go.
	void touch(int encoder, bool on, front_panel::FrontPanel& panel);

	static constexpr int kPushPads = 64;
	bool devicePage_ = mapping::kDevicePage;
	bool deviceShown_ = false;
	int deviceTrack_ = -1;      ///< The current track, as the engine last said
	uint8_t deviceEngine_ = 0;  ///< Its hosted engine, or 0
	uint8_t deviceResettable_ = 0; ///< By page, as device() has it
	uint8_t devicePages_ = 0;      ///< The engine's pages of settings
	uint8_t devicePageWanted_ = 0; ///< The page chosen; devicePage() is the one shown
	uint32_t deviceSound_ = 0;
	bool deviceMap_ = false; ///< Its first control is a map
	bool mapOpen_ = false;
	double mapTurnedAt_ = 0; ///< The map's last step
	bool songThere_ = false; ///< As song() has it
	bool songClipView_ = false;
	bool songSet_ = false;
	bool songAsked_ = false; ///< The song was asked for with its key: it stays until that, a track's key or Device
	int songPage_ = 0;       ///< The page chosen; songPage() is the one shown
	int songPageLast_ = 0;   ///< The one last chosen, which HAZE's page goes to
	engine_status::Haze haze_{}; ///< As haze() has it
	bool hazePage_ = false;  ///< With deviceShown_: hazeShown(), but for a song
	bool hazeDrums_ = false;
	bool hazeByKey_ = false;
	/// What was up when HAZE's page opened, for going back.
	struct Before {
		bool mix = false, device = false; ///< Neither: the OLED's view
		command_path::Param param = command_path::Param::volume; ///< The Mix page's
		uint8_t page = 0; ///< The Device page's, and the rest its too
		bool songAsked = false;
		int songPage = 0;
		int track = -1;
		int firstDrum = 0;
	};
	std::optional<Before> before_;
	/// What the hold of Convert is: its press froze HAZE, or did anything else.
	enum class Convert : uint8_t { up, froze, other } convert_ = Convert::up;
	double frozeAt_ = 0;     ///< That press
	bool freezeTap_ = false; ///< Let go soon it is a tap
	bool frozen_ = false;
	double freezeAskedAt_ = -1; ///< When it was last asked for or ended here; -1: the engine has said so since
	bool freezeStays_ = false;  ///< Frozen without the hand, at the last tick()
	double blinkSince_ = 0;
	int drumCount_ = 0;     ///< As drums() has it
	int drumsListed_ = 0;
	int drumSelected_ = -1;
	int drumTrack_ = -1;    ///< The track those are of
	int firstDrum_ = 0;     ///< The drum on the first lower key
	uint8_t drumKeysHeld_ = 0; ///< Lower keys, by bit, whose press was a drum's: their release is too, whatever they are by then
	uint32_t deviceSaid_ = 0;
	bool deviceSaysAtTurn_ = false; ///< The page or the sound has changed since the last turn
	bool masterTouched_ = false;
	uint32_t masterGrip_ = 0; ///< Counts its touches (command_path::TurnMaster::grip)
	uint32_t masterMoves_ = 0;
	uint8_t touched_ = 0;       ///< Track encoders touched, by bit
	uint8_t resetByTouch_ = 0;  ///< Those whose touch put a control back: their turns do nothing until let go
	bool deleteHeld_ = false;
	bool duplicateHeld_ = false;
	bool clipButtonUsed_ = true; ///< Whether a pad has been pressed since Delete or Duplicate was
	uint32_t duplicateHold_ = 0; ///< Counts Duplicate's presses (command_path::DuplicateClip)
	std::array<bool, kPushPads> padEaten_{}; ///< Pads whose press was Delete's or Duplicate's: their release is too
	bool quantizeHeld_ = false;
	bool quantizeUsed_ = false; ///< Whether Tempo has been turned, or Shift was on, since Quantize was pressed
	bool deviceHeld_ = false;   ///< Device's press was the host's: its release is too
	bool affectHeld_ = false;   ///< Shift + Device pressed the Deluge's AFFECT ENTIRE: Device's release lets it go
	bool shiftLifted_ = false;  ///< Shift is held on the Push but let go on the Deluge, for AFFECT ENTIRE
	/// Browse left the Device page: it waits for the browser to open (for kBrowserWait of the engine's states at most),
	/// then for it to close, and comes back.
	enum class Back : uint8_t { no, asked, open } deviceBack_ = Back::no;
	int browserWait_ = 0;
	static constexpr int kBrowserWait = 20; ///< About two seconds of the engine's states
	bool mixShown_ = false;  ///< Whether the display shows the Mix page
	command_path::Param mixParam_ = command_path::Param::volume; ///< What its encoders turn
	TrackKeys tracks_{};
	int columns_ = command_path::SwitchTrack::kNotSaid;
	bool gridSaid_ = false;
	int gridScroll_ = 0;
	std::array<uint8_t, engine_status::kMaxTracks> grid_{};
	/// What the player sees of a strip of the Mix page now (command_path::Seen), as far as the engine said it.
	command_path::Seen seenIn(int strip) const {
		command_path::Seen seen{.columns = columns_};
		int const column = std::max(0, gridScroll_ + windowLeft_) + strip;
		if (gridSaid_ && column >= 0 && column < std::min(columns_, int(grid_.size()))
		    && grid_[size_t(column)] != engine_status::kNotListed) {
			seen.track = grid_[size_t(column)];
		}
		return seen;
	}
	bool selectable_ = false;
	bool muteHeld_ = false;
	bool muteLatched_ = false; ///< Shift and Mute: as if held, until Mute is pressed again, the page changes or another song plays
	uint32_t latchSong_ = 0;   ///< The song it was latched on
	bool soloHeld_ = false;
	/// What letting go of Mute or Solo now does to the selected track, if it is still a tap
	std::optional<command_path::SwitchTrack::What> tap_;
	uint32_t tapSong_ = 0; ///< The song it was pressed on: on another's track it does nothing
	double tapSince_ = -1; ///< When tick() first saw it held; -1: not yet
	TrackKey selected_{};
	std::vector<uint8_t> mixKeysHeld_; ///< Its keys (CC) held: their releases are the page's, even once it has gone
	// Setup's combos (docs/ux/master-record.md section 2, share_sync_request.h): Setup held; Setup used (in a combo, or
	// with Record held), so its release does nothing; Record pressed in the WAV take's combo, so its release is
	// swallowed; Record held and forwarded to the Deluge; Browse pressed in the share sync's combo, so its release is the
	// host's too; Browse held and forwarded to the Deluge (its LOAD).
	bool setupHeld_ = false;
	bool setupUsed_ = false;
	bool setupShift_ = false; ///< Shift was held as Setup was pressed
	bool helpShown_ = false;
	bool recordOwned_ = false;
	bool recordForwarded_ = false;
	bool browseEaten_ = false;
	bool browseForwarded_ = false;
	int windowLeft_ = 0; ///< The main-grid column shown in the Push 2's leftmost pad column
	uint8_t heldArrow_ = 0; ///< The arrow (CC) held, or 0
	double repeatAt_ = -1;  ///< When the held arrow moves on next; -1 until tick() first sees it held
	scroll_command::Possible possible_; ///< Which ways the firmware last said the view can scroll
	TouchStrip strip_;
	std::optional<touch_strip_command::RowPlace> place_; ///< Where the firmware last said the view is
	/// The touch strip's sysex that came while a palette reply was awaited (Push 2 doc, General Command Format: replies
	/// may be dropped otherwise), the latest of each command, in the order first held
	std::vector<std::vector<uint8_t>> stripHeld_;
	/// The value last sent to each button LED the core owns (showLeds()), by CC. Made as start() would leave them with
	/// nothing shown yet, so a core not yet started sends only what changes from that.
	uint8_t ledSent_[128]{};
	/// Whether the Deluge's LED a Push 2 button stands for is lit, by CC, as the mirror last showed it.
	bool delugeLit_[128]{};
	/// The audition column's Deluge colors as palette indexes, by y, as the mirror last showed them: which scene buttons
	/// change when the clip view comes or goes.
	uint8_t sceneColor_[8]{};
	front_panel::Pad pressedPad_[kPushPads]; ///< The Deluge pad each held Push 2 pad (note - 36) pressed, or x -1
	std::vector<front_panel::Button> heldButtons_; ///< Deluge buttons pressed from the Push 2 and not yet released
	std::vector<front_panel::Pad> heldSidebar_;    ///< Sidebar pads pressed from the Push 2 and not yet released
	bool heldSinceTold_ = false; ///< Whether anything was held since the firmware was last told that nothing is
	double nothingHeldSince_ = -1; ///< When tick() first saw nothing held after that; -1: not yet

	double now_ = 0; ///< at()'s and tick()'s
	bool loadAsks_ = false;   ///< The load question is asked
	int loadFirst_ = 0;       ///< loadQuestion()'s
	bool loadFailed_ = false; ///< loadQuestion()'s
	int loadChosen_ = 0;
	double loadAskedAt_ = 0;    ///< When it opened, or a save failed
	bool masterFree_ = false;   ///< Master's turns count: the finger has lifted or rested since it opened
	double masterTurnedAt_ = 0; ///< The last turn that didn't count, or when it opened
	int masterSteps_ = 0;       ///< Turned, less than a detent
	double loadAnsweredAt_ = -1; ///< When an answer was sent; -1: none waits
	/// Buttons (CCs) and pads (notes, with bit 7) whose press the question took: their release is its too
	std::vector<uint8_t> loadTook_;
	export_page::ExportPage export_;
	bool exportCan_ = false;       ///< exportSeen()'s
	bool exportRecording_ = false; ///< The song records: Record works on the page
	uint32_t exportRefused_ = 0;
	std::array<uint8_t, 8> exportLights_{}; ///< Its lower buttons' lights as last shown
	bool exportWasOpen_ = false;
	/// The way in was pressed, and the engine was told: the page opens once the engine says so, with the song's choices, which it
	/// reckons only for an open page. The page takes its first choice as it opens.
	bool exportOpening_ = false;
	int exportSteps_[2]{};         ///< Of Master and encoder 1, less than a choice
	std::vector<uint8_t> exportTook_; ///< What was pressed for it: its releases are its own, open or not
	bool newHeld_ = false;         ///< New, the Deluge's SAVE, is held there
	double newPressedAt_ = 0;
	bool newWaits_ = false;        ///< Record was pressed with it: its release waits
	double newReleaseAt_ = -1;     ///< When the release held back goes to the Deluge; -1: none is
	int encoderSteps_[front_panel::kEncoders]{}; ///< Steps of each Deluge encoder not yet a detent, by DelugeEncoder
	PushPalette palette_;
};

} // namespace surface
