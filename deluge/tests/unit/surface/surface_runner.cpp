#include "surface_runner.h"
#include "engine_feed.h"
#include "hdmi_shm.h"
#include "midi_in.h"
#include "push2_rawmidi.h"
#include "push2_frame.h"
#include "push2_usb.h"
#include "push_mix_page.h"
#include "push_palette_file.h"
#include "pump_pace.h"
#include "push_screen.h"
#include "replug.h"
#include "surface_link.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <future>
#include <optional>
#include <utility>
#include <pthread.h>
#include <sched.h>

namespace surface {
namespace {
double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The Push 2 as the surface link sees it: MIDI and sysex go to its MIDI port, or are dropped if there is none. Messages
// for the port wait in a queue, in order, and go out whole: a port that takes part of one (its buffer filling) gets the
// rest at the next flush(), so the wire never carries part of a message followed by another. The queue is bounded; a
// message that finds it full is dropped and counted. Never waits.
class PushIo : public Push2Io {
public:
	/// Messages the queue holds at most: a whole palette (63 sets and a reapply) and a window repaint (64 pads) many
	/// times over.
	static constexpr size_t kMaxQueued = 1024;

	explicit PushIo(MidiPort* midi) : midi_(midi) {}
	/// The Push 2's MIDI port has gone (null), or is back: what waited for the old one is forgotten, with the hold.
	void setPort(MidiPort* midi) {
		midi_ = midi;
		commands_.clear();
		queue_.clear();
		commandSent_ = headSent_ = 0;
		held_ = false;
	}
	void send(MidiMessage message) override {
		uint8_t const bytes[3] = {message.status, message.data1, message.data2};
		enqueue(bytes, false);
	}
	void sendSysex(std::span<uint8_t const> message) override { enqueue(message, true); }
	/// While held (the start's commands not answered yet), what the link sends is not sent, only counted: kept, it could
	/// fill the queue and crowd out the link's own start, which shows the Push 2 what the firmware shows anyway.
	void hold(bool held) {
		held_ = held;
		flush();
	}
	/// The stop's last message (Live mode): queued even if the queue is full, so it is never dropped.
	void sendLast(std::span<uint8_t const> message) {
		queue_.push_back({{message.begin(), message.end()}, true});
		flush();
	}
	/// A start command (User mode, the identity request): it goes ahead of everything held.
	void sendCommand(std::span<uint8_t const> message) {
		commands_.push_back({{message.begin(), message.end()}, true});
		flush();
	}
	/// Offers the port what waits, in order, as much as it takes now: whether everything that may go has gone.
	bool flush() {
		if (!midi_) {
			return true;
		}
		if (!flushQueue(commands_, commandSent_)) {
			return false;
		}
		return flushQueue(queue_, headSent_);
	}
	size_t queued() const { return commands_.size() + queue_.size(); }

	uint64_t dropped = 0;        ///< No port: every message
	uint64_t messagesOut = 0;
	uint64_t sysexOut = 0;
	uint64_t queueFullDrops = 0; ///< Messages that found the queue full
	uint64_t beforeStart = 0;    ///< Messages not sent while held

private:
	struct Queued {
		std::vector<uint8_t> bytes;
		bool sysex;
	};
	/// Offers the port a queue's messages, whole and in order: whether the queue is empty. sent is how many bytes of
	/// its first message the port has taken.
	bool flushQueue(std::deque<Queued>& queue, size_t& sent) {
		while (!queue.empty()) {
			Queued const& head = queue.front();
			size_t const n = midi_->write(std::span(head.bytes).subspan(sent));
			sent += n;
			if (sent < head.bytes.size()) {
				if (n == 0) {
					return false; // the port's buffer is full: the rest waits for the next flush
				}
				continue;
			}
			(head.sysex ? sysexOut : messagesOut)++;
			queue.pop_front();
			sent = 0;
		}
		return true;
	}
	void enqueue(std::span<uint8_t const> bytes, bool sysex) {
		if (!midi_) {
			dropped++;
			return;
		}
		if (held_) {
			beforeStart++;
			return;
		}
		if (queue_.size() >= kMaxQueued) {
			queueFullDrops++;
			return;
		}
		queue_.push_back({{bytes.begin(), bytes.end()}, sysex});
		flush();
	}

	MidiPort* midi_;
	std::deque<Queued> commands_;
	size_t commandSent_ = 0;
	std::deque<Queued> queue_;
	size_t headSent_ = 0; ///< Bytes of the queue's first message the port has taken
	bool held_ = false;
};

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

// What the Push 2 sends, parsed, played on the link; each message but channel pressure and pitch bend printed first, if asked (from this thread, the
// runner's, never the audio thread).
class LinkFromPush : public MidiInSink {
public:
	LinkFromPush(Link& link, bool log) : link_(link), log_(log) {}
	void message(MidiMessage message) override {
		messages++;
		// Not channel pressure nor the touch strip's position: a held pad and a moving finger send streams of them
		if (log_ && (message.status & 0xF0) != 0xD0 && (message.status & 0xF0) != 0xE0) {
			std::printf("push 2 in: %02X %02X %02X\n", message.status, message.data1, message.data2);
		}
		link_.fromPush(message);
	}
	void sysex(std::span<uint8_t const> message) override {
		sysexes++;
		if (log_) {
			std::printf("push 2 in: sysex (%zu bytes)", message.size());
			for (uint8_t const byte : message.first(std::min<size_t>(message.size(), 32))) {
				std::printf(" %02X", byte);
			}
			std::printf(message.size() > 32 ? " ...\n" : "\n");
		}
		if (isModeReply(message)) {
			modeReply = message[7];
		}
		else if (isIdentityReply(message)) {
			identityReply.assign(message.begin(), message.end());
		}
		else {
			link_.fromPushSysex(message);
		}
	}
	/// A new port: no reply has come on it yet.
	void forgetReplies() {
		modeReply = -1;
		identityReply.clear();
	}
	int modeReply = -1;                 ///< The mode the last Set MIDI Mode reply said, or -1 for none yet
	std::vector<uint8_t> identityReply; ///< The identity reply, whole, once it has come
	uint64_t messages = 0;
	uint64_t sysexes = 0;

private:
	Link& link_;
	bool log_;
};

// Everything that has arrived on the port, parsed and played on the link.
void readAll(MidiPort& port, MidiInParser& parser, MidiInSink& sink) {
	uint8_t bytes[256];
	for (size_t n; (n = port.read(bytes)) > 0;) {
		parser.feed(std::span(bytes, n), sink);
	}
}


/// The Push 2's display, watched: whether it has stopped taking frames. The Push screen's thread writes through it;
/// the runner's thread asks. Two frames failed running (each fails at its first failed transfer, and is tried again a
/// quarter of a second later) is a display that is gone: unplugged, or switched off.
class WatchedSink : public DisplaySink {
public:
	explicit WatchedSink(std::unique_ptr<DisplaySink> sink) : sink_(std::move(sink)) {}
	bool write(std::span<uint8_t const> transfer) override {
		bool const went = sink_->write(transfer);
		if (went) {
			failedRunning_.store(0, std::memory_order_relaxed);
		}
		else {
			failedRunning_.fetch_add(1, std::memory_order_relaxed);
		}
		return went;
	}
	bool gone() const { return failedRunning_.load(std::memory_order_relaxed) >= kGoneAfter; }
	static constexpr int kGoneAfter = 2;

private:
	std::unique_ptr<DisplaySink> sink_;
	std::atomic<int> failedRunning_{0};
};

// This thread an ordinary one, below the audio thread, even if it was started from a real-time one. At the usual nice
// level, not below other ordinary threads: it plays the pads. (It was at nice 10 from its first day, to stay below the
// audio thread, which has been real-time since ADR 0009; the Push screen's thread, which only draws, still is.)
void makeThisThreadOrdinary() {
	sched_param const ordinary{.sched_priority = 0};
	pthread_setschedparam(pthread_self(), SCHED_OTHER, &ordinary);
}

// The Mix page as the runner draws it (push_mix_page.h): its model follows the engine all the time, so the page is
// right the moment it is shown; its picture is drawn only while it shows, and passed on only when it changed.
class MixPage {
public:
	MixPage() : picture_(mix::kPixels), shown_(mix::kPixels) {}
	/// What the feed read for the Push since the last time, at now.
	void read(hdmi::EngineReadings const& readings, popup_text::State const& popup, int window, double now) {
		mix::Input input;
		input.engine = readings.hasDashboard && readings.dashboard.statusRead;
		input.status = readings.dashboard.status;
		std::copy(std::begin(readings.dashboard.peaks), std::end(readings.dashboard.peaks), input.peaks.begin());
		input.underruns = readings.underruns;
		input.outputPeak = readings.outputPeak;
		input.audioSeconds = readings.audioSeconds;
		input.seconds = readings.seconds;
		input.popup = popup;
		input.window = window;
		model_.update(input, now);
	}
	/// The song's name as the page shows it.
	std::string const& song() const { return model_.page().song; }
	/// Whether the page shows the OLED in its dock.
	bool docked() const { return model_.page().dock; }
	/// The page drawn now, with the OLED for its dock, if it differs from the last one given out (or force).
	std::optional<PushScreen::Picture> draw(OledImage oled, bool force) {
		mix::render(model_.page(), oled, mix::Pixels(picture_.data(), mix::kPixels));
		if (!force && picture_ == shown_) {
			return std::nullopt;
		}
		shown_ = picture_;
		return PushScreen::Picture(shown_.data(), shown_.size());
	}

private:
	mix::Model model_;
	std::vector<uint16_t> picture_; ///< Drawn into each time
	std::vector<uint16_t> shown_;   ///< The last given out
};

// The Push 2's factory colors, over the run: the file they are kept in, and what the log says about them, each once.
class FactoryColors {
public:
	explicit FactoryColors(std::string file) : file_(std::move(file)) {
		if (file_.empty()) {
			return;
		}
		auto const loaded = push_palette_file::load(file_);
		std::printf("Push 2 colors: %s\n", loaded.line.c_str());
		kept_ = loaded.colors;
	}
	std::optional<PushPalette::Colors> const& kept() const { return kept_; }
	/// The palette as it is now: factory colors not kept yet go to the file, on a thread of its own, as a disk can take
	/// longer than the pump may wait; a read that didn't give them is said.
	void look(PushPalette const& palette) {
		if (palette.factory() && !kept_) {
			kept_ = palette.factory();
			std::printf("Push 2 colors: read from the Push, none of them DeluQ's: its factory colors\n");
			if (!file_.empty()) {
				saving_ = std::async(std::launch::async, [file = file_, colors = *kept_] {
					std::string const why = push_palette_file::save(file, colors);
					std::printf("Push 2 colors: %s %s%s\n", why.empty() ? "saved to" : "NOT saved to", file.c_str(),
					            why.empty() ? "" : (" (" + why + ")").c_str());
				});
			}
		}
		else if (!kept_ && !saidUnknown_ && (palette.set() || palette.gaveUp())) {
			saidUnknown_ = true;
			std::string const why = palette.set() ? std::to_string(palette.delugeEntriesRead())
			                                            + " of the 63 colors read are DeluQ's, left by an earlier run"
			                                      : "they couldn't be read";
			std::printf("Push 2 colors: the factory colors aren't known (%s), so a stop can't bring them all back. To teach "
			            "DeluQ: stop it, switch the Push off and on, start it (the manual, \"The Push's own colors\")\n",
			            why.c_str());
		}
	}

private:
	std::string file_;
	std::optional<PushPalette::Colors> kept_;
	bool saidUnknown_ = false;
	std::future<void> saving_; ///< Its end waits for the save
};

/// Now, for PumpPace.
PumpPace::Time paceNow() {
	return std::chrono::steady_clock::now().time_since_epoch();
}
/// How long the stop waits, at most, for its messages to go out to the Push 2.
constexpr double kStopDeadlineSeconds = 0.7;
} // namespace

Runner::~Runner() {
	if (thread_.joinable()) {
		stop();
	}
}

void Runner::start(Options options) {
	if (thread_.joinable()) {
		std::fputs("surface::Runner::start() called while it's running: stop() it first\n", stderr);
		std::abort();
	}
	stopping_ = false;
	stats_ = {};
	plugged_ = {};
	auto plugged = plugged_.get_future();
	thread_ = std::thread([this, options] { run(options); });
	plugged.wait();
}

Runner::Stats Runner::stop() {
	stopping_ = true;
	if (thread_.joinable()) {
		thread_.join();
	}
	return stats_;
}

void Runner::run(Options options) {
	makeThisThreadOrdinary();
	// The Push 2's display and MIDI port, each looked for now, and again while it isn't there (replug.h). The first
	// look says why it found nothing; the looks after it say nothing.
	Replug displayPlug(options.lookAgainSeconds);
	Replug midiPlug(options.lookAgainSeconds);
	auto const openDisplay = [&options](bool quiet) -> std::unique_ptr<WatchedSink> {
		std::unique_ptr<DisplaySink> sink =
		    options.openPush2Display ? options.openPush2Display() : Push2UsbDisplay::open(quiet);
		return sink ? std::make_unique<WatchedSink>(std::move(sink)) : nullptr;
	};
	auto const openMidi = [&options](bool quiet) {
		return options.openPush2Midi ? options.openPush2Midi() : openPush2UserPort(quiet);
	};
	double const started = nowSeconds();
	// Here, so a save under way is waited for last, after the Push 2 has had its goodbye
	FactoryColors factoryColors(options.push2Midi ? options.pushPaletteFile : std::string());
	std::unique_ptr<WatchedSink> display;
	if (options.push2Display) {
		display = openDisplay(false);
		displayPlug.opened(display != nullptr, started);
	}
	auto mirror = options.hdmiMirror ? hdmi::MappedMirror::create() : nullptr;
	std::unique_ptr<MidiPort> midi;
	if (options.push2Midi) {
		midi = openMidi(false);
		midiPlug.opened(midi != nullptr, started);
	}
	bool const lookingAgain = options.lookAgainSeconds > 0 && (options.push2Display || options.push2Midi);
	if (!display && !mirror && !midi && !lookingAgain) {
		plugged_.set_value();
		return; // open() and create() said why; the PIC link stays with nothing connected
	}
	if (lookingAgain && ((options.push2Display && !display) || (options.push2Midi && !midi))) {
		std::printf("Push 2: not all there; looked for again every %.0f s\n", options.lookAgainSeconds);
	}
	stats_.pushFound = display != nullptr;
	stats_.displayOpens = display ? 1 : 0;
	stats_.mirrorOpen = mirror != nullptr;
	stats_.midiFound = midi != nullptr;
	stats_.midiOpens = midi ? 1 : 0;
	{
		std::optional<PushScreen> screen; // its thread is ordinary too, started from this one
		if (display) {
			screen.emplace(*display, options.repeatSeconds);
		}
		// The screen stopped (it waits for the frame it is sending), and what it did counted.
		auto const closeScreen = [&] {
			if (screen) {
				auto const counts = screen->stop();
				stats_.framesSent += counts.sent;
				stats_.framesFailed += counts.failed;
				stats_.framesReplaced += counts.replaced;
				screen.reset();
			}
		};
		DisplayFrame mirrorFrame; // what the HDMI mirror is given, drawn on again for each image
		std::optional<hdmi::MirrorPublisher> publisher;
		uint32_t kioskDrawsBefore = 0;
		if (mirror) {
			publisher.emplace(mirror->shared());
			kioskDrawsBefore = mirror->shared().kioskDraws.load(std::memory_order_relaxed);
		}
		// The WAV take (docs/ux/master-record.md): its state goes to the HDMI screen with the dashboard's data.
		std::optional<take::Take> wavTake;
		if (options.wav != nullptr) {
			wavTake.emplace(*options.wav, [](std::string const& line) { std::printf("%s\n", line.c_str()); });
		}
		hdmi::MirrorPublisher::DashboardSource dashboard = options.dashboard;
		if (dashboard && wavTake) {
			dashboard = [&wavTake, source = options.dashboard](hdmi::DashboardData& data) {
				source(data);
				take::View const& view = wavTake->view();
				data.wav = {.state = uint8_t(view.state), .gap = uint8_t(view.gap), .error = uint8_t(view.error)};
				data.wav.frames = view.frames;
				std::snprintf(data.wav.name, sizeof data.wav.name, "%s", view.stem.c_str());
				std::snprintf(data.wav.detail, sizeof data.wav.detail, "%s", view.detail.c_str());
			};
		}
		EngineFeed feed(options.levels, dashboard); // the one reader of the engine's levels
		uint8_t setupLedSent = 0;  // the Setup LED as last sent: the link's start blanks it
		double wavUpdatedAt = -1;  // the take's last look at the recorder
		std::string wavShown;      // what the take's overlay showed last: tag and banner
		std::vector<uint16_t> overlaid(mix::kPixels); // the Push's picture with the take's tag and banner on it
		MixPage mixPage;
		bool mixShown = false; // what the display shows: the Mix page, or the OLED
		bool oledDue = false;  // the OLED to be shown again: the Mix page just left
		auto showPicture = [&](PushScreen::Picture picture, double now) {
			stats_.mixPictures++;
			if (screen) {
				screen->show(picture);
			}
			if (publisher) {
				publisher->show(picture, now); // the HDMI mirror shows what the Push shows
			}
		};
		PushIo io(midi.get());
		Link link(io, factoryColors.kept()); // plugs into the PIC link, from this thread, which uses it from now on
		MidiInParser parser;
		uint64_t sysexDroppedBefore = 0; // by the parsers of ports that have gone
		LinkFromPush fromPush(link, options.logPush2Midi);
		// The start, one command at a time (Push 2 doc, General Command Format: "Before sending the next command the
		// host should wait for the reply, if any is expected, of the previous command. Otherwise, pending replies might
		// be dropped."): User mode, its reply, the identity request, its reply, then the link starts (the palette read,
		// one entry at a time, and the Push 2 blanked and shown what the firmware shows). Until then what the link sends
		// is held: not sent, only counted (the link's start shows it). A reply that hasn't come in options.replyTimeoutSeconds is given up on, with a line in the log.
		// A port found later (the Push 2 plugged in late, or back) gets the same start.
		enum class Starting { userMode, identity, started } starting = Starting::started;
		double commandSentAt = 0;
		auto const beginStart = [&] {
			io.hold(true);
			io.sendCommand(kUserMode);
			starting = Starting::userMode;
			commandSentAt = nowSeconds();
		};
		if (midi) {
			beginStart();
		}
		uint8_t lastAwaited = 0; // The palette entry awaited at the last pump, 0 for none
		double awaitedSince = 0;  // When it was asked for (again)
		plugged_.set_value(); // start() returns
		double lastPump = 0;
		PumpPace pace;
		while (!stopping_) {
			double const pumpAt = nowSeconds();
			if (stats_.pumps > 0) {
				stats_.worstPumpGapSeconds = std::max(stats_.worstPumpGapSeconds, pumpAt - lastPump);
			}
			lastPump = pumpAt;
			stats_.pumps++;
			// The Push 2 unplugged, or plugged in (late, or back): its display, then its MIDI port.
			if (options.push2Display) {
				switch (displayPlug.step(pumpAt, display && display->gone())) {
				case Replug::Step::close:
					closeScreen();
					display.reset();
					displayPlug.closed(pumpAt);
					std::printf("Push 2 display: gone; looked for again every %.0f s\n", options.lookAgainSeconds);
					break;
				case Replug::Step::open:
					display = openDisplay(true);
					displayPlug.opened(display != nullptr, pumpAt);
					if (display) {
						stats_.pushFound = true;
						stats_.displayOpens++;
						screen.emplace(*display, options.repeatSeconds);
						if (mixShown) { // the Mix page it showed: drawn again, as it may not change for a while
							screen->show(*mixPage.draw(link.mirror().oled, true));
						}
						else if (stats_.firmwareFrames > 0) {
							screen->show(link.mirror().oled); // what the firmware last showed: it won't draw it again
						}
						std::printf("Push 2 display: found\n");
					}
					break;
				case Replug::Step::none:
					break;
				}
			}
			if (options.push2Midi) {
				switch (midiPlug.step(pumpAt, midi && midi->gone())) {
				case Replug::Step::close:
					io.setPort(nullptr); // what the link sends from here on is dropped, and counted
					link.portGone();     // every pad and button it held released to the firmware: none will come
					link.stop();         // for the firmware's sake: note repeat off, every pad it holds released
					sysexDroppedBefore += parser.sysexDropped();
					midi.reset();
					starting = Starting::started;
					lastAwaited = 0;
					midiPlug.closed(pumpAt);
					std::printf("Push 2 MIDI: gone; looked for again every %.0f s\n", options.lookAgainSeconds);
					break;
				case Replug::Step::open:
					midi = openMidi(true);
					midiPlug.opened(midi != nullptr, pumpAt);
					if (midi) {
						stats_.midiFound = true;
						stats_.midiOpens++;
						parser = MidiInParser{};
						fromPush.forgetReplies();
						io.setPort(midi.get());
						beginStart();
						std::printf("Push 2 MIDI: found\n");
					}
					break;
				case Replug::Step::none:
					break;
				}
			}
			if (midi) {
				io.flush(); // what a full port held back last time
				readAll(*midi, parser, fromPush);
				bool const timedOut = pumpAt - commandSentAt > options.replyTimeoutSeconds;
				if (starting == Starting::userMode && (fromPush.modeReply == 1 || timedOut)) {
					if (fromPush.modeReply == 1) {
						std::printf("Push 2 MIDI: User mode set\n");
					}
					else {
						std::printf("Push 2 MIDI: no User mode reply in %.0f ms; going on\n", options.replyTimeoutSeconds * 1e3);
					}
					io.sendCommand(kIdentityRequest);
					starting = Starting::identity;
					commandSentAt = nowSeconds();
				}
				else if (starting == Starting::identity && (!fromPush.identityReply.empty() || timedOut)) {
					auto const& id = fromPush.identityReply;
					if (!id.empty()) {
						// Push 2 doc, Device Inquiry Reply: bytes 12 and 13 the major and minor software revision, 14
						// and 15 the build, 7 bits each, LSB first.
						std::printf("Push 2 MIDI: identity: firmware %d.%d build %d\n", id[12], id[13], id[14] | id[15] << 7);
					}
					else {
						std::printf("Push 2 MIDI: no identity reply in %.0f ms; going on\n", options.replyTimeoutSeconds * 1e3);
					}
					io.hold(false);
					link.start(); // the Push 2 blanked, then shown what the firmware shows; the palette read
					setupLedSent = 0;
					starting = Starting::started;
					std::printf("Push 2 MIDI: surface link started\n");
				}
				// A palette reply lost: the same entry asked for again once no reply has come for the timeout, a few times
				// (PushPalette::retry()), then the read is given up, with a line in the log.
				uint8_t const awaited = link.palette().awaited();
				if (awaited != lastAwaited) {
					lastAwaited = awaited;
					awaitedSince = pumpAt;
				}
				else if (awaited != 0 && pumpAt - awaitedSince > options.replyTimeoutSeconds) {
					link.retryPaletteRead();
					awaitedSince = pumpAt;
					if (link.palette().gaveUp()) {
						std::printf("Push 2 MIDI: no reply for palette entry %d after %d tries; the palette is left as it is\n",
						            awaited, PushPalette::kRetries + 1);
					}
				}
				factoryColors.look(link.palette());
			}
			bool const newOled = link.pump();
			if (newOled) {
				stats_.firmwareFrames++;
			}
			auto const& oled = link.mirror().oled;
			double const now = nowSeconds();
			// The WAV take: the combo, the recorder's status ten times a second, and (below) the Setup LED.
			bool wavOverlay = false;
			bool wavChanged = false;
			if (wavTake) {
				for (int combos = link.takeWavCombos(); combos > 0; combos--) {
					wavTake->combo(now);
				}
				if (now - wavUpdatedAt >= 0.1) {
					wavUpdatedAt = now;
					wavTake->update(now);
				}
				take::View const& view = wavTake->view();
				std::string const banner = wavTake->banner(now);
				wavOverlay = view.state != take::State::idle || !banner.empty();
				std::string const shown = wavOverlay ? std::to_string(int(view.state)) + "/" + std::to_string(view.gap)
				                                           + "/" + std::to_string(int(view.error)) + "/"
				                                           + take::elapsed(view.frames) + "/" + banner
				                                     : std::string();
				wavChanged = shown != wavShown;
				wavShown = shown;
			}
			// The Setup LED, its one writer (docs/ux/push-button-leds.md section 3.2), take or no take: dim, bright while
			// held, the take's pattern while one is under way. The link's start blanks it, and setupLedSent with it.
			if (midi && starting == Starting::started) {
				bool const held = link.setupHeld();
				uint8_t const led = wavTake ? wavTake->setupLed(now, held) : take::idleSetupLed(held);
				if (led != setupLedSent) {
					io.send({0xB0, mapping::kSetupCC, led});
					setupLedSent = led;
				}
			}
			// The take's tag and banner over a picture of the Push's, given out in its place.
			auto const overlay = [&](PushScreen::Picture picture, bool mix) {
				std::copy(picture.begin(), picture.end(), overlaid.begin());
				take::Pixels pixels(overlaid.data(), overlaid.size());
				if (mix && wavTake->view().state != take::State::idle) {
					take::drawSongBesideTag(pixels, mixPage.song());
				}
				take::drawTag(pixels, wavTake->view());
				if (std::string const banner = wavTake->banner(now); !banner.empty()) {
					take::drawBanner(pixels, banner);
				}
				return PushScreen::Picture(overlaid.data(), overlaid.size());
			};
			bool const read = feed.tick(now);
			if (read) {
				if (auto const readings = feed.take(EngineFeed::Reader::hdmi); readings && publisher) {
					publisher->readings(*readings);
				}
				if (auto const readings = feed.take(EngineFeed::Reader::push)) {
					mixPage.read(*readings, options.popup ? options.popup() : popup_text::State{}, link.windowLeft(), now);
				}
			}
			// Drawn with each reading, and with each new OLED while the page docks it (a menu's scrolling keeps up).
			if (mixShown && link.mixShown() && (read || wavChanged || (newOled && mixPage.docked()))) {
				if (auto const picture = mixPage.draw(oled, wavChanged)) {
					showPicture(wavOverlay ? overlay(*picture, true) : *picture, now);
				}
			}
			if (link.mixShown() != mixShown) { // Mix pressed: the page or the OLED at once
				mixShown = link.mixShown();
				if (mixShown) {
					auto const picture = *mixPage.draw(oled, true);
					showPicture(wavOverlay ? overlay(picture, true) : picture, now);
				}
				else {
					oledDue = true;
				}
			}
			if (!mixShown && wavTake && (wavOverlay || wavChanged)
			    && (std::exchange(oledDue, false) || newOled || wavChanged)) {
				if (wavOverlay) { // the OLED as a picture, the tag and banner over it
					take::Pixels pixels(overlaid.data(), overlaid.size());
					take::drawOled(pixels, oled);
					showPicture(overlay(PushScreen::Picture(overlaid.data(), overlaid.size()), false), now);
				}
				else {
					oledDue = true; // the overlay gone: the OLED itself, below
				}
			}
			if (!mixShown && !wavOverlay && (std::exchange(oledDue, false) || newOled)) {
				if (screen) {
					screen->show(oled);
				}
				if (publisher) {
					mirrorFrame.draw(oled);
					publisher->show(mirrorFrame.bytes(), now);
				}
			}
			if (publisher) {
				publisher->tick(now);
			}
			// Until the next pump: what the Push 2 sends is played on the firmware as it arrives, and nothing else done.
			pace.pumped(paceNow());
			while (!stopping_) {
				auto const [what, atMost] = pace.next(paceNow());
				if (what == PumpPace::Do::pump) {
					break;
				}
				if (what == PumpPace::Do::sleep || !midi) {
					std::this_thread::sleep_for(atMost);
				}
				else if (midi->wait(atMost)) {
					readAll(*midi, parser, fromPush);
					link.sendToFirmware();
					pace.read(paceNow());
					stats_.readsBetweenPumps++;
				}
			}
		}
		if (screen) {
			screen->requestStop(); // no repeats while the MIDI below goes out, nor after Live mode; waited for after it
		}
		if (midi) {
			io.hold(false); // a start cut short: the stop's messages go out all the same
			link.stop();    // the palette put back, then the Push 2 blanked
			io.sendLast(kLiveMode); // last, past the queue's bound: the Push 2 back to Live, as Ableton expects it
			// What waits goes out, and out of the port's buffer to the driver, before the port closes (closing could drop
			// it; the port then waits for the driver's transfers under way), within one deadline for the whole stop: the
			// board's guard kills the run 2 s after its SIGTERM.
			// A port that is gone is not waited for.
			double const deadline = nowSeconds() + kStopDeadlineSeconds;
			bool sent = false;
			while (!(sent = io.flush() && midi->outputEmpty()) && !midi->gone() && nowSeconds() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			if (!sent) {
				std::printf("Push 2 MIDI: stop cut short: %zu messages unsent\n", io.queued());
			}
			stats_.midiOutUnsent = io.queued();
		}
		// Whatever ports there were (one that went and never came back, too)
		stats_.midiOutDropped = io.queueFullDrops;
		stats_.midiOutBeforeStart = io.beforeStart;
		stats_.midiIn = fromPush.messages;
		stats_.sysexIn = fromPush.sysexes;
		stats_.midiInDropped = sysexDroppedBefore + parser.sysexDropped();
		stats_.midiOut = io.messagesOut;
		stats_.sysexOut = io.sysexOut;
		stats_.midiDropped = io.dropped;
		stats_.picBytesLost = link.picBytesLost();
		closeScreen(); // waits for the frame it is sending
		if (mirror) {
			stats_.kioskDraws = mirror->shared().kioskDraws.load(std::memory_order_relaxed) - kioskDrawsBefore;
		}
	}
	stats_.seconds = nowSeconds() - started;
}

} // namespace surface
