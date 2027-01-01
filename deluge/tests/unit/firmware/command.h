// The commands of the Command path (command_path.h): what the Push 2 asks of the engine that no press, release or turn of
// a Deluge control says. A command is plain data: the surface makes one and plays it on the front panel (front_panel.h),
// the path carries it, and an act() on the firmware's thread does it (command_path_engine.h).
//
// A new command: a struct here, in Command; its rule, below; its act(), and its name in command_path_engine.cpp. A new
// knob is less: a value of Param, and the parameter it turns (mix_command_engine.cpp). No firmware headers.
#pragma once
#include <cstdint>
#include <variant>

namespace command_path {

/// What a knob turns.
enum class Param : uint8_t { volume, pan, haze }; ///< haze: what the track sends to HAZE

/// What the player saw of the strip a command names, as the engine's status last told the surface. A command waits
/// behind the card's routine, and by the time it runs a strip can be another track's: a load deletes the tracks that
/// don't sound, a take or Browse adds one, a clip goes active on a track that had none. Each command that names a strip
/// carries this, and the one check of the Mix commands (mix_command_engine.cpp, moved()) drops a command whose strip is no
/// longer the track that was seen. Not said (a test, a surface that was told nothing yet): the strip is taken as it is.
struct Seen {
	/// How many columns the Session grid had (engine_status::Status::gridCount)
	int columns = kNotSaid;
	/// Which of the song's outputs the strip showed, counted from the first (engine_status::Status::grid's entry): with
	/// one track gone and one added the columns are as many, and this differs
	int track = kNotSaid;
	static constexpr int kNotSaid = -1;
	bool operator==(Seen const&) const = default;
};

/// A knob turned on the Mix page (docs/ux/push-mix-page.md section 12): the track in its strip, found when the command
/// runs from the song as it is then, and turned only if it is the one the player saw there.
struct TurnParam {
	// Each with its start: the first of Command's kinds is what an empty place of the path's queue holds, which is
	// initialized as the program is built (command_path.h, constinit)
	int window = 0; ///< The Push's window over the Session grid the strips stood for: 0 or 8 columns right (surface_core.h)
	int strip = 0;  ///< 0 to 7: track encoder 1 to 8
	Param param = Param::volume;
	int steps = 0;  ///< Push 2 steps, + clockwise
	Seen seen{}; ///< With the strip another track's by now, nothing is turned
	bool operator==(TurnParam const&) const = default;
};

/// The instrument of the clip that is up bent, as a MIDI keyboard's pitch wheel bends it: the Push 2's touch strip in Note
/// view (docs/push2-ux-spec.md 7.3). The center, once the strip is let go, is for the instrument that was bent.
struct Bend {
	/// 14 bits, as MIDI has it: 0 the bottom, kCenter none, kMost the top
	int value;
	static constexpr int kCenter = 8192;
	static constexpr int kMost = 16383;
	bool operator==(Bend const&) const = default;
};

/// The track in a strip of the Mix page made the one worked on (docs/push2-ux-spec.md 5.2): its clip that plays, or would,
/// becomes the song's current clip, and a clip's view that is up shows that one. The track is found as TurnParam finds it.
struct SelectTrack {
	int window; ///< As TurnParam's
	int strip;  ///< 0 to 7: the button under the display
	Seen seen{}; ///< With the strip another track's by now, none is selected
	bool operator==(SelectTrack const&) const = default;
};

/// The track in a strip of the Mix page, or the selected one, muted or soloed, or no more (docs/push2-ux-spec.md 5.2), at once, as the Deluge does
/// it: in Session its clip is switched off or on (Shift and its status pad), playing or not; in the Arranger the track is.
struct SwitchTrack {
	enum class What : uint8_t { mute, solo };
	int window; ///< As TurnParam's
	int strip;  ///< 0 to 7: the button under the display; or kSelected
	What what;
	/// What the player saw of the strip, or not said. With the strip another track's by the time the command runs, nothing
	/// is switched: a load deletes the tracks that don't sound of the song that plays on. Says nothing for kSelected
	Seen seen{};
	static constexpr int kNotSaid = Seen::kNotSaid;
	/// The track worked on, the current clip's, wherever it is in the grid (window then says nothing)
	static constexpr int kSelected = -1;
	bool operator==(SwitchTrack const&) const = default;
};

/// Shift held was used, for a key of the Push that is no control of the Deluge's: the firmware sees no press while Shift is
/// held, and with sticky Shift on would take it for a tap, which latches it.
struct ShiftUsed {
	bool operator==(ShiftUsed const&) const = default;
};

/// A live control of the current track's hosted engine turned (deluge/hosted/hosted_engine.h: FM1-8P's cutoff, the 303's
/// resonance): an encoder of the Push's Device page. The surface says which track and engine it meant, as the engine's
/// status told it (engine_status::Device); if another track is the current one by the time the command runs, or the
/// track's engine is another or gone, nothing is turned.
struct TurnHosted {
	int track;      ///< In the song's outputs, as engine_status::Status::tracks lists them
	uint8_t engine; ///< engine_status::Device::engine
	int control;    ///< 0 to 7
	int steps;      ///< Push 2 steps, + clockwise
	/// 0: the live controls. 1 and up: that page of the engine's settings (engine_status::Device::settings[page - 1]),
	/// control being the place on it. A setting is the sound's own, in every clip: not recorded, not a step's (with a
	/// step held nothing is turned), and one undo step with the other unrecorded turns of a touch
	int page = 0;
	bool operator==(TurnHosted const&) const = default;
};

/// A live control of the current track's hosted engine put back (Delete held and its encoder touched): unset, so it plays
/// the sound's own value again, and its automation in the clip deleted. One undo step. Track and engine as TurnHosted's.
struct ResetHosted {
	int track;
	uint8_t engine;
	int control; ///< 0 to 7
	/// As TurnHosted's. A setting goes back to the sound as it was loaded: one undo step
	int page = 0;
	bool operator==(ResetHosted const&) const = default;
};

/// All of the selected drum put back at once (Delete held and its own key pressed): every live control unset, its automation
/// in the clip deleted, and every setting as the sound was loaded. One undo step. Track and engine as TurnHosted's.
struct ResetDrum {
	int track;
	uint8_t engine;
	bool operator==(ResetDrum const&) const = default;
};

/// A drum's key pressed under the Device page (docs/ux/push-device-page-2.md section 6): the drum in that place of
/// engine_status::KitDrums becomes the kit's selected one. It also sounds until its key is let go, when nothing plays, or
/// when it can't be heard in what plays: it has no notes in this clip, or its row is muted. Never recorded.
struct SelectDrum {
	int track; ///< As TurnHosted's
	int drum;
	int key; ///< 0 to 7: which key LetGoDrum is to name
	bool operator==(SelectDrum const&) const = default;
};
struct LetGoDrum {
	int key;
	bool operator==(LetGoDrum const&) const = default;
};

/// A knob of the song's own compressor, in the order of the Push's encoders (docs/ux/push-song-compressor.md).
enum class SongControl : uint8_t { threshold, ratio, attack, release, sidechainHpf, blend };
/// One turned, on the Device page while it shows the song: in any view. A value of the song, not a param: not recorded, and
/// nothing with a step held or while the compressor is off, but for the two that can switch it on. One undo step with the other
/// unrecorded turns of a touch.
struct TurnSong {
	SongControl control;
	int steps; ///< Push 2 steps, + clockwise
	bool operator==(TurnSong const&) const = default;
};
/// One put back as the song was loaded or made (Delete held and its encoder touched). One undo step.
struct ResetSong {
	SongControl control;
	bool operator==(ResetSong const&) const = default;
};

/// HAZE, the texture effect every track can send to (deluge/hosted/haze, Dex zh7q7n6i). Values of the song, not
/// params: not recorded, and nothing with a step held. Each touch is an undo step, but for a freeze and a frozen delay's
/// POSITION, which are performance.
///
/// One of the eight controls of the mode that is chosen turned (hosted::haze::Control's number). While a DELAY is frozen 0 is
/// how far back its loop is.
struct TurnHaze {
	int control;
	int steps; ///< Push 2 steps, + clockwise
	bool operator==(TurnHaze const&) const = default;
};
/// One put back as the song was loaded or made; a frozen DELAY's POSITION to the newest.
struct ResetHaze {
	int control;
	bool operator==(ResetHaze const&) const = default;
};
/// The mode chosen (hosted::haze::Mode's number). A freeze goes on.
struct ChooseHaze {
	int mode;
	bool operator==(ChooseHaze const&) const = default;
};
/// What was sent in the last second held, or let go. With nothing to hold a popup says why.
struct FreezeHaze {
	bool on;
	bool operator==(FreezeHaze const&) const = default;
};
/// How much of its kit's send a drum gets, turned or put back as loaded: the drum in that place of the kit that is that track.
struct TurnShare {
	int track; ///< As TurnHosted's
	int drum;
	int steps;
	bool operator==(TurnShare const&) const = default;
};
struct ResetShare {
	int track;
	int drum;
	bool operator==(ResetShare const&) const = default;
};

/// An encoder of the Mix or Device page touched: the turns that follow are an undo step of their own, not one with the
/// turns of the encoder touched before (the firmware joins unrecorded turns of any params into one step).
struct NewEdit {
	bool operator==(NewEdit const&) const = default;
};

/// The Push's Quantize (docs/push2-ux-spec.md section 8). Held, the tempo encoder quantizes the clip that is up, a tenth of
/// the way to the grid a step, or humanizes it: every row, or those whose scene buttons are held. One undo step a hold.
struct Quantize {
	enum class What : uint8_t {
		turn,  ///< Steps of the tempo encoder, + to quantize
		letGo, ///< Quantize let go after a turn: the next hold starts afresh
		tapped ///< Let go with none: says what to do with it
	};
	What what;
	int steps = 0;
	bool operator==(Quantize const&) const = default;
};

/// Browse about to be let go (docs/push2-ux-spec.md 5.8): in a synth, kit or MIDI clip a tap opens that track's presets, as
/// LOAD held and the type's button do on the Deluge, and in an audio clip the samples. LOAD alone opens the songs there. LOAD's release waits for it.
struct BrowseTrack {
	bool operator==(BrowseTrack const&) const = default;
};

/// Delete held and a clip's pad pressed in Session (docs/push2-ux-spec.md section 8): the clip in that row deleted, or with
/// none (kNoRow, Delete tapped) what to do said. One undo step, which on a Deluge it is not. The pad's press goes nowhere
/// else: on an empty row it would make a track.
struct DeleteClip {
	int row; ///< 0 at the bottom to 7
	bool operator==(DeleteClip const&) const = default;
};
/// A pad pressed with Duplicate held: the first is of the clip to copy, the next of the row to copy it to, as on the Deluge
/// with the first held. Which clip the first was is for the engine to keep: by the second, another can be in its row.
struct DuplicateClip {
	int row;       ///< 0 at the bottom to 7
	uint32_t hold; ///< Counts the times Duplicate was pressed: with another, the first press is to come again
	bool operator==(DuplicateClip const&) const = default;
};
inline constexpr int kNoRow = -1;

/// How far a scroll moves the view that is up: a bar, at any zoom (Page Left and Right), or a screen, 16 columns (the arrows
/// past the edge of the Push 2's window).
enum class Scroll : uint8_t { bar, screen };

/// The view that is up scrolled by one unit, later (direction 1) or earlier (-1) (docs/push2-ux-spec.md 7.1). With a pad or
/// an encoder's push held it is an X encoder detent, so what is pressed after it waits for it.
struct ScrollBy {
	Scroll unit;
	int direction;
	bool operator==(ScrollBy const&) const = default;
};

/// An answer to the question before a song is loaded over work that isn't saved (load_question.h): the choice is
/// load_question::Choice's number.
struct AnswerLoad {
	uint8_t choice;
	bool operator==(AnswerLoad const&) const = default;
};

/// The Push's Master knob turned (docs/ux/push-everyday.md section 2). What it turns is for the engine to say as the turn is
/// taken: the song's volume, with Shift the next section or a preset, or the Deluge's SELECT in a menu.
struct TurnMaster {
	uint32_t grip; ///< Counts the times a finger has touched it: another grip is another turn
	int steps;     ///< Push 2 steps, + clockwise
	bool operator==(TurnMaster const&) const = default;
};

/// The export page (docs/ux/push-export-page.md; export_command_engine.h): opened, the choice of its full-length files turned,
/// an export started, canceled, and the page closed. A start says what its key said: with stopsTheSong the song is stopped as Play
/// stops it and then exported; without, nothing starts if the song plays by the time the command runs.
struct ExportPage {
	enum class What : uint8_t { open, choose, start, cancel, close } what;
	uint8_t tracks;    ///< choose and start: export_command::Tracks' number
	bool stopsTheSong; ///< start
	bool operator==(ExportPage const&) const = default;
};

using Command =
    std::variant<TurnParam, Bend, SelectTrack, SwitchTrack, ShiftUsed, ScrollBy, TurnHosted, ResetHosted, NewEdit,
                 Quantize, BrowseTrack, TurnMaster, DeleteClip, DuplicateClip, AnswerLoad, ResetDrum, SelectDrum, LetGoDrum, TurnSong, ResetSong,
                 TurnHaze, ResetHaze, ChooseHaze, FreezeHaze, TurnShare, ResetShare, ExportPage>;

/// What the path does with a command. No defaults: a command without a rule of its own doesn't compile.
struct Rule {
	/// What becomes of it when one of the same kind, for the same target, still waits and nothing was pressed between: their
	/// amounts add up in the one waiting, or the one waiting takes on the later amount, or it is one more.
	/// Within an edit, turns may pass other turns but stop at a nonmerging command (mode, freeze, reset, NewEdit).
	enum class Merge : uint8_t { addUp, addWithinEdit, latest, never } merge;
	/// Whether its act() is told of it even when the song it was asked for on has gone, or it was given up on
	/// (Queue::holding()): for a command the surface or a gesture that goes on has to hear of. Any other is dropped then.
	bool toldOnceSongIsGone;
	/// Whether what is played after it waits until it is done: for a command that changes what a press means. For at most
	/// Queue::kLongestHold.
	bool holdsWhatFollows;
};

constexpr Rule ruleOf(TurnParam const& command) {
	return {.merge = command.param == Param::haze ? Rule::Merge::addWithinEdit : Rule::Merge::addUp,
	        .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(Bend const& /*command*/) {
	return {.merge = Rule::Merge::latest, .toldOnceSongIsGone = true, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(SelectTrack const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
constexpr Rule ruleOf(SwitchTrack const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
/// What follows, Shift let go, waits for it: else the firmware could have latched Shift by then.
constexpr Rule ruleOf(ShiftUsed const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
/// Told, as the surface moved its window for a screen and has to move it back.
constexpr Rule ruleOf(ScrollBy const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = true, .holdsWhatFollows = true};
}

constexpr Rule ruleOf(TurnHosted const& /*command*/) {
	return {.merge = Rule::Merge::addUp, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}

constexpr Rule ruleOf(ResetHosted const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(TurnSong const& /*command*/) {
	return {.merge = Rule::Merge::addUp, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(ResetSong const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(TurnHaze const& /*command*/) {
	return {.merge = Rule::Merge::addWithinEdit, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(ResetHaze const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(ChooseHaze const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
/// A new song has none of the last one's freeze, so it needn't be told.
constexpr Rule ruleOf(FreezeHaze const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(TurnShare const& /*command*/) {
	return {.merge = Rule::Merge::addWithinEdit, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(ResetShare const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(NewEdit const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(Quantize const& /*command*/) {
	return {.merge = Rule::Merge::addUp, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(BrowseTrack const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
constexpr Rule ruleOf(AnswerLoad const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
/// Told, for the page that waits for it to hear that nothing started, and for a cancel. What follows a start waits, as it stops the song.
constexpr Rule ruleOf(ExportPage const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = true, .holdsWhatFollows = true};
}
constexpr Rule ruleOf(DeleteClip const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
constexpr Rule ruleOf(DuplicateClip const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
constexpr Rule ruleOf(ResetDrum const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = false};
}
constexpr Rule ruleOf(SelectDrum const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = false, .holdsWhatFollows = true};
}
/// Told, or a drum would sound on.
constexpr Rule ruleOf(LetGoDrum const& /*command*/) {
	return {.merge = Rule::Merge::never, .toldOnceSongIsGone = true, .holdsWhatFollows = false};
}

/// Told, as a turn that goes on through a song's loading isn't to turn the new song up.
constexpr Rule ruleOf(TurnMaster const& /*command*/) {
	return {.merge = Rule::Merge::addUp, .toldOnceSongIsGone = true, .holdsWhatFollows = false};
}

/// The part of a command that merges, the rest of it being its target; null for one that never does.
constexpr int* amountOf(TurnParam& command) {
	return &command.steps;
}
constexpr int* amountOf(Bend& command) {
	return &command.value;
}
constexpr int* amountOf(SelectTrack& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(SwitchTrack& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(ShiftUsed& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(ScrollBy& /*command*/) {
	return nullptr;
}

constexpr int* amountOf(TurnHosted& command) {
	return &command.steps;
}

constexpr int* amountOf(ResetHosted& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(TurnSong& command) {
	return &command.steps;
}
constexpr int* amountOf(ResetSong& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(TurnHaze& command) {
	return &command.steps;
}
constexpr int* amountOf(ResetHaze& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(ChooseHaze& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(FreezeHaze& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(TurnShare& command) {
	return &command.steps;
}
constexpr int* amountOf(ResetShare& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(NewEdit& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(Quantize& command) {
	return &command.steps;
}
constexpr int* amountOf(BrowseTrack& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(AnswerLoad& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(ExportPage& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(DeleteClip& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(DuplicateClip& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(ResetDrum& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(SelectDrum& /*command*/) {
	return nullptr;
}
constexpr int* amountOf(LetGoDrum& /*command*/) {
	return nullptr;
}

constexpr int* amountOf(TurnMaster& command) {
	return &command.steps;
}

inline Rule ruleOf(Command const& command) {
	return std::visit([](auto const& c) { return ruleOf(c); }, command);
}
inline int* amountOf(Command& command) {
	return std::visit([](auto& c) { return amountOf(c); }, command);
}
/// Whether two commands are of one kind and for one target.
inline bool sameTarget(Command a, Command const& b) {
	Command other = b;
	for (Command* const command : {&a, &other}) {
		if (int* const amount = amountOf(*command); amount != nullptr) {
			*amount = 0;
		}
	}
	return a == other;
}

} // namespace command_path
