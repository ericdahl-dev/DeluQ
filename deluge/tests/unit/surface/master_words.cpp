#include "master_words.h"

namespace surface {
namespace {
using engine_status::Master;

constexpr char kNothing[] = "NOTHING NOW";
constexpr char kSelect[] = "SELECT";

/// The panel's line under the volume: what Shift would do.
char const* withShift(Master::Shift shift) {
	switch (shift) {
	case Master::Shift::section:
	case Master::Shift::stop: return "SHIFT: NEXT SECTION";
	case Master::Shift::loops: return "SHIFT: LOOPS";
	case Master::Shift::preset: return "SHIFT: PRESET";
	case Master::Shift::channel: return "SHIFT: CHANNEL";
	case Master::Shift::mode: return "SHIFT: MODE";
	case Master::Shift::parameter: return "SHIFT: PARAMETER";
	default: return "";
	}
}

/// The panel's line under SELECT.
char const* underSelect(Master const& master) {
	if (master.does == Master::Does::held) {
		return "FOR WHAT YOU HOLD";
	}
	switch (master.press) {
	case Master::Press::load: return "PRESS: LOAD";
	case Master::Press::open: return "PRESS: OPEN";
	case Master::Press::choose: return "PRESS: CHOOSE";
	case Master::Press::save: return "PRESS: SAVE";
	default: return "";
	}
}

void shiftWords(Master const& master, MasterPanel& panel) {
	std::string const section = "SECTION " + std::to_string(int(master.section));
	switch (master.shift) {
	case Master::Shift::section:
		panel.does = section;
		panel.under = "WHEN THE LOOP ENDS";
		return;
	case Master::Shift::stop:
		panel.does = "STOP ALL";
		panel.under = "NO SECTION AFTER " + std::to_string(int(master.section));
		panel.stops = true;
		return;
	case Master::Shift::loops:
		panel.does = std::to_string(int(master.loops)) + (master.loops == 1 ? " LOOP" : " LOOPS");
		panel.under = master.thenStops ? "THEN STOP ALL" : master.section != 0 ? "THEN " + section : "";
		return;
	case Master::Shift::preset:
	case Master::Shift::channel:
		panel.does = master.shift == Master::Shift::preset ? "PRESET" : "CHANNEL";
		panel.under = "CAN'T BE UNDONE"; // the Deluge clears its undo history there
		panel.lasting = true;
		return;
	case Master::Shift::mode: panel.does = "MODE"; return;
	case Master::Shift::parameter: panel.does = "PARAMETER"; return;
	default: break;
	}
	panel.does = kNothing;
	switch (master.why) {
	case Master::Why::notPlaying: panel.under = "PLAY FIRST"; break;
	case Master::Why::noOneSection: panel.under = "NO ONE SECTION PLAYS"; break;
	case Master::Why::padsHeld: panel.under = "LET GO OF THE PADS"; break;
	default: break;
	}
}
} // namespace

MasterPanel masterPanel(Master const& master, bool touched) {
	MasterPanel panel;
	panel.shown = master.does != Master::Does::nothing;
	panel.shift = master.shiftHeld;
	panel.touched = touched;
	if (master.does != Master::Does::volume) {
		panel.does = kSelect;
		panel.under = underSelect(master);
	}
	else if (master.shiftHeld) {
		shiftWords(master, panel);
	}
	else {
		panel.does = "SONG VOLUME";
		panel.under = withShift(master.shift);
		panel.volume = master.volume;
	}
	return panel;
}

MasterBox masterBox(MasterPanel const& panel) {
	MasterBox box;
	if (!panel.shown) {
		return box;
	}
	if (panel.volume) {
		if (panel.touched) {
			box.text = "SONG " + std::to_string(engine_status::volumeForDisplay(*panel.volume));
			box.filled = true;
		}
	}
	else if (panel.shift && panel.does != kSelect && panel.does != kNothing) {
		box.text = "MASTER: " + panel.does;
		box.wide = true;
		box.red = panel.stops;
		box.filled = panel.touched;
	}
	return box;
}

void drawMasterBox(push_page::Canvas const& s, MasterBox const& box) {
	if (box.text.empty()) {
		return;
	}
	int const x = box.wide ? 722 : 842;
	int const w = box.wide ? 236 : 116;
	uint16_t const color = box.red ? push_page::color::red : push_page::color::white;
	s.fill(x, 0, w, 20, box.filled ? color : push_page::color::black);
	if (!box.filled) {
		s.frame(x, 0, w, 20, color);
	}
	s.center(x, 3, w, box.text, 2, box.filled ? push_page::color::black : color);
}

} // namespace surface
