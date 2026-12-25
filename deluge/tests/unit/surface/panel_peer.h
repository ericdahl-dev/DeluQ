// The front panel's test peer (../firmware/front_panel.h): it records the verbs played on it, in order, and its mirror
// is whatever a test sets. For testing what plays the front panel (the surface core) without the PIC's encoding.
#pragma once
#include "front_panel.h"
#include <variant>
#include <vector>

namespace front_panel {

/// One verb played on the front panel.
struct Verb {
	enum class Kind { press, release, nothingHeld, turn, scroll, command };
	Kind kind;
	std::variant<Button, Pad, Encoder, Scroll, command_path::Command> what;
	int detents = 0; ///< A turn's, or a scroll's direction
	bool operator==(Verb const&) const = default;

	static Verb press(Button b) { return {Kind::press, b}; }
	static Verb press(Pad p) { return {Kind::press, p}; }
	static Verb release(Button b) { return {Kind::release, b}; }
	static Verb release(Pad p) { return {Kind::release, p}; }
	static Verb nothingHeld() { return {Kind::nothingHeld, Button{}}; }
	static Verb turn(Encoder e, int detents) { return {Kind::turn, e, detents}; }
	static Verb scroll(Scroll unit, int direction) { return {Kind::scroll, unit, direction}; }
	static Verb command(command_path::Command const& c) { return {Kind::command, c}; }
};

struct PanelPeer : FrontPanel {
	std::vector<Verb> verbs;
	Mirror shown; ///< The mirror, as a test sets it

	void press(Button b) override { verbs.push_back(Verb::press(b)); }
	void release(Button b) override { verbs.push_back(Verb::release(b)); }
	void press(Pad p) override { verbs.push_back(Verb::press(p)); }
	void release(Pad p) override { verbs.push_back(Verb::release(p)); }
	void nothingHeld() override { verbs.push_back(Verb::nothingHeld()); }
	void turn(Encoder e, int detents) override { verbs.push_back(Verb::turn(e, detents)); }
	void scroll(Scroll unit, int direction) override { verbs.push_back(Verb::scroll(unit, direction)); }
	void command(command_path::Command const& c) override { verbs.push_back(Verb::command(c)); }
	/// At once: the peer sends nothing anywhere, so nothing can be overtaken.
	void inTurn(std::function<void()> then) override { then(); }
	Mirror const& mirror() const override { return shown; }
};

} // namespace front_panel
