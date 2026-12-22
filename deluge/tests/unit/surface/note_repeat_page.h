// Note repeat as the Push 2 plays it (docs/push2-ux-spec.md 7.4): in Note view, Repeat turns it on and off, the scene
// buttons choose the rate while it is on, and pads go to the repeater (../firmware/note_repeat.h), with the velocity
// they were struck at, Repeat on or off: the PIC link carries none (7.3). The surface core asks it first about each pad
// and button, and about each LED it shows.
#pragma once
#include "note_repeat.h"
#include "surface_core.h"
#include <cstdint>

namespace surface {

class NoteRepeatPage {
public:
	/// With no repeater there is no note repeat: it takes nothing and shows nothing.
	explicit NoteRepeatPage(note_repeat::Repeater* repeater);

	/// A Push 2 button pressed or released: whether it was note repeat's, and not the Deluge's.
	/// clipView: whether a clip view is up, for the scene buttons given back (mapping::sceneValue()).
	bool button(uint8_t cc, bool pressed, Output& out, front_panel::Mirror const& shown, bool clipView);
	/// A pad pressed or released: whether the repeater plays it (in Note view, Repeat on or off), and not the front
	/// panel. A release goes where its press went. What goes to the repeater goes in turn with what was asked of the
	/// front panel before it (FrontPanel::inTurn()), so a pad never reaches the firmware ahead of a button pressed or
	/// released before it.
	bool press(front_panel::Pad pad, uint8_t velocity, front_panel::FrontPanel& panel);
	bool release(front_panel::Pad pad, front_panel::FrontPanel& panel);
	/// Aftertouch: polyphonic, for one pad, or the channel's, which says which pad only while one alone is held.
	void pressure(front_panel::Pad pad, uint8_t pressure, front_panel::FrontPanel& panel);
	void channelPressure(uint8_t pressure, front_panel::FrontPanel& panel);

	/// Whether the firmware is in Note view, as the repeater last saw it; never with no repeater.
	bool inNoteView() const { return repeater_ != nullptr && repeater_->inNoteView(); }
	/// Whether note repeat shows something of its own on this Push 2 button's LED, instead of the Deluge's.
	bool shows(uint8_t cc) const;
	/// Whether note repeat is on: Repeat's LED while it shows it (shows()), which the core sends.
	bool on() const { return on_; }
	/// Each pump: follows the firmware in and out of Note view, and puts the LEDs right when that changes.
	void refresh(Output& out, front_panel::Mirror const& shown, bool clipView);
	/// The scene buttons' LEDs while note repeat shows its rates on them, all of them. Repeat's own LED is the core's
	/// (on()).
	void show(Output& out) const;
	/// The surface stops: every pad let go, and repeat off.
	void stop();

private:
	enum class By : uint8_t { none, panel, adopted, repeater };
	struct Held {
		By by;
		uint8_t velocity;
	};
	bool showsRates() const { return noteView_ && on_; }
	/// After a change of what is shown: the LEDs note repeat has now, and the Deluge's on those it gave back.
	void handOver(bool showedRates, Output& out, front_panel::Mirror const& shown, bool clipView);

	note_repeat::Repeater* repeater_;
	bool on_ = false;
	int rate_ = note_repeat::kDefaultRate;
	bool noteView_ = false;       ///< As the LEDs show it: the firmware's at the last refresh
	bool repeatTaken_ = false;    ///< Whether Repeat's press was taken here, so its release is too
	bool sceneTaken_[note_repeat::kRates]{}; ///< The same for the scene buttons, by y
	Held held_[front_panel::kColumns][front_panel::kRows]{};
};

} // namespace surface
