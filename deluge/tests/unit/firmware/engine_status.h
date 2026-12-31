// What the engine is doing, as another thread reads it (the HDMI dashboard's publisher, on the surface runner's thread)
// without ever touching the song: the song's name, the current clip's output, the tempo, the play position and the
// outputs' names, in the song's order, as output_meters.h numbers them.
//
// A task on the firmware's own scheduler collects it, ten times a second, at the lowest priority. That is the
// firmware's thread, which renders the audio too, so collecting allocates nothing, takes no lock and waits for nobody:
// bounded copies into a fixed-size struct, published under a sequence lock (one writer that never waits, readers that
// retry). No firmware headers: the HDMI kiosk and SurfaceTests use Status too.
#pragma once
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace engine_status {

/// Outputs listed, in the song's order; the rest are only counted. The same as output_meters::kMaxOutputs.
constexpr int32_t kMaxTracks = 64;

enum class Kind : uint8_t { none, synth, kit, midi, cv, audio };
constexpr char const* kindName(Kind kind) {
	constexpr char const* names[] = {"", "SYNTH", "KIT", "MIDI", "CV", "AUDIO"};
	return names[static_cast<uint8_t>(kind)];
}

/// The Deluge's view, under any menu: for the HDMI screen's help page. Note view (the keyboard screen) is other: note
/// repeat knows it (note_repeat::Repeater::inNoteView()).
enum class RootView : uint8_t { other, song, arranger, clip, automation };

struct Track {
	/// As the Deluge names it, cut to fit (the kiosk cuts it to its screen, so this keeps what tells two apart); with
	/// its kind before a name that is only a number ("SYNTH 0"), and its channel for an output with no name of its own
	/// ("MIDI 3").
	char name[31];
	Kind kind;
	/// Output::colour, the hue RGB::fromHue() takes (0 to 191): 0 until one is chosen, which the Session grid does when
	/// it first draws the track.
	int16_t hue;
	/// In Arranger, the output is muted (Output::mutedInArrangementMode). Session has no mute of its own: always false.
	bool muted;
	/// Arranger: Output::soloingInArrangementMode. Session: its active clip's soloingInSessionMode.
	bool soloed;
	/// Session only: its active clip is off (Clip::activeIfNoSolo false), the clip status pad unlit. Arranger: false.
	bool off;
	/// Whether it has a volume: a synth, kit or audio track with an active clip; not MIDI or CV.
	bool hasVolume;
	/// Its volume as the knob position its volume gold knob shows, 0 (the bottom) to 128 (the top): the firmware's -64
	/// to +64 plus 64 (mix_command::knobPosition()), as the Mix page's encoders turn it. 0 with none.
	uint8_t volume;
	/// Its pan, likewise: 0 (left) to 128 (right), 64 the center. There with a volume; 0 without
	uint8_t pan;
};

/// The number the Deluge's popup shows for a pan (Track::pan), -25 (left) to 25, likewise.
inline int32_t panForDisplay(int32_t pan) {
	return static_cast<int32_t>(std::round(static_cast<float>(pan) / 128.0f * 50.0f - 25.0f));
}

/// The number the Deluge's popup shows for a volume (Track::volume), 0 to 50, as View::calculateKnobPosForDisplay()
/// works it out: in floats, the halves rounded away from zero.
inline int32_t volumeForDisplay(int32_t volume) {
	return static_cast<int32_t>(std::round(static_cast<float>(volume) / 128.0f * 50.0f));
}

/// A live control of a hosted engine (deluge/hosted/hosted_engine.h), as the Push's Device page shows it.
struct DeviceControl {
	enum class State : uint8_t {
		unset,     ///< Nobody has set it: it plays the sound's own value, which position and text show
		set,
		automated, ///< It has automation in the track's clip: position and text are where it is now
	};
	int32_t value;       ///< Where it is, as a param value over the whole 32-bit range: what a bar is drawn from
	int32_t presetValue; ///< Where the sound itself has it, likewise
	char name[9];  ///< The engine's, at most 8 characters; empty for a control the engine doesn't use
	char text[16]; ///< Its value with the unit ("1.20 kHz"), cut to fit; what the engine says of an idle one ("GATE")
	uint8_t position; ///< 0 (the bottom) to 128 (the top), as Track::volume
	uint8_t preset;   ///< Where the sound itself has it, likewise: the position of one that is unset
	bool idle;        ///< It does nothing with the sound loaded: its encoder turns nothing
	/// Automated, and turned by hand with Record off: it plays the hand's value until the automation takes it back
	/// (AutoParam::getOverridingTime(), which engine patch 0048 lets the firmware read)
	bool overridden;
	bool bipolar;     ///< It has a center, at 64
	uint8_t choices;  ///< 0: continuous; else how many settings it has
	State state;
	/// Idle: why, as the engine says it in at most 9 characters ("MIX NOISE"); empty for an engine that says it in
	/// text instead
	char why[12];
};
static_assert(sizeof(DeviceControl) == 52, "no padding");
/// What one of the Deluge's gold knobs turns, as the Deluge shows it: for a track with no hosted engine.
struct GoldKnob {
	int16_t number;   ///< What its popup shows (View::calculateKnobPosForDisplay()): 0 to 50, or -25 to 25
	char name[27];    ///< As its popup names it, "LPF frequency"; empty: it turns nothing
	uint8_t position; ///< The knob's, 0 to 128
	bool bipolar;     ///< isParamBipolar()
	bool pan;         ///< isParamPan()
};
static_assert(sizeof(GoldKnob) == 32, "no padding");
/// The hosted engine the Device page's encoders turn: the current clip's track's, if that is a synth with one, or that of
/// a kit's selected drum with Affect Entire off. With none, what the Deluge's two gold knobs turn now, which follows the
/// Deluge's view (view.activeModControllableModelStack), not the track. What the Device page shows, and what its
/// encoders' commands name (command_path::TurnHosted).
struct Device {
	static constexpr int kControls = 8;
	static constexpr int kSettingPages = 3; ///< hosted::Engine::kSettingPages
	/// Whose params the gold knobs turn.
	enum class Whose : uint8_t {
		none,  ///< Nobody's: a CV track, or nothing to turn
		track, ///< A synth's or audio track's
		kit,   ///< A kit's
		drum,  ///< A kit's selected drum's (none selected: no knob is named)
		midi,  ///< A MIDI track's CCs
		song,  ///< The song's, in song view and the Arranger
		songOff, ///< Nobody's there: the song's Affect Entire is off
	};
	uint8_t engine;      ///< 0: none. Else which (hosted::Kind), for TurnHosted
	char engineName[11]; ///< "FM1-8P"
	char soundName[20];  ///< The sound loaded, cut to fit; for a kit's drum, the drum's name
	/// A step is held in the track's clip (the view's modLength): the controls' positions, texts and states are that
	/// step's, which a turn then writes
	bool heldStep;
	bool kit;          ///< The current clip's track is a kit: with an engine above, that is its selected drum's
	bool affectEntire; ///< That kit's clip has Affect Entire on: the gold knobs turn the kit, not the drum
	Whose whose;       ///< With no engine
	/// How many pages of settings the engine has beside its controls (hosted::Engine::settingPages()): 0 for most
	uint8_t settingPages;
	/// How many clips the track has, the current one counted: with more than one, a control's turn is this clip's
	/// alone and a setting's is every clip's
	uint8_t clips;
	/// Record is on, playing or not (the Deluge's RECORD lit): a control's turn would be recorded, a setting's never
	bool recordOn;
	/// The first control is a map of the synth's models (hosted::Engine::places()): how many places it has, 0 for a synth
	/// without one, and the place that plays. What stands at a place, by name, group and line, the engine says
	/// (hosted::Slot::placeInfo()). Such a control's value and position are its place, from the first to the last
	uint8_t places;
	uint8_t place;
	/// Where it was when the encoder was touched, once this touch has chosen another; else the same as place
	uint8_t placeBefore;
	/// And that let go of controls that were set by hand, which undo brings back
	bool letGo;
	char pageNames[kSettingPages][7]; ///< "SHAPE", "TRIM": at most 5 characters
	DeviceControl controls[kControls];
	/// The settings, page by page, as the controls are but for this: never automated, and never a held step's.
	/// unset is the sound as it was loaded, whose value preset and presetValue are; set is one changed since. Empty
	/// name: the page leaves that place empty
	DeviceControl settings[kSettingPages][kControls];
	GoldKnob gold[2]; ///< With no engine: the upper knob (the Deluge's mod encoder 1), then the lower
};
static_assert(sizeof(Device)
                  == 64 + (1 + Device::kSettingPages) * Device::kControls * sizeof(DeviceControl) + 2 * sizeof(GoldKnob),
              "no padding");

/// What the Push 2's Master knob does now (docs/ux/push-everyday.md section 2; master_command_engine.h), without Shift and
/// with it.
struct Master {
	enum class Does : uint8_t {
		nothing, ///< Songs are being swapped
		volume,  ///< The song's volume
		menu,    ///< The Deluge's SELECT, in a menu, a browser or a question
		held,    ///< The Deluge's SELECT, for the pad or button that is held
	} does;
	/// With Shift, where it is the volume without.
	enum class Shift : uint8_t {
		nothing, ///< Why: below
		section, ///< Launches the next section once the loop ends: section
		stop,    ///< Stops every clip once the loop ends, there being no section after this one: section
		loops,   ///< How many loops until what is armed: loops, and section or thenStops
		preset,
		channel, ///< A MIDI or CV track's
		mode,    ///< An audio track's
		parameter, ///< The automation view's
	} shift;
	enum class Why : uint8_t { none, notPlaying, noOneSection, padsHeld } why;
	uint8_t section; ///< From 1, as the Deluge orders them; 0 for none
	uint16_t loops;
	bool thenStops;
	bool shiftHeld; ///< As the firmware has it: held, or latched by a tap where that is on
	uint8_t volume; ///< The song's, as Track::volume
	/// In a menu: what pressing the knob does.
	enum class Press : uint8_t { none, load, open, choose, save } press;
	uint8_t spare[2];
};
static_assert(sizeof(Master) == 12, "no padding");

/// The drums of the current clip's kit, for the Device page's keys: its rows from the bottom up that have a drum, as the
/// pads have them. None for a track that is no kit. With Affect Entire on the Device page is the kit's own, and has no keys
/// for them (count), but HAZE's page has.
struct KitDrums {
	static constexpr int kMost = 64; ///< Listed; a row further up has no key
	uint8_t count;  ///< On the Device page's keys: all listed, or none with Affect Entire on
	uint8_t listed; ///< In names
	int8_t selected; ///< Which of them the kit's selected drum is, or -1: none, or not listed
	/// Cut to fit, a number at the end kept: the keys cut it to 9 characters
	char names[kMost][15];
};
static_assert(sizeof(KitDrums) == 963, "no padding");

/// The song as the Device page shows it (docs/ux/push-song-compressor.md; song_compressor_engine.h): its compressor, and what
/// the Deluge's two gold knobs turn in song view and the Arranger.
struct SongPage {
	static constexpr int kControls = 6;
	/// THRESH, RATIO, ATTACK, RELEASE, SC HPF and BLEND, as a hosted engine's settings are told: unset is the song as it was
	/// loaded or made, idle says why
	DeviceControl controls[kControls];
	GoldKnob gold[2];     ///< Outside a clip's view: the upper knob, then the lower
	Device::Whose whose;  ///< There: the song's, or nobody's
	bool clipView;        ///< A clip's view is up (the gold knobs are the clip's), not song view or the Arranger
	bool stepHeld;        ///< A step is held in it: the song's knobs turn nothing
	bool masterGlue;      ///< The Master glue is on too, a second compressor, which reduction doesn't count
	int16_t reduction;    ///< What the compressor takes off, tenths of a dB: the most in the last tenth of a second or two
	char off[10];         ///< Why it takes off nothing: "NO THRESH", "NO BLEND"; empty while it is on
};
static_assert(sizeof(SongPage) == 392, "no padding");

/// HAZE, the song's texture effect, for its page, the Mix page's sends and the HDMI screen (docs/ux/push-haze.md;
/// haze_command_engine.h): the settings as hosted/haze/haze_values.h numbers them, and what depends on the engine's own
/// formulas as it sounds now.
struct Haze {
	static constexpr int kModes = 2;    ///< hosted::haze::kModes
	static constexpr int kControls = 8; ///< hosted::haze::kControls
	static constexpr uint8_t kNoShare = 255;
	uint8_t mode;       ///< hosted::haze::Mode: the one that plays
	bool sends;         ///< Any track does
	bool frozen;
	bool limited;       ///< Grains were held back in the last 1.5 s
	bool stepHeld;      ///< A step is held in a clip: HAZE's knobs turn nothing
	uint8_t songNumber; ///< Another for another song: the last bits of command_path::Queue::song()
	int8_t timeLeast;   ///< DELAY: the first and the last of hosted::haze::kTimes that TIME can play at the present tempo, and LOOP
	int8_t timeMost;    ///< (hosted::haze::playableTimes()): least past most for none
	int8_t loopLeast;
	int8_t loopMost;
	int8_t timePlays;   ///< Which of them each sounds as, or hosted::haze::kAll, kMinTime or kMinLoop
	int8_t loopPlays;
	uint8_t stepsBack;  ///< A frozen DELAY's POSITION, in sixteenths, and the most there may be
	uint8_t mostStepsBack;
	uint16_t positionMs; ///< GRANULAR's, as they sound
	uint16_t sizeMs;
	uint16_t toneHz;     ///< DELAY's: the lowpass's left of the middle, the highpass's right of it
	int8_t values[kModes][kControls]; ///< Both modes', by hosted::haze::Control
	int8_t loaded[kModes][kControls]; ///< As the song was loaded or made
	uint8_t trackSends[kMaxTracks];   ///< Each of tracks' send, 0 to 128 (hosted::haze::kMostSend)
	/// The drums of KitDrums: their shares in percent, now and as loaded, or kNoShare for one that has no sound to send; and the
	/// place each has in its kit, which TurnShare names
	uint8_t shares[KitDrums::kMost];
	uint8_t loadedShares[KitDrums::kMost];
	uint8_t drums[KitDrums::kMost];
};
static_assert(sizeof(Haze) == 14 + 6 + 32 + 256, "no padding");

/// Plain bytes, all zero when there is no song.
struct Status {
	bool song;          ///< Whether there is a song (not while one is being replaced)
	bool playing;
	bool recording;     ///< Playing, and recording
	bool countIn;       ///< Playing, but only counting in to a recording: the song hasn't started, and has no position
	bool externalClock; ///< Playing to a clock from outside, not the engine's own
	char songName[64];  ///< Empty for a song never saved
	Track current;      ///< The current clip's output: the one last worked on
	float bpm;
	int32_t bar;        ///< From 1, in bars of 4 beats as the Deluge counts them; 0 when stopped or counting in
	int32_t beat;       ///< 1 to 4; 0 when stopped or counting in
	int32_t trackCount; ///< The song's outputs, which can be more than kMaxTracks
	Track tracks[kMaxTracks];
	/// Which of tracks is the current clip's output (current above), or -1: none, or past kMaxTracks.
	int32_t currentTrack;
	/// The Session grid's tracks, as SessionView::gridTrackFromIndex() orders them: outputs with an active clip, the
	/// song's last first. Column g of the grid is tracks[grid[g]], for g below gridCount and kMaxTracks; kNotListed for
	/// an output past kMaxTracks.
	int32_t gridCount;
	int32_t gridScroll; ///< Song::songGridScrollX: the grid column at the Deluge's left edge
	uint8_t grid[kMaxTracks];
	/// The first of the two outputs of the sound card that tracks[i] plays on by itself, counted from 1 (3 for outputs 3
	/// and 4); 0: it is in the mix only, on 1 and 2. All 0 with an interface of two or four outputs, or none
	/// (track_outputs.h). Not kept in the song: another interface, or the same song loaded again, may give another.
	uint8_t trackOutput[kMaxTracks];
	/// Playing the arrangement, or stopped after it (currentPlaybackMode is the arrangement): what mute, solo and off
	/// mean comes from this, not from the view on the screen.
	bool arranger;
	bool anySolo; ///< A track soloed: Arranger, any output; Session, any clip
	/// A UI is open over the view (the sound editor, a browser, a menu): the OLED shows it, not the view.
	bool menu;
	RootView rootView;
	Device device;
	Master master;
	KitDrums drums;
	uint8_t spare2;
	SongPage songPage;
	Haze haze;
};
constexpr uint8_t kNotListed = 0xFF;

/// Who says which outputs a track plays on by itself (Status::trackOutput), for the song's track with this index:
/// track_outputs::firstOutputOf, set by the engine that plays through a sound card (deluq_instance.cpp). Null, as in a
/// bounce, which has no card: every track is in the mix only. Set and called only on the firmware's thread.
inline uint8_t (*trackOutputOf)(int32_t index) = nullptr;

/// The outputs as a player reads them on the interface, "3/4" for 3: the first and the one after it. Empty for 0.
struct OutputsText {
	char text[6];
};
constexpr OutputsText outputsText(uint8_t first) {
	OutputsText out{};
	if (first == 0 || first > 98) {
		return out;
	}
	int at = 0;
	for (int const number : {int(first), int(first) + 1}) {
		if (number >= 10) {
			out.text[at++] = char('0' + number / 10);
		}
		out.text[at++] = char('0' + number % 10);
		out.text[at++] = '/';
	}
	out.text[at - 1] = 0;
	return out;
}

/// The engine's state now. Only on the firmware's thread.
void collect(Status& status);

/// Adds the task that publishes the state (and publishes it once, now), or takes it away. Only on the firmware's
/// thread. install() is false, with a line on stderr, if the scheduler's task list is full.
bool install();
void uninstall();

/// Publishes the state now, ahead of the task, if it is installed: after a change a reader should see at once (a Mix
/// page turn's volume). Only on the firmware's thread.
void publishNow();

/// From any thread: the state last published. False, leaving status as it was, if none has been since install(), or it
/// was being written each time this tried.
bool read(Status& status);

} // namespace engine_status
