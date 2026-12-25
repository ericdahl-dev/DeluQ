#include "surface_runner.h"
#include "engine_feed.h"
#include "note_repeat.h"
#include "hdmi_shm.h"
#include "push2_rawmidi.h"
#include "push2_frame.h"
#include "push2_usb.h"
#include "push_mix_page.h"
#include "push_palette_file.h"
#include "pump_pace.h"
#include "push_screen.h"
#include "push_session.h"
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

// What waits to go to the Push 2's MIDI port, whole messages in order: a port that takes part of one (its buffer filling)
// gets the rest at the next flush(), so the wire never carries part of a message followed by another. The queue is bounded;
// a message that finds it full is dropped and counted. Never waits.
class PushQueue {
public:
	/// Messages the queue holds at most: a whole palette (63 sets and a reapply) and a window repaint (64 pads) many
	/// times over.
	static constexpr size_t kMaxQueued = 1024;

	/// The Push 2's MIDI port has gone (null), or is back: what waited for the old one is forgotten.
	void setPort(MidiPort* midi) {
		midi_ = midi;
		queue_.clear();
		headSent_ = 0;
		missed_ = false;
	}
	/// Queues the messages, and offers the port what waits. last: the stop's, queued however full the queue is.
	void send(WireMessages const& messages, bool last = false) {
		if (!midi_) {
			return;
		}
		for (size_t i = 0; i < messages.size(); i++) {
			auto const bytes = messages[i];
			if (queue_.size() >= kMaxQueued) {
				flush();
			}
			if (queue_.size() >= kMaxQueued && !last) {
				dropped++;
				missed_ = true;
				continue;
			}
			queue_.emplace_back(bytes.begin(), bytes.end());
		}
		flush();
	}
	/// Offers the port what waits, in order, as much as it takes now: whether everything has gone.
	bool flush() {
		while (midi_ && !queue_.empty()) {
			auto const& head = queue_.front();
			size_t const n = midi_->write(std::span(head).subspan(headSent_));
			headSent_ += n;
			if (headSent_ < head.size()) {
				if (n == 0) {
					return false; // the port's buffer is full: the rest waits for the next flush
				}
				continue;
			}
			(head[0] == 0xF0 ? sysexOut : messagesOut)++;
			queue_.pop_front();
			headSent_ = 0;
		}
		return true;
	}
	size_t queued() const { return queue_.size(); }
	/// Whether messages were dropped since the last time this said so, and the queue has emptied since: the port takes
	/// bytes again, and the Push 2 can be told what it missed.
	bool missedSome() { return queue_.empty() && std::exchange(missed_, false); }

	uint64_t messagesOut = 0;
	uint64_t sysexOut = 0;
	uint64_t dropped = 0; ///< Messages that found the queue full

private:
	MidiPort* midi_ = nullptr;
	std::deque<std::vector<uint8_t>> queue_;
	size_t headSent_ = 0; ///< Bytes of the queue's first message the port has taken
	bool missed_ = false;
};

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
	void read(hdmi::EngineReadings const& readings, popup_text::State const& popup, PushSession const& push, double now) {
		mix::Input input;
		input.engine = readings.hasDashboard && readings.dashboard.statusRead;
		input.status = readings.dashboard.status;
		std::copy(std::begin(readings.dashboard.peaks), std::end(readings.dashboard.peaks), input.peaks.begin());
		input.underruns = readings.underruns;
		input.outputPeak = readings.outputPeak;
		input.audioSeconds = readings.audioSeconds;
		input.seconds = readings.seconds;
		input.popup = popup;
		input.window = push.windowLeft();
		input.pans = push.mixParam() == command_path::Param::pan;
		model_.update(input, now);
	}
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
		Link link; // plugs into the PIC link, from this thread, which uses it from now on
		PushSession session(link.panel(), &note_repeat::surfaceRepeater(), factoryColors.kept(),
		                    {.replyTimeoutSeconds = options.replyTimeoutSeconds, .logInput = options.logPush2Midi});
		PushQueue toPush;
		toPush.setPort(midi.get());
		unsigned connections = midi ? 1 : 0;   // numbers given out, one for each port found
		unsigned connection = connections;     // the port's, as the session knows it; 0 for none
		int wavCombos = 0;                     // pressed since the take was last told
		auto const carryOut = [&](PushSession::Out const& out) {
			for (auto const& line : out.log) {
				std::printf("%s\n", line.c_str());
			}
			wavCombos += out.wavCombos;
			toPush.send(out.toPush);
		};
		// Everything that has arrived on the port, played on the front panel. With nothing, or no port, the session still
		// sees which port there is.
		auto const readAll = [&] {
			uint8_t bytes[256];
			size_t n = 0;
			do {
				n = midi ? midi->read(bytes) : 0;
				carryOut(session.fromPush(connection, std::span(bytes, n), nowSeconds()));
			} while (n > 0);
		};
		readAll(); // a port found: its start begins, so that a stop right after this still gives it its goodbye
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
					toPush.setPort(nullptr);
					midi.reset();
					connection = 0;
					midiPlug.closed(pumpAt);
					std::printf("Push 2 MIDI: gone; looked for again every %.0f s\n", options.lookAgainSeconds);
					break;
				case Replug::Step::open:
					midi = openMidi(true);
					midiPlug.opened(midi != nullptr, pumpAt);
					if (midi) {
						stats_.midiFound = true;
						stats_.midiOpens++;
						toPush.setPort(midi.get());
						connection = ++connections;
						std::printf("Push 2 MIDI: found\n");
					}
					break;
				case Replug::Step::none:
					break;
				}
			}
			toPush.flush(); // what a full port held back last time
			if (toPush.missedSome()) {
				// Which messages it missed isn't known: a new number for the same port, and it is shown everything again.
				connection = ++connections;
				stats_.shownAgain++;
				std::printf("Push 2 MIDI: messages for it were dropped while its port was full: shown everything again\n");
			}
			readAll();
			PushSession::In in{.connection = connection, .firmware = link.pump(nowSeconds())};
			bool const newOled = in.firmware.changes.oled;
			if (newOled) {
				stats_.firmwareFrames++;
			}
			auto const& oled = link.mirror().oled;
			double const now = nowSeconds();
			// The WAV take: the combo, and the recorder's status ten times a second.
			bool wavOverlay = false;
			bool wavChanged = false;
			if (wavTake) {
				for (; wavCombos > 0; wavCombos--) {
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
			// The take's tag and banner over a picture of the Push's, given out in its place.
			auto const overlay = [&](PushScreen::Picture picture) {
				std::copy(picture.begin(), picture.end(), overlaid.begin());
				take::Pixels pixels(overlaid.data(), overlaid.size());
				take::drawTag(pixels, wavTake->view());
				if (std::string const banner = wavTake->banner(now); !banner.empty()) {
					take::drawBanner(pixels, banner);
				}
				return PushScreen::Picture(overlaid.data(), overlaid.size());
			};
			bool const read = feed.tick(now);
			std::optional<hdmi::EngineReadings> forPush;
			if (read) {
				if (auto const readings = feed.take(EngineFeed::Reader::hdmi); readings && publisher) {
					publisher->readings(*readings);
				}
				forPush = feed.take(EngineFeed::Reader::push);
				if (forPush && forPush->hasDashboard && forPush->dashboard.statusRead) {
					in.tracks = mix::trackKeys(forPush->dashboard.status);
					{
						engine_status::Status const& status = forPush->dashboard.status;
						bool resettable = false;
						for (engine_status::DeviceControl const& control : status.device.controls) {
							resettable = resettable || (control.name[0] != 0
							                            && control.state != engine_status::DeviceControl::State::unset);
						}
						in.device = {.track = status.currentTrack, .engine = status.device.engine, .resettable = resettable};
					}
				}
			}
			in.take = wavTake ? &*wavTake : nullptr;
			carryOut(session.step(in, now));
			if (midi) {
				factoryColors.look(session.palette());
			}
			if (forPush) {
				mixPage.read(*forPush, options.popup ? options.popup() : popup_text::State{}, session, now);
			}
			// Drawn with each reading, and with each new OLED while the page docks it (a menu's scrolling keeps up).
			if (mixShown && session.mixShown() && (read || wavChanged || (newOled && mixPage.docked()))) {
				if (auto const picture = mixPage.draw(oled, wavChanged)) {
					showPicture(wavOverlay ? overlay(*picture) : *picture, now);
				}
			}
			if (session.mixShown() != mixShown) { // Mix pressed: the page or the OLED at once
				mixShown = session.mixShown();
				if (mixShown) {
					auto const picture = *mixPage.draw(oled, true);
					showPicture(wavOverlay ? overlay(picture) : picture, now);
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
					showPicture(overlay(PushScreen::Picture(overlaid.data(), overlaid.size())), now);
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
					readAll();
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
			auto const& goodbye = session.goodbye(); // the palette put back, the Push 2 blanked, then Live mode
			link.sendToFirmware(); // what it let go of
			toPush.send(goodbye.toPush, true);
			// What waits goes out, and out of the port's buffer to the driver, before the port closes (closing could drop
			// it; the port then waits for the driver's transfers under way), within one deadline for the whole stop: the
			// board's guard kills the run 2 s after its SIGTERM.
			// A port that is gone is not waited for.
			double const deadline = nowSeconds() + kStopDeadlineSeconds;
			bool sent = false;
			while (!(sent = toPush.flush() && midi->outputEmpty()) && !midi->gone() && nowSeconds() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			if (!sent) {
				std::printf("Push 2 MIDI: stop cut short: %zu messages unsent\n", toPush.queued());
			}
			stats_.midiOutUnsent = toPush.queued();
		}
		// Whatever ports there were (one that went and never came back, too)
		auto const counts = session.counts();
		stats_.midiOutDropped = toPush.dropped;
		stats_.midiIn = counts.messages;
		stats_.sysexIn = counts.sysexes;
		stats_.midiInDropped = counts.sysexDropped;
		stats_.midiOut = toPush.messagesOut;
		stats_.sysexOut = toPush.sysexOut;
		stats_.picBytesLost = link.picBytesLost();
		closeScreen(); // waits for the frame it is sending
		if (mirror) {
			stats_.kioskDraws = mirror->shared().kioskDraws.load(std::memory_order_relaxed) - kioskDrawsBefore;
		}
	}
	stats_.seconds = nowSeconds() - started;
}

} // namespace surface
