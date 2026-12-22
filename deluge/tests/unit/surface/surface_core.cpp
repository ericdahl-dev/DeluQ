#include "surface_core.h"
#include "note_repeat_page.h"
#include "share_sync_request.h"
#include "surface_mapping.h"
#include <algorithm>
#include <iterator>

namespace surface {

namespace {
using front_panel::Pad;

constexpr uint8_t kNoteOff = 0x80;
constexpr uint8_t kNoteOn = 0x90;
constexpr uint8_t kPolyPressure = 0xA0;
constexpr uint8_t kControlChange = 0xB0;
constexpr uint8_t kChannelPressure = 0xD0;
constexpr uint8_t kPitchBend = 0xE0;
constexpr int kDelugeRows = 8;
constexpr Pad kNotPressed{-1, -1};
constexpr int kMainGridColumns = 16;
/// Push 2 sysex (Push 2 doc, General Sysex Format): F0, Ableton's ID 00 21 1D, device 01, model 01, then command ID
constexpr uint8_t kSysexHeader[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01};
constexpr uint8_t kEndOfSysex = 0xF7;
constexpr uint8_t kSetPaletteEntry = 0x03; ///< + index, r g b w as the low 7 bits and the high bit each
constexpr uint8_t kGetPaletteEntry = 0x04; ///< + index; the reply is 0x04, index, r g b w as in Set
constexpr uint8_t kReapplyPalette = 0x05;

std::vector<uint8_t> sysex(std::initializer_list<uint8_t> idAndArguments) {
	std::vector<uint8_t> bytes(std::begin(kSysexHeader), std::end(kSysexHeader));
	bytes.insert(bytes.end(), idAndArguments);
	bytes.push_back(kEndOfSysex);
	return bytes;
}

} // namespace

Core::Core(note_repeat::Repeater* repeater) : noteRepeat_(std::make_unique<NoteRepeatPage>(repeater)) {
	std::fill(std::begin(pressedPad_), std::end(pressedPad_), kNotPressed);
	Output unsent;
	showLeds(unsent); // ledSent_ as start() would leave it, with nothing shown yet
}

Core::~Core() = default;

Output Core::start(front_panel::Mirror const& shown) {
	Output out;
	setupHeld_ = setupUsed_ = recordOwned_ = recordForwarded_ = browseEaten_ = browseForwarded_ = false; // a replug: nothing is held any more
	blank(out);
	for (int y = 0; y < kDelugeRows; y++) {
		for (int x = windowLeft_; x < windowLeft_ + mapping::kPadColumns; x++) {
			out.toPush.push_back(padColorMessage(shown, x, y));
		}
	}
	for (int x = mapping::kMuteColumn; x <= mapping::kAuditionColumn; x++) {
		for (int y = 0; y < kDelugeRows; y++) {
			out.toPush.push_back(sidebarColorMessage(shown, x, y));
		}
	}
	for (int y = 0; y < kDelugeRows; y++) {
		auto const c = shown.pad({mapping::kAuditionColumn, y});
		sceneColor_[y] = mapping::paletteIndex(c.r, c.g, c.b);
	}
	for (int x = 0; x < front_panel::kLedColumns; x++) {
		for (int y = 0; y < front_panel::kLedRows; y++) {
			if (auto const cc = mapping::pushButtonFor({x, y})) {
				delugeLit_[*cc] = shown.led({x, y});
			}
		}
	}
	noteRepeat_->show(out);
	apply(strip_.start(inNoteView()), out, nullptr);
	if (paletteRead_) {
		setDelugePalette(out); // Read once: the Push 2 may still hold the Deluge colors
	}
	else {
		expectedEntry_ = mapping::kFirstDelugeEntry;
		retries_ = 0; // a read afresh (the Push 2 plugged back in): its own retries, whatever the last one did
		paletteReadGaveUp_ = false;
		out.sysexToPush.push_back(sysex({kGetPaletteEntry, expectedEntry_}));
	}
	// The button LEDs last, once the palette is known to be set or not: Play's and Record's dims depend on it. blank()
	// put every one out, so each that shows something is sent.
	std::fill(std::begin(ledSent_), std::end(ledSent_), mapping::kLedOff);
	showLeds(out);
	return out;
}

void Core::blank(Output& out) {
	for (int pad = 0; pad < kPushPads; pad++) {
		out.toPush.push_back({kNoteOn, uint8_t(mapping::kFirstPadNote + pad), 0});
	}
	for (uint8_t const cc : mapping::kButtonsWithLeds) {
		out.toPush.push_back({kControlChange, cc, mapping::kLedOff});
	}
}

uint8_t Core::ledValue(uint8_t cc) const {
	auto const lit = [this, cc](bool on) { return on ? mapping::litValue(cc) : mapping::dimValue(cc, paletteSet_); };
	bool const atLeft = windowLeft_ == 0;
	// The arrows and Page never go bright: dim where they can move, off where they can't
	auto const scroll = [](bool can) { return can ? mapping::kLedDim : mapping::kLedOff; };
	switch (cc) {
	case mapping::kMixCC:
		return lit(mixShown_);
	case mapping::kWindowLeftCC:
		return scroll(!atLeft || possible_.earlierScreen);
	case mapping::kWindowRightCC:
		return scroll(atLeft || possible_.laterScreen);
	case mapping::kPageLeftCC:
		return scroll(possible_.earlierBar);
	case mapping::kPageRightCC:
		return scroll(possible_.laterBar);
	default:
		break;
	}
	if (noteRepeat_->shows(cc)) { // Repeat, in Note view
		return lit(noteRepeat_->on());
	}
	auto const button = mapping::delugeButtonFor(cc);
	if (!button) {
		return mapping::kLedOff;
	}
	return lit(mapping::litWhileHeld(cc) ? std::ranges::find(heldButtons_, *button) != heldButtons_.end()
	                                     : delugeLit_[cc]);
}

void Core::showLed(uint8_t cc, Output& out) {
	uint8_t const value = ledValue(cc);
	if (value != ledSent_[cc]) {
		out.toPush.push_back({kControlChange, cc, value});
		ledSent_[cc] = value;
	}
}

void Core::showLeds(Output& out) {
	for (uint8_t const cc : mapping::delugeButtonCCs()) {
		showLed(cc, out);
	}
	constexpr uint8_t kHostCCs[] = {mapping::kMixCC, mapping::kWindowLeftCC, mapping::kWindowRightCC,
	                                mapping::kPageLeftCC, mapping::kPageRightCC};
	for (uint8_t const cc : kHostCCs) {
		showLed(cc, out);
	}
}

Output Core::scrollable(scroll_command::Possible possible) {
	Output out;
	possible_ = possible;
	showLeds(out);
	return out;
}

Output Core::stop() {
	Output out;
	heldArrow_ = 0;
	noteRepeat_->stop();
	expectedEntry_ = 0; // A reply after this asks for nothing more
	stripHeld_.clear(); // The strip's default mode goes back below
	if (paletteSet_ && !paletteAlreadyDeluge_) {
		for (uint8_t i = mapping::kFirstDelugeEntry; i <= mapping::kLastDelugeEntry; i++) {
			auto const& e = savedEntry_[i];
			out.sysexToPush.push_back(sysex({kSetPaletteEntry, i, e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7]}));
		}
		out.sysexToPush.push_back(sysex({kReapplyPalette}));
	}
	paletteSet_ = false;
	apply(strip_.stop(), out, nullptr);
	blank(out);
	std::fill(std::begin(ledSent_), std::end(ledSent_), mapping::kLedOff);
	return out;
}

Output Core::rowPlace(std::optional<touch_strip_command::RowPlace> place) {
	Output out;
	// While a swipe goes on the strip counts the rows it asked for itself, and takes only what the firmware says anew;
	// let go, it takes the firmware's afresh, so a swipe the firmware didn't scroll for (Shift held) leaves no drift
	if (place != place_ || !strip_.touched()) {
		bool const wasClipView = clipView();
		place_ = place;
		apply(strip_.place(place), out, nullptr);
		for (int y = 0; wasClipView != clipView() && y < kDelugeRows; y++) { // the black audition squares, dim or off
			uint8_t const cc = mapping::sidebarCC({mapping::kAuditionColumn, y});
			if (sceneColor_[y] == 0 && !noteRepeat_->shows(cc)) {
				out.toPush.push_back({kControlChange, cc, mapping::sceneValue(0, clipView())});
			}
		}
	}
	return out;
}

bool Core::inNoteView() const {
	return noteRepeat_->inNoteView();
}

void Core::followView(Output& out) {
	apply(strip_.view(inNoteView()), out, nullptr);
}

void Core::apply(TouchStrip::Effect const& effect, Output& out, front_panel::FrontPanel* panel) {
	if (effect.rows != 0 && panel != nullptr) {
		panel->turn(DelugeEncoder::SCROLL_Y, effect.rows);
	}
	if (effect.bend) {
		out.bend = effect.bend;
	}
	for (auto const& message : effect.sysex) {
		if (expectedEntry_ == 0) {
			out.sysexToPush.push_back(message);
			continue;
		}
		constexpr size_t kId = std::size(kSysexHeader);
		auto const same = std::ranges::find_if(stripHeld_, [&](auto const& held) { return held[kId] == message[kId]; });
		same != stripHeld_.end() ? (void)(*same = message) : stripHeld_.push_back(message);
	}
}

void Core::sendStripHeld(Output& out) {
	out.sysexToPush.insert(out.sysexToPush.end(), stripHeld_.begin(), stripHeld_.end());
	stripHeld_.clear();
}

Output Core::releaseAll(front_panel::FrontPanel& panel) {
	Output out;
	setupHeld_ = setupUsed_ = recordOwned_ = recordForwarded_ = browseEaten_ = browseForwarded_ = false;
	apply(strip_.touched(false), out, nullptr);
	for (auto& pressed : pressedPad_) {
		if (pressed != kNotPressed && !noteRepeat_->release(pressed, panel)) {
			panel.release(pressed);
		}
		pressed = kNotPressed;
	}
	for (auto const& button : heldButtons_) {
		panel.release(button);
	}
	heldButtons_.clear();
	for (auto const& pad : heldSidebar_) {
		panel.release(pad);
	}
	heldSidebar_.clear();
	heldArrow_ = 0;
	showLeds(out); // a button lit while held, dim again
	return out;
}

Output Core::retryPaletteRead() {
	Output out;
	if (expectedEntry_ == 0) {
		return out;
	}
	if (retries_ >= kPaletteRetries) {
		expectedEntry_ = 0; // a reply after this asks for nothing more, and nothing was changed to put back
		paletteReadGaveUp_ = true;
		sendStripHeld(out);
		return out;
	}
	retries_++;
	out.sysexToPush.push_back(sysex({kGetPaletteEntry, expectedEntry_}));
	return out;
}

Output Core::fromPushSysex(std::span<const uint8_t> message) {
	Output out;
	size_t const id = std::size(kSysexHeader);
	if (message.size() == id + 11 && std::equal(std::begin(kSysexHeader), std::end(kSysexHeader), message.begin())
	    && message.back() == kEndOfSysex && message[id] == kGetPaletteEntry && message[id + 1] >= mapping::kFirstDelugeEntry
	    && message[id + 1] <= mapping::kLastDelugeEntry && message[id + 1] == expectedEntry_) {
		uint8_t const entry = message[id + 1];
		std::copy_n(&message[id + 2], 8, savedEntry_[entry]);
		retries_ = 0;
		if (entry < mapping::kLastDelugeEntry) {
			expectedEntry_ = entry + 1;
			out.sysexToPush.push_back(sysex({kGetPaletteEntry, expectedEntry_}));
			return out;
		}
		expectedEntry_ = 0;
		paletteRead_ = true;
		// White is not compared: the Deluge colors keep the white values read (setDelugePalette()).
		entriesAlreadyDeluge_ = 0;
		for (uint8_t i = mapping::kFirstDelugeEntry; i <= mapping::kLastDelugeEntry; i++) {
			auto const c = mapping::delugeEntryColor(i);
			auto const& e = savedEntry_[i];
			if (e[0] + (e[1] << 7) == c.r && e[2] + (e[3] << 7) == c.g && e[4] + (e[5] << 7) == c.b) {
				entriesAlreadyDeluge_++;
			}
		}
		paletteAlreadyDeluge_ = entriesAlreadyDeluge_ == mapping::kLastDelugeEntry - mapping::kFirstDelugeEntry + 1;
		setDelugePalette(out);
		sendStripHeld(out);
		showLeds(out); // Play and Record, if dim: their own hue now
	}
	return out;
}

void Core::setDelugePalette(Output& out) {
	for (uint8_t i = mapping::kFirstDelugeEntry; i <= mapping::kLastDelugeEntry; i++) {
		auto const c = mapping::delugeEntryColor(i);
		out.sysexToPush.push_back(sysex({kSetPaletteEntry, i, uint8_t(c.r & 0x7F), uint8_t(c.r >> 7),
		                                 uint8_t(c.g & 0x7F), uint8_t(c.g >> 7), uint8_t(c.b & 0x7F), uint8_t(c.b >> 7),
		                                 savedEntry_[i][6], savedEntry_[i][7]}));
	}
	out.sysexToPush.push_back(sysex({kReapplyPalette}));
	paletteSet_ = true;
}

void Core::showMix(bool shown) {
	if (shown != mixShown_) {
		for (int i = 0; i < mapping::kTrackEncoders; i++) {
			if (auto encoder = mapping::delugeEncoderFor(uint8_t(mapping::kFirstTrackEncoderCC + i))) {
				encoderSteps_[int(*encoder)] = 0;
			}
		}
	}
	mixShown_ = shown;
}

Output Core::fromPush(MidiMessage message, front_panel::FrontPanel& panel) {
	Output out = played(message, panel);
	// Only a button changes a button LED: pads, pressure and the touch strip (notes, aftertouch, pitch bend) never do,
	// so their streams cost no LED walk.
	if ((message.status & 0xF0) == kControlChange) {
		showLeds(out);
	}
	return out;
}

Output Core::played(MidiMessage message, front_panel::FrontPanel& panel) {
	Output out;
	uint8_t const type = message.status & 0xF0;
	// Setup is the host's, a modifier for two combos, and acts on its release: Setup held + Record is the WAV take's
	// (docs/ux/master-record.md section 2), Setup held + Browse the share sync's (share_sync_request.h). Tapped with
	// neither, it leaves the Mix page (a view button) and asks for the hint naming both combos.
	if (type == kControlChange && message.data1 == mapping::kSetupCC) {
		if (message.data2 != 0) {
			setupHeld_ = true;
			setupUsed_ = recordForwarded_ || browseForwarded_; // with the Deluge's Record or LOAD held, Setup does nothing
			return out;
		}
		bool const tapped = setupHeld_ && !setupUsed_;
		setupHeld_ = setupUsed_ = false;
		if (tapped && mixShown_) { // a view button: it leaves the Mix page
			showMix(false);
		}
		if (tapped) {
			share_sync_request::hint(); // until there is a Setup view
		}
		return out;
	}
	// Browse's press and release are the host's while Setup is held (a share sync asked for), and a LOAD otherwise.
	if (type == kControlChange && message.data1 == mapping::kBrowseCC
	    && (message.data2 != 0 ? setupHeld_ : browseEaten_)) {
		browseEaten_ = message.data2 != 0;
		if (browseEaten_) {
			setupUsed_ = true;
			share_sync_request::ask();
		}
		return out;
	}
	if (type == kControlChange && message.data1 == mapping::kBrowseCC) {
		browseForwarded_ = message.data2 != 0; // and on to the Deluge's LOAD, below
	}
	if (type == kControlChange && message.data1 == mapping::kRecordCC) {
		if (message.data2 != 0 && setupHeld_ && !recordForwarded_) {
			recordOwned_ = setupUsed_ = true;
			out.wavCombo = true;
			return out;
		}
		if (message.data2 == 0 && recordOwned_) {
			recordOwned_ = false;
			return out;
		}
		recordForwarded_ = message.data2 != 0; // and on to the Deluge's RECORD, below
		if (recordForwarded_ && setupHeld_) {
			setupUsed_ = true;
		}
	}
	if (type == kControlChange && message.data2 != 0) {
		bool const mix = message.data1 == mapping::kMixCC;
		bool const view = std::ranges::find(mapping::kViewButtons, message.data1) != mapping::kViewButtons.end();
		if (mix || (view && mixShown_)) {
			showMix(mix && !mixShown_);
		}
		if (mix) {
			return out; // the Deluge has no Mix
		}
	}
	else if (type == kControlChange && message.data1 == mapping::kMixCC) {
		return out; // its release
	}
	if ((type == kNoteOn || type == kNoteOff || type == kPitchBend)
	    && (type == kPitchBend || message.data1 == TouchStrip::kTouchNote)) {
		followView(out); // A view left since the last pump ends the swipe or bend before this counts
		apply(type == kPitchBend ? strip_.moved(message.data1 | message.data2 << 7)
		                         : strip_.touched(type == kNoteOn && message.data2 != 0),
		      out, &panel);
	}
	else if ((type == kNoteOn || type == kNoteOff) && message.data1 >= mapping::kFirstPadNote
	    && message.data1 < mapping::kFirstPadNote + mapping::kPadColumns * kDelugeRows) {
		int pad = message.data1 - mapping::kFirstPadNote;
		Pad const here{windowLeft_ + pad % mapping::kPadColumns, pad / mapping::kPadColumns};
		if (type == kNoteOff || message.data2 == 0) { // MIDI 1.0: a note on with velocity 0 is a note off
			// Released where it was pressed, even if the window has moved since
			Pad const released = pressedPad_[pad] != kNotPressed ? pressedPad_[pad] : here;
			if (!noteRepeat_->release(released, panel)) {
				panel.release(released);
			}
			pressedPad_[pad] = kNotPressed;
		}
		else {
			pressedPad_[pad] = here;
			if (!noteRepeat_->press(here, message.data2, panel)) {
				panel.press(here);
			}
		}
	}
	else if (type == kControlChange
	         && noteRepeat_->button(message.data1, message.data2 != 0, out, panel.mirror(), clipView())) {
		// Note repeat's own, in Note view
	}
	else if (type == kPolyPressure && message.data1 >= mapping::kFirstPadNote
	         && message.data1 < mapping::kFirstPadNote + kPushPads) {
		Pad const pressed = pressedPad_[message.data1 - mapping::kFirstPadNote];
		if (pressed != kNotPressed) {
			noteRepeat_->pressure(pressed, message.data2, panel);
		}
	}
	else if (type == kChannelPressure) {
		noteRepeat_->channelPressure(message.data1, panel);
	}
	else if (auto side = type == kControlChange ? mapping::sidebarPadFor(message.data1) : std::nullopt) {
		Pad const pad{side->x, side->y};
		std::erase(heldSidebar_, pad);
		if (message.data2 == 0) {
			panel.release(pad);
		}
		else {
			heldSidebar_.push_back(pad);
			panel.press(pad);
		}
	}
	else if (type == kControlChange && mixShown_ && message.data1 >= mapping::kFirstTrackEncoderCC
	         && message.data1 < mapping::kFirstTrackEncoderCC + mapping::kTrackEncoders) {
		// The Mix page's: the volume of the track in the encoder's strip (docs/ux/push-mix-page.md section 12)
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		if (steps != 0) {
			out.mixTurn = MixTurn{windowLeft_, message.data1 - mapping::kFirstTrackEncoderCC, steps};
		}
	}
	else if (auto encoder = type == kControlChange ? mapping::delugeEncoderFor(message.data1) : std::nullopt) {
		// Push 2 doc, Encoders: 7-bit two's complement, 1-63 right, 127-64 left
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		int& pending = encoderSteps_[int(*encoder)];
		if ((pending > 0 && steps < 0) || (pending < 0 && steps > 0)) {
			pending = 0; // A reversal drops the steps carried the other way
		}
		pending += steps;
		int const detents = pending / mapping::stepsPerDetent(message.data1);
		pending -= detents * mapping::stepsPerDetent(message.data1);
		if (detents != 0) {
			panel.turn(*encoder, detents);
		}
	}
	else if (auto button = type == kControlChange ? mapping::delugeButtonFor(message.data1) : std::nullopt) {
		std::erase(heldButtons_, *button);
		if (message.data2 == 0) {
			panel.release(*button);
		}
		else {
			heldButtons_.push_back(*button);
			panel.press(*button);
		}
	}
	else if (type == kControlChange && (message.data1 == mapping::kPageRightCC || message.data1 == mapping::kPageLeftCC)
	         && message.data2 != 0) {
		// With Shift on, the firmware takes it as nothing (scroll_command_engine.h)
		panel.scroll(front_panel::Scroll::bar, message.data1 == mapping::kPageRightCC ? 1 : -1);
	}
	else if (type == kControlChange
	         && (message.data1 == mapping::kWindowRightCC || message.data1 == mapping::kWindowLeftCC)) {
		if (message.data2 == 0) {
			if (heldArrow_ == message.data1) {
				heldArrow_ = 0;
			}
		}
		else {
			heldArrow_ = message.data1;
			repeatAt_ = -1; // The next tick() starts the clock
			moveWindow(message.data1 == mapping::kWindowRightCC, out, panel);
		}
	}
	return out;
}

void Core::moveWindow(bool right, Output& out, front_panel::FrontPanel& panel) {
	// One continuous motion (docs/push2-ux-spec.md 7.1): within the Deluge's screen the window moves; past its edge the
	// firmware scrolls a screen that way, if it can, and the window shows that screen's other half
	bool const atEdge = windowLeft_ == (right ? mapping::kPadColumns : 0);
	if (atEdge && !(right ? possible_.laterScreen : possible_.earlierScreen)) {
		return;
	}
	if (atEdge) {
		panel.scroll(front_panel::Scroll::screen, right ? 1 : -1);
		// Until the firmware says otherwise (scrollable()): a screen back is there, another one on may not be
		(right ? possible_.laterScreen : possible_.earlierScreen) = false;
		(right ? possible_.earlierScreen : possible_.laterScreen) = true;
	}
	windowLeft_ = windowLeft_ == 0 ? mapping::kPadColumns : 0;
	showLeds(out);
	paintWindow(out, panel);
}

void Core::paintWindow(Output& out, front_panel::FrontPanel& panel) const {
	for (int y = 0; y < kDelugeRows; y++) {
		for (int x = windowLeft_; x < windowLeft_ + mapping::kPadColumns; x++) {
			out.toPush.push_back(padColorMessage(panel.mirror(), x, y));
		}
	}
}

Output Core::screensRefused(uint32_t earlier, uint32_t later, front_panel::FrontPanel& panel) {
	Output out;
	if (earlier == 0 && later == 0) {
		return out;
	}
	// One screen waits at a time (scroll_command.h), so the last refused is the one the window moved for. Set outright:
	// an arrow pressed meanwhile, its screen still queued behind the gate (front_panel.h), was moved for as if the
	// refused one had scrolled, and its screen, if taken, leaves the window on the half it moved to, a screen off from
	// where the presses add up to. Rare (an arrow pressed within a poll of a refused screen); the next arrow shows it.
	windowLeft_ = later != 0 ? mapping::kPadColumns : 0;
	showLeds(out);
	paintWindow(out, panel);
	return out;
}

Output Core::tick(double now, front_panel::FrontPanel& panel) {
	Output out;
	if (heldArrow_ == 0) {
		return out;
	}
	if (repeatAt_ < 0) {
		repeatAt_ = now + kArrowRepeatDelay;
	}
	else if (now >= repeatAt_) {
		repeatAt_ = now + kArrowRepeatEvery;
		moveWindow(heldArrow_ == mapping::kWindowRightCC, out, panel);
	}
	return out;
}

MidiMessage Core::padColorMessage(front_panel::Mirror const& shown, int x, int y) const {
	auto const c = shown.pad({x, y});
	return {kNoteOn, uint8_t(mapping::kFirstPadNote + y * mapping::kPadColumns + x - windowLeft_),
	        mapping::paletteIndex(c.r, c.g, c.b)};
}

MidiMessage Core::sidebarColorMessage(front_panel::Mirror const& shown, int x, int y) const {
	auto const c = shown.pad({x, y});
	uint8_t const index = mapping::paletteIndex(c.r, c.g, c.b);
	return {kControlChange, mapping::sidebarCC({x, y}),
	        x == mapping::kAuditionColumn ? mapping::sceneValue(index, clipView()) : index};
}

Output Core::fromPanel(front_panel::Changes const& changes, front_panel::Mirror const& shown) {
	Output out;
	for (Pad const pad : changes.pads) {
		if (pad.x >= kMainGridColumns) {
			if (pad.x == mapping::kAuditionColumn) {
				auto const c = shown.pad(pad);
				sceneColor_[pad.y] = mapping::paletteIndex(c.r, c.g, c.b);
			}
			if (noteRepeat_->shows(mapping::sidebarCC({pad.x, pad.y}))) {
				continue;
			}
			out.toPush.push_back(sidebarColorMessage(shown, pad.x, pad.y));
		}
		else if (pad.x >= windowLeft_ && pad.x < windowLeft_ + mapping::kPadColumns) {
			out.toPush.push_back(padColorMessage(shown, pad.x, pad.y));
		}
	}
	for (auto const led : changes.leds) {
		if (auto cc = mapping::pushButtonFor(led)) {
			delugeLit_[*cc] = shown.led(led);
		}
	}
	noteRepeat_->refresh(out, shown, clipView());
	followView(out);
	showLeds(out);
	return out;
}

} // namespace surface
