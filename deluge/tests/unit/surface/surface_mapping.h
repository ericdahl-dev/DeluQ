// Which Push 2 control is which Deluge control: every choice the surface adapter makes, in one place.
#pragma once

#include "front_panel.h"
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace surface {
using DelugeEncoder = front_panel::Encoder; ///< As surface_core.h has it
}

namespace surface::mapping {

/// Push 2 pads: notes 36 (bottom left) to 99 (top right), rows of 8 upward.
constexpr uint8_t kFirstPadNote = 36;
constexpr int kPadColumns = 8;

/// Every Push 2 button with an LED, by CC: the 65 buttons of the Push 2 doc's Push2-map.json ("Buttons"), in its
/// order. The surface sends each one black at start and at exit, so nothing another run or Ableton lit stays lit.
constexpr std::array<uint8_t, 65> kButtonsWithLeds = {
    3,  9,  118, 119, 60,  61,  29,  35,  117, 116, 88,  87,  90,  89,  86, 85, 102, 103, 104, 105, 106, 107,
    108, 109, 20, 21, 22, 23, 24, 25, 26, 27, 43, 42, 41, 40, 39, 38, 37, 36, 30, 59, 52, 53, 110, 112,
    111, 113, 28, 46, 47, 44, 45, 56, 57, 58, 31, 50, 51, 55, 54, 62, 63, 49, 48};

/// Mix (Dex hkilmnqg): shows the host's Mix page on the display in place of the OLED, and back (latched, push2-ux-spec
/// section 3). Not the Deluge's: it presses nothing there.
constexpr uint8_t kMixCC = 112;
/// Device (docs/ux/push-device-page.md section 6): shows the host's Device page, the eight live controls of the current
/// track's hosted engine, and back. With Shift it is the Deluge's AFFECT ENTIRE, as it was alone before the page.
constexpr uint8_t kDeviceCC = 110;
/// Whether Device opens that page. Off, Device alone is AFFECT ENTIRE, as it was before the page, and nothing below
/// changes what the Push does (surface::Core::enableDevicePage(), for the tests of that).
constexpr bool kDevicePage = true;
/// The view buttons that leave the Device page: Automate, Browse, Setup (Device itself and Mix do too). Session, Clip and
/// Note change what the pads show and leave it open.
constexpr std::array<uint8_t, 3> kLeavesDevice = {89, 111, 30};
/// Delete: held on the Device page, an encoder touched puts its control back (command_path::ResetHosted). 16 where
/// something can be put back, 127 held.
constexpr uint8_t kDeleteCC = 118;
/// The track encoders' touch, 1 to 8: notes 0 to 7, on with velocity 127 and with 0 (Push 2 doc, Encoders).
constexpr uint8_t kFirstTrackTouchNote = 0;
/// The Master encoder (Push 2 doc, MIDI Implementation Chart), and its touch: the song's volume, or the Deluge's SELECT, as
/// the engine finds when it is turned (command_path::TurnMaster).
constexpr uint8_t kMasterCC = 79;
constexpr uint8_t kMasterTouchNote = 8;
/// The track encoders above the display, 1 to 8: CC 71 to 78 (Push 2 doc, MIDI Implementation Chart).
constexpr uint8_t kFirstTrackEncoderCC = 71;
constexpr int kTrackEncoders = 8;
/// The keys above and below the display on the Mix page (push2-ux-spec 4.4 and 5.2). Above, what the encoders turn: key 1
/// (CC 102) the volumes, key 2 the pans, key 3 the sends to HAZE, the rest nothing yet. Below (CC 20 to 27), key n selects the track over it. Off
/// the page they are the Deluge's again (the mute column, and kButtons).
constexpr uint8_t kMixVolumeCC = 102;
constexpr uint8_t kMixPanCC = 103;
constexpr uint8_t kFirstLowerRowCC = 20;
/// Upper key 8 on the Device page, while the lower keys are a kit's drums: the next eight of them. On HAZE's page the kit's
/// drums' shares, and the next eight.
constexpr uint8_t kMoreDrumsCC = 109;
/// Upper key 7 on the Device page: from the sound to the song and back (docs/ux/push-song-compressor.md section 2). While
/// HAZE is frozen it says FROZEN, there and on the Mix page, and opens HAZE's page.
constexpr uint8_t kSongCC = 108;
/// Convert (docs/ux/push-haze.md section 5): FREEZE, the song's HAZE held: a tap until the next, a hold until it is let go.
/// With Shift it opens HAZE's page. Not the Deluge's: it presses nothing there.
constexpr uint8_t kConvertCC = 35;
/// Upper key 3 on the Mix page, what the encoders turn: the tracks' sends to HAZE; and on the song's page, HAZE's page.
constexpr uint8_t kHazeCC = 104;
/// Held, the keys below the display mute or solo their tracks; tapped, the selected one (docs/ux/push-everyday.md section 3). RGB buttons, as Ableton's
/// Push2-map.json has them.
constexpr uint8_t kMuteCC = 60;
constexpr uint8_t kSoloCC = 61;
/// On: Mute amber, a cube entry (255, 120, 0), so white until the palette is DeluQ's; Solo stock blue. As the page's words.
constexpr uint8_t kMuteOn = 56;
constexpr uint8_t kSoloOn = 125;
constexpr bool isUpperKey(uint8_t cc) {
	return cc >= 102 && cc < 110;
}
constexpr bool isLowerKey(uint8_t cc) {
	return cc >= kFirstLowerRowCC && cc < kFirstLowerRowCC + 8;
}
/// A key that is on, or the one chosen, and one that can be pressed (push2-ux-spec 5.1): stock white and light gray.
constexpr uint8_t kKeyOn = 122;
constexpr uint8_t kKeyDim = 123;

/// The view buttons (push2-ux-spec section 3) besides Mix: any of them leaves the Mix page, and still goes to the
/// Deluge as it always does. Session, Clip, Note, Automate, Device, Browse, Setup.
constexpr std::array<uint8_t, 7> kViewButtons = {51, 113, 50, 89, 110, 111, 30};

/// Setup's combos: Setup held, then Record, is the WAV take's (docs/ux/master-record.md section 2); Setup held, then
/// Browse, syncs the share folder (share_sync_request.h); Setup tapped alone shows both combos' hint. Setup isn't a
/// Deluge button; Record is the Deluge's RECORD and Browse its LOAD, except in a combo.
constexpr uint8_t kSetupCC = 30;
constexpr uint8_t kRecordCC = 86;
constexpr uint8_t kShiftCC = 49; ///< The Deluge's SHIFT too
constexpr uint8_t kBrowseCC = 111;
/// The load question's (docs/ux/push-everyday.md section 5): Master's button, and Undo.
constexpr uint8_t kMasterButtonCC = 28;
/// The export page's (docs/ux/push-export-page.md): New held and Record pressed open it; Play closes it at its end. New is the
/// Deluge's SAVE and Play its PLAY otherwise.
constexpr uint8_t kNewCC = 87;
constexpr uint8_t kPlayCC = 85;
constexpr uint8_t kUndoCC = 119;
/// Quantize is the host's: held, the tempo encoder quantizes (command_path::Quantize). With Shift, a press of the tempo
/// encoder, which clears the tempo's automation. The Deluge's SYNC SCALING, which it once was, has no button: its place is a
/// key of the clip view's (docs/push2-ux-spec.md 5.4).
constexpr uint8_t kQuantizeCC = 116;
constexpr uint8_t kDuplicateCC = 88; ///< The host's: command_path::DuplicateClip
constexpr uint8_t kSessionCC = 51;   ///< The Deluge's SONG, lit in song view
constexpr uint8_t kTempoCC = 14;
constexpr uint8_t kMetronomeCC = 9; ///< The Deluge's TEMPO_ENC

/// The arrow buttons that move the window across the main grid's 16 columns, and past them a screen at a time.
/// Their LEDs are the window indicator: a dim arrow shows which way there is more grid.
constexpr uint8_t kWindowLeftCC = 44;  ///< Push 2 arrow left
constexpr uint8_t kWindowRightCC = 45; ///< Push 2 arrow right
/// The page buttons: a press is a bar later or earlier at any zoom (the scroll command, ../firmware/scroll_command.h).
constexpr uint8_t kPageLeftCC = 62;  ///< Earlier
constexpr uint8_t kPageRightCC = 63; ///< Later
/// The sidebar. Scene buttons, CC 36 (scene 8, bottom) to 43 (scene 1, top): the audition column, y = CC - 36.
/// Upper-row buttons (above the display), CC 102 (track 1) to 109 (track 8): the mute column, track n on the row of
/// scene n, so y = 109 - CC.
constexpr uint8_t kFirstSceneCC = 36;
constexpr uint8_t kFirstUpperRowCC = 102;
/// The sidebar's columns: x 16 the mute (clip status) column, x 17 the section / audition column (session_view.cpp).
constexpr int kMuteColumn = 16;
constexpr int kAuditionColumn = 17;
struct SidebarPad {
	int x, y;
};
/// The Push 2 button (CC) that presses and shows sidebar pad (x, y).
uint8_t sidebarCC(SidebarPad pad);
/// The sidebar pad a Push 2 button (by CC) stands for, if any.
std::optional<SidebarPad> sidebarPadFor(uint8_t cc);

/// A Deluge front-panel button (and its LED), by its place in the button matrix (definitions_cxx.hpp,
/// e.g. playButtonCoord).
using DelugeButton = front_panel::Button;
/// The Deluge button a Push 2 button (by CC) stands for, if any.
std::optional<DelugeButton> delugeButtonFor(uint8_t cc);
/// Every Push 2 button (CC) that stands for a Deluge button, in kButtons' order.
std::span<uint8_t const> delugeButtonCCs();
/// The Push 2 button (CC) that stands for a Deluge button, if any.
std::optional<uint8_t> pushButtonFor(DelugeButton button);

/// The Deluge encoder a Push 2 encoder (by CC) turns, if any.
std::optional<DelugeEncoder> delugeEncoderFor(uint8_t cc);
/// How many of that Push 2 encoder's steps make one Deluge detent.
int stepsPerDetent(uint8_t cc);

/// The OLED image's scale on the Push 2 display: 128x48 becomes 384x144, centered in 960x160.
constexpr int kOledScale = 3;

/// A white button LED's palette index: 127 white, 0 black (Push 2 doc, Default Color Palettes).
constexpr uint8_t kLedOn = 127;
/// A white button LED dim: the default white palette's 16, dark gray (Push 2 doc, Default Color Palettes). Entry 16 is
/// one of those reprogrammed with Deluge colors, but only in r, g and b: its white value is kept.
constexpr uint8_t kLedDim = 16;
constexpr uint8_t kLedOff = 0;
/// The value that lights a Push 2 button (by CC) for a lit Deluge LED: on an RGB button (Push 2 doc, MIDI Mapping
/// figure) a stock RGB palette entry, on a white button kLedOn.
uint8_t litValue(uint8_t cc);
/// The value that shows a mapped Push 2 button (by CC) dim: it does something here, but is not on
/// (docs/ux/push-button-leds.md section 2). On a white button kLedDim; on an RGB button an RGB palette entry, never
/// kLedDim, which is dark red there: Play and Record dim in their own hue, cube entries 4 (0, 40, 0) and 16 (40, 0, 0),
/// once DeluQ's colors are in the palette (cubeColors), and stock 123 (light gray) until then; Automate and the lower
/// row stock 123 always.
uint8_t dimValue(uint8_t cc, bool cubeColors);
/// Whether a Push 2 button (by CC) stands for a Deluge button with no LED (indicator_leds.h has none at x 0 or x 4: the
/// gold knobs' and the X, Y, select and tempo encoders' pushes), so it shows bright while held instead.
bool litWhileHeld(uint8_t cc);

/// The Push 2 palette entries reprogrammed with Deluge colors (Push 2 doc, Set LED Color Palette Entry), 1 to 63.
/// They stay clear of the entries the white button LEDs use (0, 127) and those the doc lists as kept (122-127).
constexpr uint8_t kFirstDelugeEntry = 1;
constexpr uint8_t kLastDelugeEntry = 63;

struct Rgb {
	uint8_t r, g, b;
};
/// The Deluge color an entry is set to. The Deluge's pads take any 24-bit color, more than the palette holds, so the
/// colors in use are a fixed cube: 4 levels a channel (0, 40, 120, 255), entry 16 r + 4 g + b by level. The levels are
/// uneven so that dim Deluge colors have an entry. Entry 0 of the cube is black, the palette's own entry 0, so it is
/// left alone.
Rgb delugeEntryColor(uint8_t entry);

/// The Push 2 palette index for a Deluge pad color: the reprogrammed entry nearest it (delugeEntryColor()), each
/// channel to the nearest level (halfway, 20 or 80, to the brighter), so a dim color is not black; 0 for black.
uint8_t paletteIndex(uint8_t r, uint8_t g, uint8_t b);

/// A black audition square's scene button in a clip view: stock 124 (20, 20, 20), dim, since it still auditions its row
/// (docs/ux/push-button-leds.md section 3.3). No Deluge color maps to it.
constexpr uint8_t kSceneDim = 124;
/// The value a scene button (the audition column) shows for the Deluge color's palette index (paletteIndex()): that
/// index, but black is kSceneDim while a clip view is up (the firmware says where it is among its rows) and off
/// otherwise. Every place that sends a scene button the Deluge's color sends this.
constexpr uint8_t sceneValue(uint8_t delugeIndex, bool clipView) {
	return delugeIndex == 0 && clipView ? kSceneDim : delugeIndex;
}

} // namespace surface::mapping
