#include "push_session.h"
#include "push_device_from_status.h"
#include "surface_mapping.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <utility>

namespace surface {
namespace {
/// Push 2 doc, MIDI Mode: Set MIDI Mode (command 0A), mode 1 User, 0 Live. Its reply is the same message with the mode
/// set, sent "even if Push 2 was already in the requested mode".
constexpr uint8_t kUserMode[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
constexpr uint8_t kLiveMode[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
/// Push 2 doc, Device Inquiry: the identity request; the reply is F0 7E, the device ID, 06 02, Ableton's 00 21 1D, ...
/// (23 bytes).
constexpr uint8_t kIdentityRequest[] = {0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};

bool isModeReply(std::span<uint8_t const> m) {
	return m.size() == 9 && std::equal(kUserMode, kUserMode + 7, m.begin()) && m[8] == 0xF7;
}
bool isIdentityReply(std::span<uint8_t const> m) {
	return m.size() == 23 && m[1] == 0x7E && m[3] == 0x06 && m[4] == 0x02 && m[5] == 0x00 && m[6] == 0x21 && m[7] == 0x1D;
}
} // namespace

/// What the Push 2 says, parsed: the start's replies kept, the rest played.
struct PushSession::Input : MidiInSink {
	explicit Input(PushSession& s) : session(s) {}
	void message(MidiMessage message) override {
		session.counts_.messages++;
		// Not channel pressure nor the touch strip's position: a held pad and a moving finger send streams of them
		if (session.options_.logInput && (message.status & 0xF0) != 0xD0 && (message.status & 0xF0) != 0xE0) {
			session.say("push 2 in: %02X %02X %02X", message.status, message.data1, message.data2);
		}
		// Not pressure, nor the touch strip's position, which come with a touch
		uint8_t const type = message.status & 0xF0;
		session.pressed_ = session.pressed_ || ((type == 0x90 || type == 0xB0) && message.data2 != 0);
		session.keyPressed_ = session.keyPressed_
		                      || (type == 0xB0 && message.data2 != 0
		                          && ((message.data1 >= 20 && message.data1 < 28) || (message.data1 >= 102 && message.data1 < 110)));
		session.emit(session.core_.fromPush(message, session.panel_));
	}
	void sysex(std::span<uint8_t const> message) override {
		session.counts_.sysexes++;
		if (session.options_.logInput) {
			std::string line = "push 2 in: sysex (" + std::to_string(message.size()) + " bytes)";
			for (uint8_t const byte : message.first(std::min<size_t>(message.size(), 32))) {
				char hex[4];
				std::snprintf(hex, sizeof hex, " %02X", byte);
				line += hex;
			}
			session.out_.log.push_back(line + (message.size() > 32 ? " ..." : ""));
		}
		if (isModeReply(message)) {
			session.port_.modeReply = message[7];
		}
		else if (isIdentityReply(message)) {
			session.port_.identityReply.assign(message.begin(), message.end());
		}
		else {
			session.emit(session.core_.fromPushSysex(message));
		}
	}
	PushSession& session;
};

PushSession::PushSession(front_panel::FrontPanel& panel, note_repeat::Repeater* repeater,
                         std::optional<PushPalette::Colors> factoryColors, Options options)
    : panel_(panel), options_(options), core_(repeater, factoryColors) {
}

void PushSession::say(char const* format, ...) {
	char line[200];
	va_list arguments;
	va_start(arguments, format);
	std::vsnprintf(line, sizeof line, format, arguments);
	va_end(arguments);
	out_.log.emplace_back(line);
}

void PushSession::emit(Output const& out) {
	out_.wavCombos += out.wavCombo ? 1 : 0;
	if (!started()) {
		return;
	}
	for (auto const& message : out.toPush) {
		uint8_t const bytes[] = {message.status, message.data1, message.data2};
		out_.toPush.add(bytes);
	}
	for (auto const& message : out.sysexToPush) {
		out_.toPush.add(message);
	}
}

PushSession::Counts PushSession::counts() const {
	Counts counts = counts_;
	counts.sysexDropped += port_.parser.sysexDropped();
	return counts;
}

void PushSession::clear() {
	out_.toPush.clear();
	out_.log.clear();
	out_.wavCombos = 0;
	out_.picture.reset();
}

/// The port as if it had never been: a new Connection.
void PushSession::leave() {
	counts_.sysexDropped += port_.parser.sysexDropped();
	port_ = Connection{};
}

void PushSession::look(unsigned connection, double now) {
	if (connection == port_.number) {
		return;
	}
	if (port_.number != 0) {
		// Every pad and button it held is released to the firmware, as none will come, and note repeat goes off. What the
		// core says to a Push 2 that is gone reaches nobody.
		core_.releaseAll(panel_);
		core_.stop(panel_);
		leave();
	}
	port_.number = connection;
	if (connection != 0) {
		// The start, one command at a time (Push 2 doc, General Command Format: "Before sending the next command the host
		// should wait for the reply, if any is expected, of the previous command. Otherwise, pending replies might be
		// dropped."): User mode, the identity, then the lights and the palette read, an entry at a time.
		out_.toPush.add(kUserMode);
		port_.commandSentAt = now;
	}
}

MasterPanel PushSession::masterPanel(double now) const {
	return surface::masterPanel(master_, core_.masterTouched() || now - masterMovedAt_ < kMasterStays);
}

void PushSession::handshake(double now) {
	using Start = Connection::Start;
	bool const timedOut = now - port_.commandSentAt > options_.replyTimeoutSeconds;
	int const timeoutMs = int(options_.replyTimeoutSeconds * 1e3 + 0.5);
	if (port_.start == Start::userMode && (port_.modeReply == 1 || timedOut)) {
		if (port_.modeReply == 1) {
			say("Push 2 MIDI: User mode set");
		}
		else {
			say("Push 2 MIDI: no User mode reply in %d ms; going on", timeoutMs);
		}
		out_.toPush.add(kIdentityRequest);
		port_.start = Start::identity;
		port_.commandSentAt = now;
	}
	else if (port_.start == Start::identity && (!port_.identityReply.empty() || timedOut)) {
		if (auto const& id = port_.identityReply; !id.empty()) {
			// Push 2 doc, Device Inquiry Reply: bytes 12 and 13 the major and minor software revision, 14 and 15 the build,
			// 7 bits each, LSB first.
			say("Push 2 MIDI: identity: firmware %d.%d build %d", id[12], id[13], id[14] | id[15] << 7);
		}
		else {
			say("Push 2 MIDI: no identity reply in %d ms; going on", timeoutMs);
		}
		port_.start = Start::done;
		emit(core_.start(panel_.mirror())); // blanks Setup's light with the rest: a new Connection has it so
		say("Push 2 MIDI: surface link started");
	}
}

void PushSession::retryPalette(double now) {
	// A reply lost: the same entry asked for again once none has come for the timeout, a few times (PushPalette::retry()),
	// then the read is given up.
	uint8_t const awaited = core_.palette().awaited();
	if (awaited != port_.awaited) {
		port_.awaited = awaited;
		port_.awaitedSince = now;
	}
	else if (awaited != 0 && now - port_.awaitedSince > options_.replyTimeoutSeconds) {
		emit(core_.retryPaletteRead());
		port_.awaitedSince = now;
		if (core_.palette().gaveUp()) {
			say("Push 2 MIDI: no reply for palette entry %d after %d tries; the palette is left as it is", awaited,
			    PushPalette::kRetries + 1);
		}
	}
}

void PushSession::setupLed(take::Take const* take, double now) {
	// Its one writer (docs/ux/push-button-leds.md section 3.2), take or no take: dim, bright while held, the take's pattern
	// while one is under way.
	if (!started()) {
		return;
	}
	bool const held = core_.setupHeld();
	uint8_t const led = take != nullptr ? take->setupLed(now, held) : take::idleSetupLed(held);
	if (std::exchange(port_.setupLed, led) != led) {
		uint8_t const message[] = {0xB0, mapping::kSetupCC, led};
		out_.toPush.add(message);
	}
}

PushSession::Out const& PushSession::fromPush(unsigned connection, std::span<uint8_t const> bytes, double now) {
	clear();
	look(connection, now);
	core_.at(now);
	Input input(*this);
	port_.parser.feed(bytes, input);
	return out_;
}

namespace {
/// The song browser's NOT SAVED line: what of the performance a load would lose.
std::string unsavedLine(load_question::State const& state) {
	std::string line;
	for (auto const& [changed, word] : {std::pair{state.mutes, "MUTES"}, {state.volume, "VOLUME"}, {state.tempo, "TEMPO"}}) {
		if (changed) {
			line += (line.empty() ? "" : ", ") + std::string(word);
		}
	}
	return line;
}
} // namespace

PushSession::Out const& PushSession::step(In const& in, double now) {
	clear();
	look(in.connection, now);
	emit(core_.fromPanel(in.firmware.changes, panel_.mirror()));
	emit(core_.screensRefused(in.firmware.screensRefused[0], in.firmware.screensRefused[1], panel_));
	if (in.firmware.scrolls) {
		emit(core_.scrollable(*in.firmware.scrolls));
	}
	emit(core_.rowPlace(in.firmware.says.rows));
	emit(core_.selectable(in.firmware.says.selects));
	emit(core_.tick(now, panel_));
	load_question::State const& question = in.firmware.question;
	emit(core_.loadQuestion(question.open(), int(question.first), question.failed != load_question::Failed::no));
	// The export page: what the engine says of the song and the export, when it is new
	if (export_command::look(export_, exportSeen_) || core_.exportPage().isOpen()) {
		export_page::Song song{.loaded = export_.song.loaded,
		                       .name = export_.song.name,
		                       .playing = export_.song.playing,
		                       .recording = export_.song.recording,
		                       .take = export_.song.take || (in.take != nullptr && (in.take->view().state == take::State::starting
		                                                                           || in.take->view().state == take::State::recording
		                                                                           || in.take->view().state == take::State::stopping)),
		                       .engineExports = export_.song.engineExports,
		                       .loading = export_.song.loading,
		                       .clips = export_.song.clips};
		for (export_command::Choice const& choice : export_.song.choices) {
			song.choices.push_back({.tracks = export_page::Tracks(uint8_t(choice.tracks)),
			                        .bars = choice.bars,
			                        .seconds = choice.seconds,
			                        .cost = export_page::Cost{export_job::need(choice.fileSeconds), choice.rendered}});
		}
		emit(core_.exportSeen(export_.can, export_.open, song, export_.job, export_.refused, panel_));
	}
	if (port_.number != 0) {
		handshake(now); // after what changed, which the start's own picture of everything holds
		retryPalette(now);
	}
	setupLed(in.take, now);
	if (std::exchange(masterMoves_, core_.masterMoves()) != core_.masterMoves()) {
		masterMovedAt_ = now;
	}
	if (in.engine != nullptr) {
		if (in.engine->hasDashboard && in.engine->dashboard.statusRead) {
			engine_status::Status const& status = in.engine->dashboard.status;
			emit(core_.tracks(mix::trackKeys(status)));
			core_.columns(status.gridCount);
			core_.grid(status.grid, status.gridScroll);
			master_ = status.master;
			menu_ = status.menu;
			emit(core_.selected(mix::selectedKey(status)));
			// The current track's hosted engine, for the Device page's encoders and Delete's light
			// and whether Delete has anything to put back, on its controls (bit 0) and on each page of its settings
			engine_status::Device const& device = status.device;
			auto const anySet = [](engine_status::DeviceControl const (&page)[engine_status::Device::kControls]) {
				return std::ranges::any_of(page, [](engine_status::DeviceControl const& control) {
					return control.name[0] != 0 && control.state != engine_status::DeviceControl::State::unset;
				});
			};
			uint8_t resettable = anySet(device.controls) ? 1 : 0;
			uint8_t const pages = std::min<uint8_t>(device.settingPages, engine_status::Device::kSettingPages);
			for (int page = 0; page < pages; page++) {
				resettable |= uint8_t(anySet(device.settings[page]) ? 2u << page : 0u);
			}
			// Another drum of the kit is another sound on the same track: told apart by its name
			uint32_t sound = 2166136261u;
			for (char const c : device.soundName) {
				sound = (sound ^ uint8_t(c)) * 16777619u;
			}
			emit(core_.device(status.currentTrack, device.engine, resettable, status.menu, pages, sound, device.places > 0));
			if (core_.mapShown() && !map_.shown) {
				map_.placeWas = map_.place; // Turned since the last step: this reading may have the next model already
				map_.soundWas = map_.sound;
				map_.known = true;
			}
			map_.place = device.places > 0 ? device.place : 0;
			map_.sound = sound ^ uint32_t(status.currentTrack);
			map_.automated = std::any_of(device.controls + 1, std::end(device.controls), [](engine_status::DeviceControl const& c) {
				return c.state == engine_status::DeviceControl::State::automated; // Also one this model has no use for
			});
			emit(core_.drums(status.drums.count, status.drums.selected, status.drums.listed));
			emit(core_.song(status.song, status.songPage.clipView,
			                std::ranges::any_of(status.songPage.controls, [](engine_status::DeviceControl const& control) {
				                return control.state != engine_status::DeviceControl::State::unset;
			                })));
			emit(core_.haze(status.haze));
		}
		wantsScreen_ = in.popup.kind == popup_text::Kind::popup || in.popup.kind == popup_text::Kind::freeze;
		pictures_.read(*in.engine, in.popup, core_.windowLeft(), core_.mixParam(), now);
	}
	bool const newDisplay = std::exchange(display_, in.displayConnection) != in.displayConnection && display_ != 0;
	// Whose a turn is, this clip's or every clip's, stays up for a moment after the core says it is to be said
	if (std::exchange(deviceSaid_, core_.deviceSaid()) != core_.deviceSaid()) {
		deviceSaidAt_ = now;
	}
	device::Hand hand = device::handOf(core_);
	hand.whose = deviceSaidAt_ >= 0 && now - deviceSaidAt_ < kWhoseSeconds;
	// Once the map of models has gone, that the knobs' automation stays where another model has been chosen. The engine's last
	// word on the place may come a moment after the finger has lifted
	if (std::exchange(map_.shown, hand.map) != hand.map) {
		map_.wentAt = hand.map ? -1 : now;
		if (hand.map && !std::exchange(map_.known, false)) {
			map_.placeWas = map_.place;
			map_.soundWas = map_.sound;
		}
	}
	hand.autoStays = map_.wentAt >= 0 && now - map_.wentAt < kWhoseSeconds && map_.automated && map_.place != map_.placeWas
	                 && map_.sound == map_.soundWas;
	std::optional<std::string> start;
	if (options_.startBuild) {
		// From the first step, and for a first display that comes later from then, unless somebody plays already
		if (!std::exchange(startBegun_, true) || (newDisplay && !std::exchange(startOnDisplay_, true))) {
			startOnDisplay_ = startOnDisplay_ || newDisplay;
			start_.begin(now);
		}
		if (start_.step(now, pictures_.starting(), pressed_ || wantsScreen_)) {
			start = options_.startBuild;
		}
	}
	std::optional<load_view::Page> const load = load_view::pageOf(question, core_.loadChoice());
	// After a power cut in an export, once: as soon as the start screen has gone and nothing has the whole display. The export page
	// says it itself
	bool const over = !start && !pictures_.starting() && !load && !core_.exportPage().isOpen() && display_ != 0;
	if (export_.job.cleared && over && cutOffAt_ < 0) {
		cutOffAt_ = now;
	}
	bool const cutOff = over && cutOffAt_ >= 0 && now - cutOffAt_ < kCutOffSeconds;
	if (std::exchange(keyPressed_, false)) {
		keyPressedAt_ = now;
	}
	calm_ = !start && !pictures_.starting() && !load && !wantsScreen_ && !menu_ && !core_.exportPage().isOpen()
	        && !(started() && (core_.setupHeld() || core_.touched() != 0 || core_.masterTouched()))
	        && now - keyPressedAt_ >= kCalmAfter;
	out_.picture = pictures_.step({.mix = core_.mixShown(),
	                               .device = core_.deviceShown(),
	                               .hand = hand,
	                               .newDisplay = newDisplay,
	                               .newOled = in.firmware.changes.oled,
	                               .take = in.take,
	                               .setupHeld = started() && core_.setupHeld(),
	                               .keys = core_.lowerKeysLit(),
	                               .master = masterPanel(now),
	                               .hold = core_.switchHold(),
	                               .load = load,
	                               .exporting = core_.exportPage().isOpen() ? std::optional(core_.exportPage().page()) : std::nullopt,
	                               .start = start,
	                               .banner = cutOff ? export_page::kCutOff : "",
	                               .unsaved = unsavedLine(question)},
	                              panel_.mirror().oled, now);
	return out_;
}

PushSession::ExportLine PushSession::exportLine() const {
	export_job::State const& job = export_.job;
	if (job.phase == export_job::Phase::working || job.phase == export_job::Phase::canceling) {
		return {.kind = 1, .percent = uint8_t(std::clamp(int(job.done * 100), 0, 99))};
	}
	if (core_.exportPage().atTheEnd()) {
		return job.phase == export_job::Phase::done ? ExportLine{.kind = 2, .things = uint8_t(std::min<size_t>(job.check.size(), 99))}
		                                            : ExportLine{.kind = 3};
	}
	return {};
}

PushSession::Out const& PushSession::goodbye() {
	clear();
	if (port_.number == 0) {
		return out_;
	}
	// The palette (sysex) before the pads and buttons go dark, Live mode last. Even with the start cut short.
	auto const out = core_.stop(panel_);
	for (auto const& message : out.sysexToPush) {
		out_.toPush.add(message);
	}
	for (auto const& message : out.toPush) {
		uint8_t const bytes[] = {message.status, message.data1, message.data2};
		out_.toPush.add(bytes);
	}
	out_.toPush.add(kLiveMode);
	leave();
	return out_;
}

} // namespace surface
