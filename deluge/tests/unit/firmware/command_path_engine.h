// The Command path (command_path.h) in the running firmware (headless profile): one task of the firmware's own scheduler
// takes the commands the surface asked for and does them, on the firmware's thread. Everything the commands have in common
// is here: when they may run, how long they may hold the thread, and a new song.
#pragma once
#include "command.h"
#include <optional>

class Song;

namespace command_path {

/// Starts the task, dropping any command asked for before, and puts the encoders' turns in order (turns_in_order.h). On the firmware's thread, after start-up.
void install();
/// What the task runs: the commands whose turn it is, for at most about kLongestRun; then it says what the surface shows
/// (command_path::says()).
void poll();
/// A song is being deleted (the wrapped call in command_path_engine.cpp).
void songDestroyed(Song const* song);
/// The view of a song just loaded opens (song_loads.h): from now on, what is asked for is for that song.
void songIsUp();
/// Stops the task; commands still waiting are dropped, and nothing is said any more.
void uninstall();

/// A run of the task starts no further command once this long has passed, in seconds: the rest are for the next run, a
/// few milliseconds on. One command is always done, whatever it takes. The audio routine is due every 1.45 ms at most and
/// has the Codec ring's 2.9 ms in hand (docs/benchmarks/board-tuning.md).
inline constexpr double kLongestRun = 0.0002;

/// What the commands changed is published at once, for the Mix page to redraw at its next frame
/// (docs/ux/push-mix-page.md section 8), not at the status task's next run, up to a second on. But no sooner than this
/// after the last time, in seconds: the page has ten frames a second, and each publishing holds the thread too.
inline constexpr double kPublishEvery = 0.01;

/// See selects() in command_path_engine.cpp, in seconds.
inline constexpr double kBrieflyBusy = 0.25;

// What each command does. One a command, each in its own feature's file, called with a song there and the card free. True if
// it changed what the engine's status says (engine_status.h), which is then published.
bool act(TurnParam const& command);              // mix_command_engine.cpp
bool act(SelectTrack const& command);            // mix_command_engine.cpp
bool act(SwitchTrack const& command);            // mix_command_engine.cpp
bool act(ShiftUsed const& command);              // command_path_engine.cpp
bool act(Quantize const& command);               // quantize_command_engine.cpp
bool act(BrowseTrack const& command);            // browse_command_engine.cpp
bool act(AnswerLoad const& command);             // load_question.cpp
bool act(DeleteClip const& command);             // clip_command_engine.cpp
bool act(DuplicateClip const& command);          // clip_command_engine.cpp
/// The clip Duplicate was pressed on first is forgotten (clip_command_engine.cpp).
void forgetClipToCopy();
bool act(SelectDrum const& command);             // drum_command_engine.cpp
bool act(LetGoDrum const& command);              // drum_command_engine.cpp
bool act(ResetDrum const& command);              // hosted_command_engine.cpp
bool act(Bend const& command, bool songIsGone); // touch_strip_engine.cpp
bool act(TurnHosted const& command);             // hosted_command_engine.cpp
bool act(ResetHosted const& command);            // hosted_command_engine.cpp
bool act(TurnSong const& command);               // song_compressor_engine.cpp
bool act(ResetSong const& command);              // song_compressor_engine.cpp
bool act(TurnHaze const& command);               // haze_command_engine.cpp
bool act(ResetHaze const& command);              // haze_command_engine.cpp
bool act(ChooseHaze const& command);             // haze_command_engine.cpp
bool act(FreezeHaze const& command);             // haze_command_engine.cpp
bool act(TurnShare const& command);              // haze_command_engine.cpp
bool act(ResetShare const& command);             // haze_command_engine.cpp
bool act(NewEdit const& command);                // hosted_command_engine.cpp
bool act(TurnMaster const& command, bool songIsGone); // master_command_engine.cpp
bool act(ExportPage const& command, bool songIsGone); // export_command_engine.cpp
/// None if it can't be done just now (an animation under way): it is asked again at the next run.
std::optional<bool> act(ScrollBy const& command, bool gone); // scroll_command_engine.cpp

} // namespace command_path
