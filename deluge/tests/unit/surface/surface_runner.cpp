#include "surface_runner.h"
#include "display_out.h"
#include "display_thread.h"
#include "hdmi_shm.h"
#include "midi_in.h"
#include "push2_rawmidi.h"
#include "push2_display.h"
#include "push2_usb.h"
#include "surface_link.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <optional>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

namespace surface {
namespace {
double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The Push 2 as the surface link sees it: frames go through the display seam; MIDI and sysex go to its MIDI port, or
// are dropped if there is none. Messages for the port wait in a queue, in order, and go out whole: a port that takes
// part of one (its buffer filling) gets the rest at the next flush(), so the wire never carries part of a message
// followed by another. The queue is bounded; a message that finds it full is dropped and counted. Never waits.
class PushIo : public Push2Io {
public:
	/// Messages the queue holds at most: a whole palette (63 sets and a reapply) and a window repaint (64 pads) many
	/// times over.
	static constexpr size_t kMaxQueued = 1024;

	PushIo(DisplayOut& displays, MidiPort* midi) : displays_(displays), midi_(midi) {}
	void send(MidiMessage message) override {
		uint8_t const bytes[3] = {message.status, message.data1, message.data2};
		enqueue(bytes, false);
	}
	void sendSysex(std::span<uint8_t const> message) override { enqueue(message, true); }
	void sendDisplayFrame(std::span<uint8_t const> frame) override {
		frames++;
		displays_.show(frame, nowSeconds());
	}
	/// Offers the port what waits, in order, as much as it takes now: whether the queue is empty.
	bool flush() {
		while (!queue_.empty()) {
			Queued const& head = queue_.front();
			size_t const n = midi_->write(std::span(head.bytes).subspan(headSent_));
			headSent_ += n;
			if (headSent_ < head.bytes.size()) {
				if (n == 0) {
					return false; // the port's buffer is full: the rest waits for the next flush
				}
				continue;
			}
			(head.sysex ? sysexOut : messagesOut)++;
			queue_.pop_front();
			headSent_ = 0;
		}
		return true;
	}
	size_t queued() const { return queue_.size(); }

	uint64_t dropped = 0;        ///< No port: every message
	uint64_t frames = 0;
	uint64_t messagesOut = 0;
	uint64_t sysexOut = 0;
	uint64_t queueFullDrops = 0; ///< Messages that found the queue full

private:
	struct Queued {
		std::vector<uint8_t> bytes;
		bool sysex;
	};
	void enqueue(std::span<uint8_t const> bytes, bool sysex) {
		if (!midi_) {
			dropped++;
			return;
		}
		if (queue_.size() >= kMaxQueued) {
			queueFullDrops++;
			return;
		}
		queue_.push_back({{bytes.begin(), bytes.end()}, sysex});
		flush();
	}

	DisplayOut& displays_;
	MidiPort* midi_;
	std::deque<Queued> queue_;
	size_t headSent_ = 0; ///< Bytes of the queue's first message the port has taken
};

// What the Push 2 sends, parsed, played on the link; each message but channel pressure printed first, if asked (from this thread, the
// runner's, never the audio thread).
class LinkFromPush : public MidiInSink {
public:
	LinkFromPush(Link& link, bool log) : link_(link), log_(log) {}
	void message(MidiMessage message) override {
		messages++;
		if (log_ && (message.status & 0xF0) != 0xD0) { // not channel pressure: a held pad sends a stream of it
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
		link_.fromPushSysex(message);
	}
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

/// Push 2 doc, MIDI Mode: Set MIDI Mode (command 0A), mode 1, User.
constexpr uint8_t kUserMode[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
/// Push 2 doc, Device Inquiry: the identity request. Its reply (F0 7E 01 06 02 00 21 1D ..., 23 bytes) shows in the log.
constexpr uint8_t kIdentityRequest[] = {0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};

// This thread an ordinary one, below the audio thread, even if it was started from a real-time one.
void makeThisThreadOrdinary() {
	sched_param const ordinary{.sched_priority = 0};
	pthread_setschedparam(pthread_self(), SCHED_OTHER, &ordinary);
	setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
}

constexpr auto kPumpEvery = std::chrono::milliseconds(5);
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
	std::unique_ptr<DisplaySink> display;
	if (options.push2Display) {
		display = options.openPush2Display ? options.openPush2Display() : Push2UsbDisplay::open();
	}
	auto mirror = options.hdmiMirror ? hdmi::MappedMirror::create() : nullptr;
	std::unique_ptr<MidiPort> midi;
	if (options.push2Midi) {
		midi = options.openPush2Midi ? options.openPush2Midi() : openPush2UserPort();
	}
	if (!display && !mirror && !midi) {
		plugged_.set_value();
		return; // open() and create() said why; the PIC link stays with nothing connected
	}
	stats_.pushFound = display != nullptr;
	stats_.mirrorOpen = mirror != nullptr;
	stats_.midiFound = midi != nullptr;
	double const started = nowSeconds();
	{
		DisplayFanOut displays;
		std::optional<DisplayWriter> writer;
		std::optional<DisplayThread> pushThread; // the writer on a thread of its own: the pump never waits on its USB
		if (display) {
			writer.emplace(*display, options.repeatSeconds);
			pushThread.emplace(*writer);
			displays.add(*pushThread);
		}
		std::optional<hdmi::MirrorPublisher> publisher;
		uint32_t kioskDrawsBefore = 0;
		if (mirror) {
			auto levels = options.levels ? options.levels : [] { return hdmi::EngineLevels{}; };
			publisher.emplace(mirror->shared(), int32_t(getpid()), std::move(levels));
			displays.add(*publisher);
			kioskDrawsBefore = mirror->shared().kioskDraws.load(std::memory_order_relaxed);
		}
		PushIo io(displays, midi.get());
		Link link(io); // plugs into the PIC link, from this thread, which uses it from now on
		MidiInParser parser;
		LinkFromPush fromPush(link, options.logPush2Midi);
		if (midi) {
			io.sendSysex(kUserMode);
			io.sendSysex(kIdentityRequest);
			link.start(); // the palette read, and the sidebar's colors
			std::printf("Push 2 MIDI: User mode %s, surface link started\n",
			            io.sysexOut > 0 ? "set" : "waiting (the port's buffer is full)");
		}
		plugged_.set_value(); // start() returns
		double lastPump = 0;
		while (!stopping_) {
			double const pumpAt = nowSeconds();
			if (stats_.pumps > 0) {
				stats_.worstPumpGapSeconds = std::max(stats_.worstPumpGapSeconds, pumpAt - lastPump);
			}
			lastPump = pumpAt;
			stats_.pumps++;
			if (midi) {
				io.flush(); // what a full port held back last time
				readAll(*midi, parser, fromPush);
			}
			link.pump();
			displays.tick(nowSeconds());
			std::this_thread::sleep_for(kPumpEvery);
		}
		if (midi) {
			link.stop(); // the palette put back
			// What waits goes out before the port closes (the palette, 63 sets of 17 bytes), for up to a second.
			for (int i = 0; i < 1000 && !io.flush(); i++) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			stats_.midiOutUnsent = io.queued();
			stats_.midiOutDropped = io.queueFullDrops;
			stats_.midiIn = fromPush.messages;
			stats_.sysexIn = fromPush.sysexes;
			stats_.midiInDropped = parser.sysexDropped();
			stats_.midiOut = io.messagesOut;
			stats_.sysexOut = io.sysexOut;
		}
		stats_.firmwareFrames = io.frames;
		stats_.midiDropped = io.dropped;
		stats_.picBytesLost = link.picBytesLost();
		if (writer) {
			stats_.framesReplaced = pushThread->framesReplaced();
			pushThread.reset(); // waits for the frame it is sending: the writer's counts are final
			stats_.framesSent = writer->counts().sent;
			stats_.framesFailed = writer->counts().failed;
		}
		if (mirror) {
			stats_.kioskDraws = mirror->shared().kioskDraws.load(std::memory_order_relaxed) - kioskDrawsBefore;
		}
	}
	stats_.seconds = nowSeconds() - started;
}

} // namespace surface
