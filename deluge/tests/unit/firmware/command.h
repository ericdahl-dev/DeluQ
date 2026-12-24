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
enum class Param : uint8_t { volume };
inline constexpr int kParams = 1; ///< How many Param values there are

/// A knob turned on the Mix page (docs/ux/push-mix-page.md section 12): the track in its strip, found when the command
/// runs from the song as it is then.
struct TurnParam {
	int window;  ///< The Push's window over the Session grid the strips stood for: 0 or 8 columns right (surface_core.h)
	int strip;   ///< 0 to 7: track encoder 1 to 8
	Param param;
	int steps;   ///< Push 2 steps, + clockwise
	bool operator==(TurnParam const&) const = default;
};

using Command = std::variant<TurnParam>;

/// What the path does with a command. No defaults: a command without a rule of its own doesn't compile.
struct Rule {
	/// What becomes of it when one of the same kind, for the same target, still waits and nothing was pressed between:
	/// their amounts add up in the one waiting.
	enum class Merge : uint8_t { addUp } merge;
};

constexpr Rule ruleOf(TurnParam const& /*command*/) {
	return {.merge = Rule::Merge::addUp};
}

/// The part of a command that merges: the rest of it is its target.
constexpr int& amountOf(TurnParam& command) {
	return command.steps;
}

inline Rule ruleOf(Command const& command) {
	return std::visit([](auto const& c) { return ruleOf(c); }, command);
}
inline int& amountOf(Command& command) {
	return std::visit([](auto& c) -> int& { return amountOf(c); }, command);
}
/// Whether two commands are of one kind and for one target.
inline bool sameTarget(Command a, Command const& b) {
	Command other = b;
	amountOf(a) = amountOf(other) = 0;
	return a == other;
}

} // namespace command_path
