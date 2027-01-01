#include "surface_core.h"
#include "note_repeat_page.h"
#include "push2_sysex.h"
#include "share_sync_request.h"
#include "surface_mapping.h"
#include <algorithm>
#include <iterator>
#include <utility>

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
constexpr size_t kReturn = 7; ///< hosted::haze::Control::level
constexpr size_t kModes = engine_status::Haze::kModes;

/// The return of the mode that plays is at OFF.
bool hazeOff(engine_status::Haze const& haze) {
	return haze.values[haze.mode % kModes][kReturn] == 0;
}
} // namespace

Core::Core(note_repeat::Repeater* repeater, std::optional<PushPalette::Colors> factoryColors)
    : noteRepeat_(std::make_unique<NoteRepeatPage>(repeater)), palette_(factoryColors) {
	std::fill(std::begin(pressedPad_), std::end(pressedPad_), kNotPressed);
	Output unsent;
	showLeds(unsent); // ledSent_ as start() would leave it, with nothing shown yet
}

Core::~Core() = default;

Output Core::start(front_panel::Mirror const& shown) {
	Output out;
	quantizeHeld_ = deleteHeld_ = duplicateHeld_ = false;
	drumKeysHeld_ = 0;
	padEaten_ = {};
	setupHeld_ = setupUsed_ = recordOwned_ = recordForwarded_ = browseEaten_ = browseForwarded_ = false; // a replug: nothing is held any more
	mixKeysHeld_.clear();
	muteHeld_ = soloHeld_ = false;
	convert_ = Convert::up;
	blank(out);
	for (int y = 0; y < kDelugeRows; y++) {
		for (int x = windowLeft_; x < windowLeft_ + mapping::kPadColumns; x++) {
			out.toPush.push_back(padColorMessage(shown, x, y));
		}
	}
	for (int y = 0; y < kDelugeRows; y++) {
		out.toPush.push_back(sidebarColorMessage(shown, mapping::kAuditionColumn, y));
	}
	showUpperKeys(out, shown);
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
	show(strip_.start(inNoteView()), out);
	palette_.start(out.sysexToPush);
	// The button LEDs last: Play's and Record's dims depend on whether the palette is set, which it isn't until it has
	// been read. blank() put every one out, so each that shows something is sent.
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
	if (export_.isOpen() && mapping::isLowerKey(cc)) {
		return export_.lights()[size_t(cc - mapping::kFirstLowerRowCC)];
	}
	if (loadAsks_ && mapping::isLowerKey(cc)) {
		// The question's three choices, each over two keys: the one Master would press bright
		int const column = cc - mapping::kFirstLowerRowCC;
		return column % 3 == 2 ? mapping::kLedOff : column / 3 == loadChosen_ ? mapping::kKeyOn : mapping::kKeyDim;
	}
	auto const lit = [this, cc](bool on) { return on ? mapping::litValue(cc) : mapping::dimValue(cc, palette_.set()); };
	bool const atLeft = windowLeft_ == 0;
	// The arrows and Page never go bright: dim where they can move, off where they can't
	auto const scroll = [](bool can) { return can ? mapping::kLedDim : mapping::kLedOff; };
	if (lowerKeysTracks() && mapping::isLowerKey(cc)) {
		return mixKeyValue(cc);
	}
	if (devicePage_ && cc == mapping::kDeviceCC) {
		// Its own state, but AFFECT ENTIRE's while Shift is held (docs/ux/push-device-page.md section 6)
		bool const shift =
		    std::ranges::find(heldButtons_, *mapping::delugeButtonFor(mapping::kShiftCC)) != heldButtons_.end();
		return lit(shift ? delugeLit_[cc] : deviceShown_);
	}
	if ((cc == mapping::kDeleteCC && !deviceShown_) || cc == mapping::kDuplicateCC) { // For Session's clips
		bool const held = cc == mapping::kDeleteCC ? deleteHeld_ : duplicateHeld_;
		return held ? mapping::litValue(cc) : delugeLit_[mapping::kSessionCC] ? mapping::kLedDim : mapping::kLedOff;
	}
	if (devicePage_ && cc == mapping::kDeleteCC) {
		return !deviceShown_ ? mapping::kLedOff
		       : deleteHeld_ ? mapping::litValue(cc)
		       : hazeShown() ? (hazeResettable() ? mapping::kLedDim : mapping::kLedOff)
		       : songShown() ? (songPage() == 0 && songSet_ ? mapping::kLedDim : mapping::kLedOff)
		       : deviceEngine_ == 0 ? mapping::kLedOff
		       // With the drums on the keys, for anything on any page: the drum's own key puts all of it back
		       : drumKeys() ? (deviceResettable_ != 0 ? mapping::kLedDim : mapping::kLedOff)
		       : (deviceResettable_ >> devicePage() & 1) != 0 ? mapping::kLedDim : mapping::kLedOff;
	}
	switch (cc) {
	case mapping::kQuantizeCC:
		return quantizeHeld_ ? mapping::litValue(cc) : clipView() ? mapping::kLedDim : mapping::kLedOff;
	case mapping::kConvertCC:
		// docs/ux/push-haze.md section 5: the first that holds
		if (!songThere_) {
			return mapping::kLedOff;
		}
		if (frozen_ && convert_ == Convert::froze) {
			return mapping::kLedOn;
		}
		if (frozen_) {
			bool const bright = !freezeStays_ || int((now_ - blinkSince_) / kBlinkSeconds) % 2 == 0;
			return bright ? mapping::kLedOn : mapping::kLedDim;
		}
		if (shiftHeld()) {
			return hazeShown() ? mapping::kLedOn : mapping::kLedDim;
		}
		return haze_.sends && !hazeOff(haze_) ? mapping::kLedDim : mapping::kLedOff;
	case mapping::kMixCC:
		return lit(mixShown_);
	case mapping::kMuteCC:
	case mapping::kSoloCC:
		return mixKeyValue(cc);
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

std::array<bool, 8> Core::lowerKeysLit() const {
	std::array<bool, 8> lit{};
	for (size_t i = 0; i < lit.size(); i++) {
		uint8_t const cc = uint8_t(mapping::kFirstLowerRowCC + i);
		lit[i] = !lowerKeysTracks() && ledValue(cc) == mapping::litValue(cc);
	}
	return lit;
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
	constexpr uint8_t kHostCCs[] = {mapping::kDeleteCC, mapping::kDuplicateCC, mapping::kQuantizeCC, mapping::kConvertCC, mapping::kMixCC, mapping::kMuteCC, mapping::kSoloCC, mapping::kWindowLeftCC, mapping::kWindowRightCC,
	                                mapping::kPageLeftCC, mapping::kPageRightCC};
	for (uint8_t const cc : kHostCCs) {
		showLed(cc, out);
	}
}

std::optional<command_path::SwitchTrack::What> Core::switching() const {
	using What = command_path::SwitchTrack::What;
	if (soloHeld_) {
		return What::solo;
	}
	return muteHeld_ || muteLatched_ ? std::optional(What::mute) : std::nullopt;
}

namespace {
/// What an upper key of the Mix page has the encoders turn, if anything.
std::optional<command_path::Param> mixParamOf(uint8_t cc) {
	using command_path::Param;
	return cc == mapping::kMixVolumeCC ? std::optional(Param::volume)
	       : cc == mapping::kMixPanCC  ? std::optional(Param::pan)
	       : cc == mapping::kHazeCC    ? std::optional(Param::haze)
	                                   : std::nullopt;
}
} // namespace

uint8_t Core::mixKeyValue(uint8_t cc) const {
	if (cc == mapping::kMuteCC) {
		uint8_t const on = palette_.set() ? mapping::kMuteOn : mapping::kKeyOn;
		// Or a tap would take the selected track's mute back
		bool const muted = selected_.there && selected_.muted && !selected_.soloed;
		return muteHeld_ || muteLatched_ || muted ? on : mapping::kKeyDim;
	}
	if (cc == mapping::kSoloCC) {
		return soloHeld_ || (selected_.there && selected_.soloed) ? mapping::kSoloOn : mapping::kKeyDim;
	}
	if (mapping::isUpperKey(cc)) {
		if (hazeShown()) { // Its modes, but over the drums' shares; SONG or BACK; and a kit's drums
			int const mode = cc - mapping::kFirstUpperRowCC;
			return cc == mapping::kSongCC        ? mapping::kKeyDim
			       : cc == mapping::kMoreDrumsCC ? (drumsListed_ == 0 ? mapping::kLedOff
			                                        : hazeDrums_      ? mapping::kKeyOn
			                                                          : mapping::kKeyDim)
			       : hazeDrums_ || mode >= int(kModes) ? mapping::kLedOff
			       : mode == haze_.mode                ? mapping::kKeyOn
			                                           : mapping::kKeyDim;
		}
		if (cc == mapping::kSongCC && frozen_) { // FROZEN: to HAZE's page
			return mapping::kKeyOn;
		}
		if (cc == mapping::kMoreDrumsCC && drumKeys() && drumCount_ > 8) {
			return mapping::kKeyDim;
		}
		if (cc == mapping::kSongCC && deviceShown_) {
			return !songThere_ ? mapping::kLedOff : songShown() ? mapping::kKeyOn : mapping::kKeyDim;
		}
		if (songShown()) { // COMP, outside a clip's view KNOBS, and the way to HAZE's page
			if (cc == mapping::kHazeCC) {
				return mapping::kKeyDim;
			}
			int const page = cc - mapping::kFirstUpperRowCC;
			return page > (songClipView_ ? 0 : 1) ? mapping::kLedOff
			       : page == songPage()           ? mapping::kKeyOn
			                                      : mapping::kKeyDim;
		}
		if (deviceShown_) { // The pages of a synth that has settings: the one shown bright. The rest dark, and do nothing
			int const page = cc - mapping::kFirstUpperRowCC;
			return deviceEngine_ == 0 || devicePages_ == 0 || page > devicePages_ ? mapping::kLedOff
			       : page == devicePage()                                        ? mapping::kKeyOn
			                                                                     : mapping::kKeyDim;
		}
		auto const turns = mixParamOf(cc);
		return !turns ? mapping::kLedOff : *turns == mixParam_ ? mapping::kKeyOn : mapping::kKeyDim;
	}
	// A third of the color is dim, and never none: paletteIndex()'s lowest level is from 20 on
	auto const colored = [](front_panel::Rgb const& color, bool bright) {
		auto const level = [bright](uint8_t c) { return uint8_t(bright ? c : c / 3); };
		return mapping::paletteIndex(level(color.r), level(color.g), level(color.b));
	};
	if (drumKeys()) {
		int const drum = firstDrum_ + cc - mapping::kFirstLowerRowCC;
		return drum >= drumsHere() || !selectable_ ? mapping::kLedOff : colored(selected_.color, drum == drumSelected_);
	}
	TrackKey const& track = tracks_[size_t(windowLeft_ + cc - mapping::kFirstLowerRowCC)];
	auto const switches = switching();
	if (!track.there || (!switches && !selectable_)) {
		return mapping::kLedOff;
	}
	bool const bright = !switches                                             ? track.selected
	                    : *switches == command_path::SwitchTrack::What::solo ? track.soloed
	                                                                         : !track.muted;
	return colored(track.color, bright);
}

std::array<uint8_t, 8> Core::upperKeyValues() const {
	std::array<uint8_t, 8> values{};
	for (size_t i = 0; i < values.size() && keysShown(); i++) {
		values[i] = mixKeyValue(uint8_t(mapping::kFirstUpperRowCC + i));
	}
	if (exportKey()) {
		values[7] = mapping::kKeyDim; // EXPORT
	}
	return values;
}

void Core::drumKey(int key, front_panel::FrontPanel& panel) {
	int const drum = firstDrum_ + key;
	if (deleteHeld_ && hazeShown()) {
		return; // Its share is put back by its encoder, and the rest of the drum isn't this page's
	}
	if (deleteHeld_) { // The drum's own key puts all of it back; the others do nothing
		if (drum == drumSelected_ && deviceEngine_ != 0 && deviceResettable_ != 0) {
			panel.command(command_path::ResetDrum{.track = deviceTrack_, .engine = deviceEngine_});
		}
		return;
	}
	drumKeysHeld_ |= uint8_t(1u << key);
	panel.command(command_path::SelectDrum{.track = deviceTrack_, .drum = drum, .key = key});
}

Output Core::drums(int count, int selected, int listed) {
	Output out;
	listed = listed < 0 ? count : listed;
	if (count == drumCount_ && listed == drumsListed_ && selected == drumSelected_ && drumTrack_ == deviceTrack_) {
		return out;
	}
	auto const upper = upperKeyValues();
	drumCount_ = count;
	drumsListed_ = listed;
	hazeDrums_ = hazeDrums_ && listed > 0; // Another track, and no kit
	bool const follow = selected != drumSelected_ || drumTrack_ != deviceTrack_ || firstDrum_ >= drumsHere();
	drumSelected_ = selected;
	drumTrack_ = deviceTrack_;
	if (follow) {
		firstDrum_ = eightOfSelected();
	}
	showUpperKeysIfNew(upper, out);
	showLeds(out);
	return out;
}

void Core::showUpperKeysIfNew(std::array<uint8_t, 8> const& before, Output& out) const {
	auto const now = upperKeyValues();
	for (size_t i = 0; now != before && keysShown() && i < now.size(); i++) {
		out.toPush.push_back({kControlChange, uint8_t(mapping::kFirstUpperRowCC + i), now[i]});
	}
}

Output Core::song(bool there, bool clipView, bool set) {
	Output out;
	if (there == songThere_ && clipView == songClipView_ && set == songSet_) {
		return out;
	}
	auto const upper = upperKeyValues();
	bool const was = songShown();
	songThere_ = there;
	songClipView_ = clipView;
	songSet_ = set;
	if (songShown() != was) {
		resetByTouch_ = touched_; // As when the track changes: a resting finger is on something else now
	}
	showUpperKeysIfNew(upper, out);
	showLeds(out);
	return out;
}

Output Core::haze(engine_status::Haze const& said) {
	Output out;
	auto const upper = upperKeyValues();
	bool const newSong = said.songNumber != haze_.songNumber;
	haze_ = said;
	if (newSong) { // It has none of the last one's freeze, and the way back was the last one's
		before_.reset();
		freezeAskedAt_ = -1;
	}
	if (frozen_ == said.frozen || freezeAskedAt_ < 0 || now_ - freezeAskedAt_ >= kFreezeSaid) {
		frozen_ = said.frozen;
		freezeAskedAt_ = -1;
	}
	showUpperKeysIfNew(upper, out);
	showLeds(out);
	return out;
}

bool Core::hazeResettable() const {
	if (hazeDrums_) {
		return !std::ranges::equal(haze_.shares, haze_.loadedShares);
	}
	size_t const mode = haze_.mode % kModes;
	return !std::ranges::equal(haze_.values[mode], haze_.loaded[mode]);
}

int Core::shareAt(int encoder) const {
	int const drum = firstDrum_ + encoder;
	return drum < drumsListed_ && haze_.shares[drum] != engine_status::Haze::kNoShare ? drum : -1;
}

void Core::freeze(bool on, front_panel::FrontPanel& panel) {
	panel.command(command_path::FreezeHaze{on});
	// With nothing to hold the engine says why, and nothing is frozen
	frozen_ = on && haze_.sends && !hazeOff(haze_);
	freezeAskedAt_ = now_;
}

void Core::convert(bool on, front_panel::FrontPanel& panel) {
	if (!on) {
		if (std::exchange(convert_, Convert::up) == Convert::froze && !freezeTap()) {
			freeze(false, panel); // Whatever has changed since: the page, the view or the song
		}
		return;
	}
	convert_ = Convert::other;
	if (shiftHeld()) {
		panel.command(command_path::ShiftUsed{});
		if (deviceShown_ && hazePage_) {
			goBack();
		}
		else {
			openHaze(false);
		}
	}
	else if (frozen_) {
		freeze(false, panel);
	}
	else if (songThere_) {
		convert_ = Convert::froze;
		frozeAt_ = now_;
		freezeTap_ = true;
		freeze(true, panel);
	}
}

void Core::openHaze(bool byKey) {
	Before const before{.mix = mixShown_,
	                    .device = deviceShown_,
	                    .param = mixParam_,
	                    .page = devicePageWanted_,
	                    .songAsked = songAsked_,
	                    .songPage = songPage_,
	                    .track = deviceTrack_,
	                    .firstDrum = firstDrum_};
	deviceBack_ = Back::no;
	showMix(false);
	showDevice(true);
	before_ = before;
	hazePage_ = true;
	hazeByKey_ = byKey;
	mapOpen_ = false;
	muteLatched_ = false; // As when any page changes
	tap_.reset();
	resetByTouch_ = touched_; // A resting finger is on something else now
}

void Core::leaveHaze() {
	hazePage_ = hazeDrums_ = hazeByKey_ = false;
	before_.reset();
}

void Core::goBack() {
	Before const before = before_.value_or(Before{});
	leaveHaze();
	muteLatched_ = false;
	tap_.reset();
	if (!before.device) {
		showDevice(false);
		showMix(before.mix);
		mixParam_ = before.param;
		return;
	}
	devicePageWanted_ = before.page;
	songAsked_ = before.songAsked;
	songPage_ = before.songPage;
	firstDrum_ = before.track == deviceTrack_ && before.firstDrum < drumCount_ ? before.firstDrum : eightOfSelected();
	deviceSaysAtTurn_ = true;
	resetByTouch_ = touched_;
}

void Core::showUpperKeys(Output& out, front_panel::Mirror const& shown) const {
	for (int y = 0; y < kDelugeRows; y++) {
		uint8_t const cc = mapping::sidebarCC({mapping::kMuteColumn, y});
		out.toPush.push_back(keysShown() ? MidiMessage{kControlChange, cc, mixKeyValue(cc)}
		                               : sidebarColorMessage(shown, mapping::kMuteColumn, y));
	}
}

void Core::switchKey(uint8_t cc, bool on, bool shift, front_panel::FrontPanel& panel) {
	using command_path::SwitchTrack;
	bool const mute = cc == mapping::kMuteCC;
	bool& held = mute ? muteHeld_ : soloHeld_;
	auto const what = mute ? SwitchTrack::What::mute : SwitchTrack::What::solo;
	if (!on) {
		if (std::exchange(held, false) && tap_ == what) {
			tap_.reset();
			if (selected_.there && panel.song() == tapSong_) {
				panel.command(SwitchTrack{.window = 0, .strip = SwitchTrack::kSelected, .what = what});
			}
		}
		return;
	}
	bool const alone = !muteHeld_ && !soloHeld_; // Both at once is no tap of either
	tap_.reset();
	if (mute && (muteLatched_ || shift)) {
		muteLatched_ = !muteLatched_; // Pressed again it ends the latch, and is no hold
		latchSong_ = panel.song();
		muteHeld_ = false;
		return;
	}
	held = true;
	if (alone) {
		tap_ = what;
		tapSong_ = panel.song();
		tapSince_ = -1; // The next tick() starts the clock
	}
}

SwitchHold Core::switchHold() const {
	return {.what = switching(), .latched = muteLatched_ && !soloHeld_, .tap = tap_.has_value() && selected_.there};
}

Output Core::selected(TrackKey const& track) {
	Output out;
	if (track != selected_) {
		selected_ = track;
		showLeds(out);
	}
	return out;
}

bool Core::mixKey(uint8_t cc, bool on, front_panel::FrontPanel& panel) {
	bool const switches = cc == mapping::kMuteCC || cc == mapping::kSoloCC;
	if (!on) {
		if (switches) {
			switchKey(cc, false, false, panel);
		}
		if (uint8_t const bit = mapping::isLowerKey(cc) ? uint8_t(1u << (cc - mapping::kFirstLowerRowCC)) : 0;
		    (drumKeysHeld_ & bit) != 0) {
			drumKeysHeld_ &= uint8_t(~bit);
			panel.command(command_path::LetGoDrum{cc - mapping::kFirstLowerRowCC});
		}
		// Else pressed before the page came, or before Mute or Solo: the Deluge's
		return std::erase(mixKeysHeld_, cc) != 0 || switches;
	}
	if (!switches && !(mapping::isUpperKey(cc) && keysShown()) && !(mapping::isLowerKey(cc) && lowerKeysTracks())) {
		return false;
	}
	mixKeysHeld_.push_back(cc);
	bool const shift =
	    std::ranges::find(heldButtons_, *mapping::delugeButtonFor(mapping::kShiftCC)) != heldButtons_.end();
	if (shift) {
		panel.command(command_path::ShiftUsed{});
	}
	if (mapping::isLowerKey(cc)) {
		tap_.reset(); // Even by one that is dark: the hand went for a key
	}
	if (switches) {
		switchKey(cc, true, shift, panel);
	}
	else if (hazeShown() && mapping::isUpperKey(cc)) {
		if (mixKeyValue(cc) == mapping::kLedOff) {
			return true;
		}
		if (cc == mapping::kSongCC && hazeByKey_) {
			goBack();
		}
		else if (cc == mapping::kSongCC) { // The song's other pages, the one last shown
			leaveHaze();
			songAsked_ = true;
			songPage_ = songPageLast_;
			resetByTouch_ = touched_;
		}
		else if (cc == mapping::kMoreDrumsCC) { // The drums' shares, eight at a time, then HAZE's own eight again
			bool const more = hazeDrums_ && firstDrum_ + 8 < drumsListed_;
			firstDrum_ = more ? firstDrum_ + 8 : 0;
			hazeDrums_ = more || !hazeDrums_;
		}
		else {
			panel.command(command_path::ChooseHaze{cc - mapping::kFirstUpperRowCC});
		}
	}
	else if (cc == mapping::kSongCC && frozen_ && keysShown()) {
		openHaze(true);
	}
	else if (cc == mapping::kHazeCC && songShown()) {
		openHaze(false);
	}
	else if (mixShown_ && mixParamOf(cc)) {
		mixParam_ = *mixParamOf(cc);
	}
	else if (cc == mapping::kSongCC && deviceShown_) {
		// To the song, and back to the sound. Where the song shows by itself there is none to go to
		if (songThere_ && !(songShown() && songByItself())) {
			songAsked_ = !songAsked_;
			mapOpen_ = false;
			resetByTouch_ = touched_;
		}
	}
	else if (songShown() && mapping::isUpperKey(cc)) {
		if (mixKeyValue(cc) != mapping::kLedOff) {
			songPage_ = songPageLast_ = cc - mapping::kFirstUpperRowCC;
		}
	}
	else if (cc == mapping::kMoreDrumsCC && deviceShown_) {
		if (mixKeyValue(cc) != mapping::kLedOff) { // The next eight, and after the last the first
			firstDrum_ = firstDrum_ + 8 < drumCount_ ? firstDrum_ + 8 : 0;
		}
	}
	else if (deviceShown_ && mapping::isUpperKey(cc)) {
		// A page of a synth with settings (docs/ux/push-device-page-2.md section 2). Pressed again, the page says once
		// more whose its turns are
		if (mixKeyValue(cc) != mapping::kLedOff) {
			devicePageWanted_ = uint8_t(cc - mapping::kFirstUpperRowCC);
			deviceSaid_++;
			deviceSaysAtTurn_ = false;
			mapOpen_ = false;
		}
	}
	else if (mapping::isLowerKey(cc) && mixKeyValue(cc) != mapping::kLedOff) {
		int const strip = cc - mapping::kFirstLowerRowCC;
		if (drumKeys()) {
			drumKey(strip, panel);
		}
		else if (auto const what = switching()) {
			panel.command(command_path::SwitchTrack{.window = windowLeft_, .strip = strip, .what = *what, .seen = seenIn(strip)});
		}
		else {
			panel.command(command_path::SelectTrack{.window = windowLeft_, .strip = strip, .seen = seenIn(strip)});
			// The song was asked for, or HAZE: that track's sound now, the selected one's too
			if (std::exchange(songAsked_, false) || hazePage_) {
				resetByTouch_ = touched_;
				firstDrum_ = hazePage_ ? eightOfSelected() : firstDrum_;
				leaveHaze();
			}
		}
	}
	return true;
}

Output Core::tracks(TrackKeys const& tracks) {
	Output out;
	if (tracks != tracks_) {
		tracks_ = tracks;
		showLeds(out);
	}
	return out;
}

Output Core::selectable(bool can) {
	Output out;
	if (can != selectable_) {
		selectable_ = can;
		showLeds(out);
	}
	return out;
}

Output Core::scrollable(scroll_command::Possible possible) {
	Output out;
	possible_ = possible;
	showLeds(out);
	return out;
}

Output Core::stop(front_panel::FrontPanel& panel) {
	Output out;
	heldArrow_ = 0;
	noteRepeat_->stop();
	stripHeld_.clear(); // The strip's default mode goes back below
	palette_.stop(out.sysexToPush);
	auto const strip = strip_.stop();
	play(strip, panel);
	show(strip, out);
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
		show(strip_.place(place), out);
		for (int y = 0; wasClipView != clipView() && y < kDelugeRows; y++) { // the black audition squares, dim or off
			uint8_t const cc = mapping::sidebarCC({mapping::kAuditionColumn, y});
			if (sceneColor_[y] == 0 && !noteRepeat_->shows(cc)) {
				out.toPush.push_back({kControlChange, cc, mapping::sceneValue(0, clipView())});
			}
		}
		showLed(mapping::kQuantizeCC, out);
	}
	return out;
}

bool Core::inNoteView() const {
	return noteRepeat_->inNoteView();
}

void Core::followView(Output& out, front_panel::FrontPanel& panel) {
	auto const effect = strip_.view(inNoteView());
	play(effect, panel);
	show(effect, out);
}

void Core::play(TouchStrip::Effect const& effect, front_panel::FrontPanel& panel) {
	if (effect.rows != 0) {
		panel.turn(DelugeEncoder::SCROLL_Y, effect.rows);
	}
	if (effect.bend) {
		panel.command(command_path::Bend{*effect.bend});
	}
}

void Core::show(TouchStrip::Effect const& effect, Output& out) {
	for (auto const& message : effect.sysex) {
		if (palette_.awaited() == 0) {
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
	setupShift_ = helpShown_ = false;
	setupHeld_ = setupUsed_ = recordOwned_ = recordForwarded_ = browseEaten_ = browseForwarded_ = false;
	auto const strip = strip_.touched(false);
	play(strip, panel);
	show(strip, out);
	for (auto& pressed : pressedPad_) {
		if (pressed != kNotPressed && !noteRepeat_->release(pressed, panel)) {
			panel.release(pressed);
		}
		pressed = kNotPressed;
	}
	if (affectHeld_) {
		panel.release(*mapping::delugeButtonFor(mapping::kDeviceCC));
		affectHeld_ = false;
	}
	if (shiftLifted_) { // The Deluge let it go already
		std::erase(heldButtons_, *mapping::delugeButtonFor(mapping::kShiftCC));
		shiftLifted_ = false;
	}
	for (auto const& button : heldButtons_) {
		panel.release(button);
	}
	heldButtons_.clear();
	deviceHeld_ = deleteHeld_ = duplicateHeld_ = false;
	if (std::exchange(convert_, Convert::up) == Convert::froze) {
		freeze(false, panel); // Its release won't come. One that a tap keeps stays
	}
	padEaten_ = {};
	if (std::exchange(quantizeHeld_, false)) {
		panel.command(command_path::Quantize{.what = command_path::Quantize::What::letGo});
	}
	touched_ = resetByTouch_ = 0;
	masterTouched_ = false;
	masterGrip_++;
	for (auto const& pad : heldSidebar_) {
		panel.release(pad);
	}
	heldSidebar_.clear();
	for (int key = 0; key < 8; key++) {
		if ((drumKeysHeld_ >> key & 1) != 0) {
			panel.command(command_path::LetGoDrum{key});
		}
	}
	drumKeysHeld_ = 0;
	mixKeysHeld_.clear();
	loadTook_.clear(); // no release will come for them
	exportTook_.clear();
	newHeld_ = newWaits_ = false; // New was let go with the held buttons, a release held back too
	newReleaseAt_ = -1;
	muteHeld_ = soloHeld_ = false;
	tap_.reset();
	heldArrow_ = 0;
	std::fill(std::begin(encoderSteps_), std::end(encoderSteps_), 0); // no half a detent is kept for the next turn
	showLeds(out); // a button lit while held, dim again
	return out;
}

Output Core::retryPaletteRead() {
	Output out;
	if (palette_.retry(out.sysexToPush)) {
		sendStripHeld(out);
	}
	return out;
}

Output Core::fromPushSysex(std::span<const uint8_t> message) {
	Output out;
	if (palette_.fromPush(message, out.sysexToPush)) {
		sendStripHeld(out);
		showLeds(out); // Play and Record, if dim: their own hue now
	}
	return out;
}

void Core::showMix(bool shown) {
	if (shown != mixShown_) {
		for (int i = 0; i < mapping::kTrackEncoders; i++) {
			if (auto encoder = mapping::delugeEncoderFor(uint8_t(mapping::kFirstTrackEncoderCC + i))) {
				encoderSteps_[int(*encoder)] = 0;
			}
		}
		mixParam_ = command_path::Param::volume;
		muteLatched_ = false; // What is held stays held, but is no tap any more
		tap_.reset();
	}
	mixShown_ = shown;
}

void Core::showDevice(bool shown) {
	if (shown != deviceShown_) {
		for (int i = 0; i < mapping::kTrackEncoders; i++) {
			if (auto encoder = mapping::delugeEncoderFor(uint8_t(mapping::kFirstTrackEncoderCC + i))) {
				encoderSteps_[int(*encoder)] = 0;
			}
		}
		muteLatched_ = false; // What is held stays held, but is no tap any more
		tap_.reset();
		deleteHeld_ = false; // Held for a clip it isn't the page's, nor the other way round
		clipButtonUsed_ = true;
		resetByTouch_ = 0;
		devicePageWanted_ = 0; // Device opens the page on MAIN
		songAsked_ = false;
		songPage_ = 0;
		leaveHaze();
		firstDrum_ = eightOfSelected();
		deviceSaysAtTurn_ = true;
		mapOpen_ = false;
	}
	deviceShown_ = shown;
}

bool Core::shiftHeld() const {
	return std::ranges::find(heldButtons_, *mapping::delugeButtonFor(mapping::kShiftCC)) != heldButtons_.end();
}

Output Core::device(int track, uint8_t engine, uint8_t resettable, bool menu, uint8_t pages, uint32_t sound,
                    bool map) {
	Output out;
	if (deviceBack_ == Back::asked) {
		if (menu) {
			deviceBack_ = Back::open;
		}
		else if (--browserWait_ <= 0) {
			deviceBack_ = Back::no; // Browse opened nothing
		}
	}
	else if (deviceBack_ == Back::open && !menu) {
		// The browser has closed: the page again, with its keys and lights
		deviceBack_ = Back::no;
		if (!keysShown()) {
			showDevice(true);
			for (int y = 0; y < kDelugeRows; y++) {
				uint8_t const cc = mapping::sidebarCC({mapping::kMuteColumn, y});
				out.toPush.push_back(MidiMessage{kControlChange, cc, mixKeyValue(cc)});
			}
			showLeds(out);
		}
	}
	int const pageWas = devicePage();
	bool const songWas = songShown();
	auto const upper = upperKeyValues();
	if (track != deviceTrack_ || engine != deviceEngine_ || sound != deviceSound_) {
		resetByTouch_ = touched_; // A finger resting through a track change puts nothing back, and turns nothing by mistake
		deviceTrack_ = track;
		deviceEngine_ = engine;
		deviceSound_ = sound;
		deviceSaysAtTurn_ = true;
		mapOpen_ = false;
	}
	deviceMap_ = map;
	bool leds = resettable != deviceResettable_ || pages != devicePages_;
	deviceResettable_ = resettable;
	devicePages_ = pages;
	leds = leds || devicePage() != pageWas || songShown() != songWas;
	showUpperKeysIfNew(upper, out); // The pages' keys: another synth has other pages, or none
	if (leds) {
		showLeds(out);
	}
	return out;
}

bool Core::deviceButton(bool on, front_panel::FrontPanel& panel) {
	auto const shiftButton = *mapping::delugeButtonFor(mapping::kShiftCC);
	auto const affectEntire = *mapping::delugeButtonFor(mapping::kDeviceCC);
	if (!on) {
		if (affectHeld_) {
			// To the function that took the press, whatever Shift has done meanwhile
			affectHeld_ = false;
			panel.release(affectEntire);
			if (shiftLifted_) { // Still held on the Push: the Deluge's again, and still no tap
				shiftLifted_ = false;
				panel.press(shiftButton);
				panel.command(command_path::ShiftUsed{});
			}
			return true;
		}
		bool const was = deviceHeld_;
		deviceHeld_ = false;
		return was; // Else pressed before the page was enabled: the Deluge's
	}
	if (std::ranges::find(heldButtons_, shiftButton) != heldButtons_.end() && !shiftLifted_) {
		// AFFECT ENTIRE, on the page and off it. The Deluge must not see Shift with it, and Shift, used, must not latch
		panel.command(command_path::ShiftUsed{});
		panel.release(shiftButton);
		shiftLifted_ = true;
		affectHeld_ = true;
		panel.press(affectEntire);
		return true;
	}
	deviceHeld_ = true;
	deviceBack_ = Back::no;
	bool const show = !deviceShown_;
	showMix(false);
	showDevice(show);
	return true;
}

void Core::touch(int encoder, bool on, front_panel::FrontPanel& panel) {
	uint8_t const bit = uint8_t(1u << encoder);
	if (!on) {
		touched_ &= uint8_t(~bit);
		resetByTouch_ &= uint8_t(~bit);
		mapOpen_ = mapOpen_ && encoder != 0;
		return;
	}
	touched_ |= bit;
	if (!keysShown()) {
		return;
	}
	// The turns that follow are an undo step of their own (command_path::NewEdit)
	panel.command(command_path::NewEdit{});
	if (hazeShown()) {
		if (deleteHeld_ && !hazeDrums_) {
			resetByTouch_ |= bit;
			panel.command(command_path::ResetHaze{encoder});
		}
		else if (int const drum = shareAt(encoder); deleteHeld_ && drum >= 0) {
			resetByTouch_ |= bit;
			panel.command(command_path::ResetShare{.track = deviceTrack_, .drum = haze_.drums[drum]});
		}
		return;
	}
	if (songShown()) {
		if (deleteHeld_ && songPage() == 0 && encoder < kSongControls) {
			resetByTouch_ |= bit;
			panel.command(command_path::ResetSong{command_path::SongControl(encoder)});
		}
		return;
	}
	if (deviceShown_ && deleteHeld_ && deviceEngine_ != 0) {
		resetByTouch_ |= bit;
		panel.command(command_path::ResetHosted{
		    .track = deviceTrack_, .engine = deviceEngine_, .control = encoder, .page = devicePage()});
	}
}

void Core::clipButton(uint8_t cc, bool on, front_panel::FrontPanel& panel) {
	bool const isDelete = cc == mapping::kDeleteCC;
	(isDelete ? deleteHeld_ : duplicateHeld_) = on;
	if (on) {
		clipButtonUsed_ = isDelete && deviceShown_; // There it is the page's
		duplicateHold_ += isDelete ? 0 : 1;
	}
	else if (!std::exchange(clipButtonUsed_, true)) {
		panel.command(command_path::DeleteClip{command_path::kNoRow}); // Tapped: says what to do, the same for both
	}
}

bool Core::clipPad(int pad, bool on, front_panel::FrontPanel& panel) {
	if (!on) {
		return std::exchange(padEaten_[size_t(pad)], false);
	}
	if ((!duplicateHeld_ && (!deleteHeld_ || deviceShown_)) || pressedPad_[pad] != kNotPressed) {
		// The Deluge's, and so is its release: also of a pad it still holds, whose last release was lost on the way
		padEaten_[size_t(pad)] = false;
		return false;
	}
	int const row = pad / mapping::kPadColumns;
	padEaten_[size_t(pad)] = clipButtonUsed_ = true;
	if (!duplicateHeld_) {
		panel.command(command_path::DeleteClip{row});
	}
	else {
		panel.command(command_path::DuplicateClip{.row = row, .hold = duplicateHold_});
	}
	return true;
}

void Core::quantize(bool on, front_panel::FrontPanel& panel) {
	using command_path::Quantize;
	if (on) {
		auto const tempo = *mapping::delugeButtonFor(mapping::kMetronomeCC);
		quantizeHeld_ = true;
		quantizeUsed_ =
		    std::ranges::find(heldButtons_, *mapping::delugeButtonFor(mapping::kShiftCC)) != heldButtons_.end();
		if (quantizeUsed_) {
			panel.press(tempo);
			panel.release(tempo);
		}
	}
	else if (std::exchange(quantizeHeld_, false)) {
		panel.command(Quantize{.what = quantizeUsed_ ? Quantize::What::letGo : Quantize::What::tapped});
	}
}

Output Core::fromPush(MidiMessage message, front_panel::FrontPanel& panel) {
	bool const mixWas = keysShown();
	// Only a button changes a button LED: pads, pressure and the touch strip (notes, aftertouch, pitch bend) never do,
	// so their streams cost no LED walk.
	bool const button = (message.status & 0xF0) == kControlChange;
	auto const upperWas = button ? upperKeyValues() : std::array<uint8_t, 8>{};
	bool const heldWas = anythingHeld();
	Output out = played(message, panel);
	if (heldWas || anythingHeld()) {
		heldSinceTold_ = true;
		nothingHeldSince_ = -1;
	}
	if (keysShown() != mixWas || (button && upperKeyValues() != upperWas)) {
		showUpperKeys(out, panel.mirror());
	}
	if (button) {
		showLeds(out);
	}
	return out;
}

Output Core::loadQuestion(bool asks, int first, bool failed) {
	Output out;
	if (asks == loadAsks_ && (!asks || (first == loadFirst_ && failed == loadFailed_))) {
		return out;
	}
	// It opens, or a save has failed: the hand may still be moving, so it starts again
	loadAsks_ = asks;
	loadFirst_ = first;
	loadFailed_ = failed;
	loadChosen_ = std::clamp(first, 0, 2);
	loadAskedAt_ = masterTurnedAt_ = now_;
	masterFree_ = false;
	masterSteps_ = 0;
	loadAnsweredAt_ = -1;
	if (asks) {
		// What was under way in the hands: a tap of Mute, Solo, Delete or Duplicate, and a held arrow
		tap_.reset();
		freezeTap_ = false; // A freeze that is held ends with the hold
		clipButtonUsed_ = true;
		heldArrow_ = 0;
	}
	showLeds(out);
	return out;
}

bool Core::questionTook(MidiMessage message, front_panel::FrontPanel& panel) {
	uint8_t const type = message.status & 0xF0;
	bool const note = type == kNoteOn || type == kNoteOff;
	if (!note && type != kControlChange) {
		return false; // pressure and the touch strip: of nothing that is held, or the strip's own
	}
	bool const on = type == kNoteOn ? message.data2 != 0 : type == kControlChange && message.data2 != 0;
	bool const encoder = type == kControlChange && (mapping::delugeEncoderFor(message.data1).has_value()
	                                                || message.data1 == mapping::kMasterCC
	                                                || (message.data1 >= mapping::kFirstTrackEncoderCC
	                                                    && message.data1 < mapping::kFirstTrackEncoderCC
	                                                                           + mapping::kTrackEncoders));
	uint8_t const key = uint8_t(note ? message.data1 | 0x80 : message.data1);
	if (!encoder && !on) {
		// A release: the question's if it took the press, whether it still asks or not
		if (note && message.data1 == mapping::kMasterTouchNote && loadAsks_) {
			masterFree_ = true;
		}
		return std::erase(loadTook_, key) != 0;
	}
	if (!loadAsks_) {
		if (!encoder) {
			std::erase(loadTook_, key); // pressed again: the release of the question's press was lost on the way
		}
		return false;
	}
	bool const waits = loadAnsweredAt_ >= 0 && now_ - loadAnsweredAt_ < kAnswerWait;
	auto const answer = [&](int choice) {
		if (!waits) {
			loadAnsweredAt_ = now_;
			panel.command(command_path::AnswerLoad{.choice = uint8_t(choice)});
		}
	};
	if (encoder) {
		if (message.data1 != mapping::kMasterCC || waits) {
			return true;
		}
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		if (!masterFree_ && now_ - masterTurnedAt_ >= kMasterRest) {
			masterFree_ = true;
		}
		if (!masterFree_) {
			masterTurnedAt_ = now_;
			return true;
		}
		if ((masterSteps_ > 0 && steps < 0) || (masterSteps_ < 0 && steps > 0)) {
			masterSteps_ = 0;
		}
		masterSteps_ += steps;
		int const detents = masterSteps_ / kMasterStepsAChoice;
		masterSteps_ -= detents * kMasterStepsAChoice;
		loadChosen_ = std::clamp(loadChosen_ + detents, 0, 2); // the ends don't wrap
		return true;
	}
	loadTook_.push_back(key);
	if (note) {
		return true; // pads, and the encoders' touches
	}
	if (mapping::isLowerKey(message.data1)) {
		int const column = message.data1 - mapping::kFirstLowerRowCC;
		if (column % 3 != 2) { // each choice is over two keys, with a dark one between
			answer(column / 3);
		}
	}
	else if (message.data1 == mapping::kUndoCC) {
		answer(2);
	}
	else if (message.data1 == mapping::kMasterButtonCC && now_ - loadAskedAt_ >= kMasterPressAfter) {
		answer(loadChosen_);
	}
	return true;
}

void Core::sendExport(front_panel::FrontPanel& panel) {
	while (auto const asked = export_.take()) {
		using What = command_path::ExportPage::What;
		What const what = asked->kind == export_page::Command::Kind::start    ? What::start
		                  : asked->kind == export_page::Command::Kind::cancel ? What::cancel
		                                                                      : What::close;
		panel.command(command_path::ExportPage{.what = what, .tracks = uint8_t(asked->tracks), .stopsTheSong = asked->saidStop});
	}
}

void Core::openExport(front_panel::FrontPanel& panel) {
	// What was under way in the hands, as the load question
	tap_.reset();
	freezeTap_ = false;
	clipButtonUsed_ = true;
	heldArrow_ = 0;
	exportSteps_[0] = exportSteps_[1] = 0;
	exportOpening_ = true; // exportSeen() opens it
	panel.command(command_path::ExportPage{.what = command_path::ExportPage::What::open, .tracks = 0, .stopsTheSong = false});
}

Output Core::exportSeen(bool can, bool opened, export_page::Song const& song, export_job::State const& job, uint32_t refused,
                        front_panel::FrontPanel& panel) {
	Output out;
	auto const upper = upperKeyValues();
	exportCan_ = can;
	exportRecording_ = song.recording;
	export_.see(song, job, now_);
	if (exportOpening_ && opened) {
		exportOpening_ = false;
		export_.open(now_);
		export_.see(song, job, now_);
	}
	if (std::exchange(exportRefused_, refused) != refused) {
		export_.refused(now_);
	}
	sendExport(panel);
	showUpperKeysIfNew(upper, out);
	if (bool const open = export_.isOpen(); open != exportWasOpen_ || (open && export_.lights() != exportLights_)) {
		exportWasOpen_ = open;
		exportLights_ = open ? export_.lights() : std::array<uint8_t, 8>{};
		showLeds(out);
	}
	return out;
}

bool Core::exportTook(MidiMessage message, front_panel::FrontPanel& panel) {
	uint8_t const type = message.status & 0xF0;
	bool const note = type == kNoteOn || type == kNoteOff;
	if (!note && type != kControlChange) {
		return export_.isOpen(); // pressure and the touch strip: nothing plays under the page
	}
	uint8_t const cc = message.data1;
	bool const on = type == kNoteOn ? message.data2 != 0 : type == kControlChange && message.data2 != 0;
	bool const trackEncoder = !note && cc >= mapping::kFirstTrackEncoderCC
	                          && cc < mapping::kFirstTrackEncoderCC + mapping::kTrackEncoders;
	bool const encoder = !note && (mapping::delugeEncoderFor(cc).has_value() || cc == mapping::kMasterCC || trackEncoder);
	uint8_t const key = uint8_t(note ? cc | 0x80 : cc);
	// New, on its way to the Deluge's SAVE: when it was pressed, and its release held back once Record opened the page with it
	if (!note && cc == mapping::kNewCC && !encoder) {
		if (on) {
			newHeld_ = !export_.isOpen();
			newPressedAt_ = now_;
			newWaits_ = false;
			newReleaseAt_ = -1;
		}
		else if (std::exchange(newHeld_, false) && std::exchange(newWaits_, false)
		         && now_ - newPressedAt_ < kNewReleaseAfter) {
			newReleaseAt_ = newPressedAt_ + kNewReleaseAfter;
			return true; // tick() lets it go
		}
	}
	if (!encoder && !on) {
		if (export_.isOpen() && note && cc == mapping::kMasterTouchNote) {
			export_.letGoOfMaster();
		}
		if (export_.isOpen() && note && cc == mapping::kFirstTrackTouchNote) {
			export_.touch(0, false);
		}
		return std::erase(exportTook_, key) != 0; // the page's if it took the press, open still or not
	}
	if (!encoder) {
		std::erase(exportTook_, key); // pressed again: the release of the page's press was lost on the way
	}
	if (!export_.isOpen()) {
		// The ways in. Not without an exporter, nor with Shift or Setup held too, when both keys do what they do
		bool const byRecord = !note && cc == mapping::kRecordCC && newHeld_ && !setupHeld_ && !shiftHeld();
		bool const byKey = !note && cc == mapping::kFirstUpperRowCC + 7 && exportKey() && !switching() && !shiftHeld();
		if (!exportCan_ || encoder || !(byRecord || byKey)) {
			return false;
		}
		newWaits_ = byRecord;
		openExport(panel);
		exportTook_.push_back(key);
		return true;
	}
	if (encoder) {
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		int const which = cc == mapping::kMasterCC ? 0 : cc == mapping::kFirstTrackEncoderCC ? 1 : -1;
		if (which < 0) {
			return true;
		}
		int& short_ = exportSteps_[which];
		if ((short_ > 0 && steps < 0) || (short_ < 0 && steps > 0)) {
			short_ = 0;
		}
		short_ += steps;
		int const choices = short_ / kExportStepsAChoice;
		short_ -= choices * kExportStepsAChoice;
		if (choices != 0 && which == 0) {
			export_.turnMaster(choices, now_);
		}
		else if (choices != 0) {
			export_.turn(0, choices, now_);
		}
		return true;
	}
	if (note) {
		if (cc == mapping::kFirstTrackTouchNote) {
			export_.touch(0, true);
		}
		exportTook_.push_back(key);
		return true; // pads, which don't play, and the other touches
	}
	bool const working = export_.working();
	if (mapping::isLowerKey(cc)) {
		export_.lowerButton(cc - mapping::kFirstLowerRowCC, now_);
	}
	else if (working) {
		// The Push is held: only CANCEL works
	}
	else if (cc == mapping::kMasterButtonCC) {
		export_.master(now_);
	}
	else if (cc == mapping::kUndoCC) {
		export_.undo(now_);
	}
	else if (cc == mapping::kSessionCC || cc == mapping::kMixCC || cc == mapping::kDeviceCC || cc == 113 || cc == 50) {
		export_.leave(); // Session, Mix, Device, Clip and Note close it and do what they do
		return false;
	}
	else if (cc == mapping::kPlayCC) {
		if (export_.atTheEnd()) {
			export_.leave();
		}
		return false; // as ever: the first key changes with it
	}
	else if (cc == mapping::kSetupCC || cc == mapping::kShiftCC || (setupHeld_ && (cc == mapping::kRecordCC || cc == mapping::kBrowseCC))
	         || (cc == mapping::kRecordCC && exportRecording_)) {
		return false; // Setup's combos as ever, and Record while it is what the page asks for
	}
	exportTook_.push_back(key);
	return true;
}

Output Core::played(MidiMessage message, front_panel::FrontPanel& panel) {
	Output out;
	uint8_t const type = message.status & 0xF0;
	if ((loadAsks_ || !loadTook_.empty()) && questionTook(message, panel)) {
		return out;
	}
	// The load question comes before the export page, but not for a release: New's, and of what the page took before, are the page's
	bool const releases = type == kNoteOff || ((type == kNoteOn || type == kControlChange) && message.data2 == 0);
	if ((!loadAsks_ || releases) && exportTook(message, panel)) {
		sendExport(panel);
		showLeds(out);
		return out;
	}
	sendExport(panel); // a view button that closed it
	// Setup is the host's, a modifier for two combos, and acts on its release: Setup held + Record is the WAV take's
	// (docs/ux/master-record.md section 2), Setup held + Browse the share sync's (share_sync_request.h). Tapped with
	// neither, it leaves the Mix page (a view button) and asks for the hint naming both combos. Tapped with Shift held, it
	// shows or closes the HDMI screen's help page, and nothing else.
	if (type == kControlChange && message.data1 == mapping::kSetupCC) {
		if (message.data2 != 0) {
			setupHeld_ = true;
			setupUsed_ = recordForwarded_ || browseForwarded_; // with the Deluge's Record or LOAD held, Setup does nothing
			setupShift_ = shiftHeld();
			if (setupShift_) {
				panel.command(command_path::ShiftUsed{}); // else its release would latch the Deluge's Shift
			}
			return out;
		}
		bool const tapped = setupHeld_ && !setupUsed_;
		setupHeld_ = setupUsed_ = false;
		if (std::exchange(setupShift_, false)) {
			helpShown_ = helpShown_ != tapped;
			return out;
		}
		if (tapped && keysShown()) { // a view button: it leaves the Mix page, and the Device page
			showMix(false);
			showDevice(false);
		}
		if (tapped) {
			deviceBack_ = Back::no;
		}
		if (tapped) {
			share_sync_request::hint(); // until there is a Setup view
		}
		return out;
	}
	if (type == kControlChange && message.data1 == mapping::kConvertCC) {
		convert(message.data2 != 0, panel);
		return out;
	}
	if (devicePage_ && type == kControlChange && message.data1 == mapping::kDeviceCC
	    && deviceButton(message.data2 != 0, panel)) {
		return out;
	}
	if (type == kControlChange && (message.data1 == mapping::kDeleteCC || message.data1 == mapping::kDuplicateCC)) {
		clipButton(message.data1, message.data2 != 0, panel); // The Device page reads deleteHeld_ too. No Deluge buttons
		return out;
	}
	if ((type == kNoteOn || type == kNoteOff) && message.data1 >= mapping::kFirstPadNote
	    && message.data1 < mapping::kFirstPadNote + kPushPads
	    && clipPad(message.data1 - mapping::kFirstPadNote, type == kNoteOn && message.data2 != 0, panel)) {
		return out;
	}
	if ((type == kNoteOn || type == kNoteOff) && message.data1 >= mapping::kFirstTrackTouchNote
	    && message.data1 < mapping::kFirstTrackTouchNote + mapping::kTrackEncoders) {
		touch(message.data1 - mapping::kFirstTrackTouchNote, type == kNoteOn && message.data2 != 0, panel);
		return out;
	}
	if ((type == kNoteOn || type == kNoteOff) && message.data1 == mapping::kMasterTouchNote) {
		bool const on = type == kNoteOn && message.data2 != 0;
		if (std::exchange(masterTouched_, on) != on) {
			masterMoves_++;
			if (on) {
				masterGrip_++;
				panel.command(command_path::NewEdit{}); // Its turns are an undo step of their own
			}
		}
		return out;
	}
	if (type == kControlChange && message.data1 == mapping::kMasterCC) {
		// Push 2 doc, Encoders: 7-bit two's complement, 1-63 right, 127-64 left
		if (int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128; steps != 0) {
			masterMoves_++;
			panel.command(command_path::TurnMaster{.grip = masterGrip_, .steps = steps});
		}
		return out;
	}
	if (devicePage_ && shiftLifted_ && type == kControlChange && message.data1 == mapping::kShiftCC
	    && message.data2 == 0) {
		// Let go on the Push while AFFECT ENTIRE is held: the Deluge let it go already
		shiftLifted_ = false;
		std::erase(heldButtons_, *mapping::delugeButtonFor(mapping::kShiftCC));
		return out;
	}
	if (type == kControlChange && message.data1 == mapping::kQuantizeCC) {
		quantize(message.data2 != 0, panel);
		return out;
	}
	if (type == kControlChange && message.data1 == mapping::kTempoCC && quantizeHeld_) {
		quantizeUsed_ = true;
		panel.command(command_path::Quantize{.what = command_path::Quantize::What::turn,
		                                     .steps = message.data2 < 64 ? message.data2 : message.data2 - 128});
		return out;
	}
	if (type == kControlChange && mixKey(message.data1, message.data2 != 0, panel)) {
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
		if (std::exchange(browseForwarded_, message.data2 != 0) && message.data2 == 0) {
			panel.command(command_path::BrowseTrack{}); // In a clip a tap is for its track's presets
		}
		// and on to the Deluge's LOAD, below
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
		if (mix || std::ranges::find(mapping::kLeavesDevice, message.data1) != mapping::kLeavesDevice.end()) {
			// Browse comes back to the page once its browser has closed; any other page asked for is the one wanted
			if (message.data1 == mapping::kBrowseCC) {
				if (deviceShown_) {
					deviceBack_ = Back::asked;
					browserWait_ = kBrowserWait;
				}
			}
			else {
				deviceBack_ = Back::no;
			}
			showDevice(false);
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
		followView(out, panel); // A view left since the last pump ends the swipe or bend before this counts
		auto const strip = type == kPitchBend ? strip_.moved(message.data1 | message.data2 << 7)
		                                      : strip_.touched(type == kNoteOn && message.data2 != 0);
		play(strip, panel);
		show(strip, out);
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
			// Still held, as its release was lost: let go where it was pressed, or the firmware would hold that pad for good
			Pad const before = std::exchange(pressedPad_[pad], here);
			if (before != kNotPressed && !noteRepeat_->release(before, panel)) {
				panel.release(before);
			}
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
	else if (type == kControlChange && hazeShown() && message.data1 >= mapping::kFirstTrackEncoderCC
	         && message.data1 < mapping::kFirstTrackEncoderCC + mapping::kTrackEncoders) {
		// HAZE's eight controls, or the shares of eight drums (docs/ux/push-haze.md)
		int const encoder = message.data1 - mapping::kFirstTrackEncoderCC;
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		if (steps == 0 || deleteHeld_ || (resetByTouch_ & (1u << encoder)) != 0) {
			return out;
		}
		if (!hazeDrums_) {
			panel.command(command_path::TurnHaze{.control = encoder, .steps = steps});
		}
		else if (int const drum = shareAt(encoder); drum >= 0) {
			panel.command(command_path::TurnShare{.track = deviceTrack_, .drum = haze_.drums[drum], .steps = steps});
		}
	}
	else if (type == kControlChange && songShown() && songPage() == 0
	         && message.data1 >= mapping::kFirstTrackEncoderCC
	         && message.data1 < mapping::kFirstTrackEncoderCC + mapping::kTrackEncoders) {
		// The song's compressor (docs/ux/push-song-compressor.md section 3); the last two are over its meter and turn nothing.
		// On the song's other page the encoders are the Deluge's, below
		int const control = message.data1 - mapping::kFirstTrackEncoderCC;
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		if (steps != 0 && control < kSongControls && !deleteHeld_ && (resetByTouch_ & (1u << control)) == 0) {
			panel.command(command_path::TurnSong{.control = command_path::SongControl(control), .steps = steps});
		}
	}
	else if (type == kControlChange && deviceShown_ && !songShown() && deviceEngine_ != 0
	         && message.data1 >= mapping::kFirstTrackEncoderCC
	         && message.data1 < mapping::kFirstTrackEncoderCC + mapping::kTrackEncoders) {
		// The Device page's, on a track with a hosted engine: its control (docs/ux/push-device-page.md section 5). Not while
		// Delete is held, nor for an encoder whose touch has just put its control back. Without a hosted engine the
		// encoders are the Deluge's, below.
		int const control = message.data1 - mapping::kFirstTrackEncoderCC;
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		if (steps != 0 && !deleteHeld_ && (resetByTouch_ & (1u << control)) == 0) {
			panel.command(command_path::TurnHosted{
			    .track = deviceTrack_, .engine = deviceEngine_, .control = control, .steps = steps, .page = devicePage()});
			if (std::exchange(deviceSaysAtTurn_, false)) {
				deviceSaid_++; // The first turn here: the page says whose it is
			}
			mapOpen_ = deviceMap_ && control == 0 && devicePage() == 0;
			mapTurnedAt_ = now_;
		}
	}
	else if (type == kControlChange && mixShown_ && message.data1 >= mapping::kFirstTrackEncoderCC
	         && message.data1 < mapping::kFirstTrackEncoderCC + mapping::kTrackEncoders) {
		// The Mix page's: the volume, pan or send to HAZE of the track in the encoder's strip (docs/ux/push-mix-page.md section 12)
		int const steps = message.data2 < 64 ? message.data2 : message.data2 - 128;
		if (steps != 0) {
			panel.command(command_path::TurnParam{.window = windowLeft_,
			                                      .strip = message.data1 - mapping::kFirstTrackEncoderCC,
			                                      .param = mixParam_,
			                                      .steps = steps,
			                                      .seen = seenIn(message.data1 - mapping::kFirstTrackEncoderCC)});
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

bool Core::anythingHeld() const {
	return affectHeld_ || !heldButtons_.empty() || !heldSidebar_.empty()
	       || std::ranges::any_of(pressedPad_, [](auto const& pad) { return pad != kNotPressed; });
}

Output Core::tick(double now, front_panel::FrontPanel& panel) {
	Output out;
	now_ = now;
	if (newReleaseAt_ >= 0 && now >= newReleaseAt_) {
		newReleaseAt_ = -1;
		out = played({kControlChange, mapping::kNewCC, 0}, panel); // New let go, late enough to be no tap
	}
	if (mapOpen_ && (touched_ & 1u) == 0 && now - mapTurnedAt_ >= kMapSeconds) {
		mapOpen_ = false;
	}
	followView(out, panel);
	if (bool const stays = frozen_ && convert_ != Convert::froze; stays != freezeStays_) {
		freezeStays_ = stays;
		blinkSince_ = now; // It begins bright
	}
	showLed(mapping::kConvertCC, out);
	if (tap_) {
		if (tapSince_ < 0) {
			tapSince_ = now;
		}
		else if (now - tapSince_ >= kTapSeconds) {
			tap_.reset();
		}
		if (panel.song() != tapSong_) {
			tap_.reset(); // It was for the track of a song that has gone
		}
	}
	if (muteLatched_ && panel.song() != latchSong_) {
		muteLatched_ = false; // Nor does the next key mute a track of another song's
		showLeds(out);
	}
	if (heldSinceTold_ && !anythingHeld()) {
		if (nothingHeldSince_ < 0) {
			nothingHeldSince_ = now;
		}
		else if (now - nothingHeldSince_ >= kNothingHeldAfter) {
			panel.nothingHeld();
			heldSinceTold_ = false;
			nothingHeldSince_ = -1;
		}
	}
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
			if (noteRepeat_->shows(mapping::sidebarCC({pad.x, pad.y})) || (keysShown() && pad.x == mapping::kMuteColumn)) {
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
	showLeds(out);
	return out;
}

} // namespace surface
