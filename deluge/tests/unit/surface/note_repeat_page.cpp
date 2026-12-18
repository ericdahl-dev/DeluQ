#include "note_repeat_page.h"
#include "surface_mapping.h"

namespace surface {
namespace {
constexpr uint8_t kControlChange = 0xB0;
constexpr uint8_t kRepeatCC = 56;
constexpr int kScenes = note_repeat::kRates;

bool isScene(uint8_t cc) {
	return cc >= mapping::kFirstSceneCC && cc < mapping::kFirstSceneCC + kScenes;
}
/// The rate a scene button chooses: 1/4 on the top one (CC 43), down to 1/32t on the bottom one (CC 36).
int rateOf(uint8_t sceneCC) {
	return mapping::kFirstSceneCC + kScenes - 1 - sceneCC;
}
} // namespace

NoteRepeatPage::NoteRepeatPage(note_repeat::Repeater* repeater) : repeater_(repeater) {
	stop(); // Whatever an earlier surface left
}

void NoteRepeatPage::stop() {
	on_ = false;
	rate_ = note_repeat::kDefaultRate;
	for (auto& column : held_) {
		for (Held& held : column) {
			held = {};
		}
	}
	if (repeater_ != nullptr) {
		repeater_->releaseAll();
		repeater_->setRate(rate_);
	}
}

bool NoteRepeatPage::button(uint8_t cc, bool pressed, Output& out, front_panel::Mirror const& shown) {
	if (repeater_ == nullptr || (cc != kRepeatCC && !isScene(cc))) {
		return false;
	}
	bool& taken = cc == kRepeatCC ? repeatTaken_ : sceneTaken_[cc - mapping::kFirstSceneCC];
	if (!pressed) {
		bool const wasTaken = taken;
		taken = false;
		return wasTaken;
	}
	taken = shows(cc);
	if (!taken) {
		return false;
	}
	bool const showedRates = showsRates();
	if (cc == kRepeatCC) {
		on_ = !on_;
		repeater_->setOn(on_);
		for (int x = 0; on_ && x < front_panel::kColumns; x++) {
			for (int y = 0; y < front_panel::kRows; y++) {
				if (held_[x][y].by == By::panel) {
					repeater_->adopt({x, y}, held_[x][y].velocity);
					held_[x][y].by = By::adopted;
				}
			}
		}
	}
	else {
		rate_ = rateOf(cc);
		repeater_->setRate(rate_);
	}
	handOver(true, showedRates, out, shown);
	return true;
}

bool NoteRepeatPage::press(front_panel::Pad pad, uint8_t velocity, front_panel::FrontPanel& panel) {
	if (repeater_ == nullptr) {
		return false;
	}
	// In Note view, Repeat on or off: the repeater presses the pad at the velocity struck, which the PIC link can't
	// carry, and repeats it only while Repeat is on
	bool const taken = repeater_->inNoteView();
	held_[pad.x][pad.y] = {taken ? By::repeater : By::panel, velocity};
	if (taken) {
		panel.inTurn([repeater = repeater_, pad, velocity] { repeater->press(pad, velocity); });
	}
	return taken;
}

bool NoteRepeatPage::release(front_panel::Pad pad, front_panel::FrontPanel& panel) {
	By const by = held_[pad.x][pad.y].by;
	held_[pad.x][pad.y] = {};
	if (by == By::repeater || by == By::adopted) {
		panel.inTurn([repeater = repeater_, pad] { repeater->release(pad); });
	}
	return by == By::repeater;
}

void NoteRepeatPage::pressure(front_panel::Pad pad, uint8_t pressure, front_panel::FrontPanel& panel) {
	Held& held = held_[pad.x][pad.y];
	if (held.by == By::none || pressure == 0) { // 0 comes as the finger lifts: no velocity to play at
		return;
	}
	held.velocity = pressure;
	if (held.by != By::panel) {
		panel.inTurn([repeater = repeater_, pad, pressure] { repeater->setVelocity(pad, pressure); });
	}
}

void NoteRepeatPage::channelPressure(uint8_t value, front_panel::FrontPanel& panel) {
	int count = 0;
	front_panel::Pad only{};
	for (int x = 0; x < front_panel::kColumns; x++) {
		for (int y = 0; y < front_panel::kRows; y++) {
			if (held_[x][y].by != By::none) {
				count++;
				only = {x, y};
			}
		}
	}
	if (count == 1) {
		pressure(only, value, panel);
	}
}

bool NoteRepeatPage::shows(uint8_t cc) const {
	return (cc == kRepeatCC && noteView_) || (isScene(cc) && showsRates());
}

void NoteRepeatPage::refresh(Output& out, front_panel::Mirror const& shown) {
	if (repeater_ == nullptr) {
		return;
	}
	repeater_->flush();
	if (repeater_->inNoteView() != noteView_) {
		bool const showedRepeat = noteView_;
		bool const showedRates = showsRates();
		noteView_ = !noteView_;
		handOver(showedRepeat, showedRates, out, shown);
	}
}

void NoteRepeatPage::show(Output& out) const {
	if (noteView_) {
		out.toPush.push_back({kControlChange, kRepeatCC, on_ ? mapping::kLedOn : mapping::kLedOff});
	}
	if (showsRates()) {
		for (int y = 0; y < kScenes; y++) {
			auto const cc = uint8_t(mapping::kFirstSceneCC + y);
			uint8_t const level = rateOf(cc) == rate_ ? 255 : 40; // White, or a dim one
			out.toPush.push_back({kControlChange, cc, mapping::paletteIndex(level, level, level)});
		}
	}
}

void NoteRepeatPage::handOver(bool showedRepeat, bool showedRates, Output& out, front_panel::Mirror const& shown) {
	show(out);
	if (showedRepeat && !noteView_) {
		auto const button = mapping::delugeButtonFor(kRepeatCC);
		bool const lit = button && shown.led(*button);
		out.toPush.push_back({kControlChange, kRepeatCC, lit ? mapping::litValue(kRepeatCC) : mapping::kLedOff});
	}
	if (showedRates && !showsRates()) {
		for (int y = 0; y < kScenes; y++) {
			auto const c = shown.pad({mapping::kAuditionColumn, y});
			out.toPush.push_back(
			    {kControlChange, uint8_t(mapping::kFirstSceneCC + y), mapping::paletteIndex(c.r, c.g, c.b)});
		}
	}
}

} // namespace surface
