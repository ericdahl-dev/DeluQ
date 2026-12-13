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
// are dropped if there is none.
class PushIo : public Push2Io {
public:
	PushIo(DisplayOut& displays, MidiPort* midi) : displays_(displays), midi_(midi) {}
	void send(MidiMessage message) override {
		if (!midi_) {
			dropped++;
			return;
		}
		uint8_t const bytes[3] = {message.status, message.data1, message.data2};
		if (write(bytes)) {
			messagesOut++;
		}
	}
	void sendSysex(std::span<uint8_t const> message) override {
		if (!midi_) {
			dropped++;
			return;
		}
		if (write(message)) {
			sysexOut++;
		}
	}
	void sendDisplayFrame(std::span<uint8_t const> frame) override {
		frames++;
		displays_.show(frame, nowSeconds());
	}
	uint64_t dropped = 0;
	uint64_t frames = 0;
	uint64_t messagesOut = 0;
	uint64_t sysexOut = 0;
	uint64_t writeFailures = 0;

private:
	// Whether the port took the whole message. Fewer bytes than offered: the rest is offered again, as long as the port
	// takes something; one that takes nothing has a full buffer, and the message is a failure. Never waits.
	bool write(std::span<uint8_t const> bytes) {
		size_t sent = 0;
		for (size_t n = 1; sent < bytes.size() && n > 0;) {
			n = midi_->write(bytes.subspan(sent));
			sent += n;
		}
		if (sent < bytes.size()) {
			writeFailures++;
			return false;
		}
		return true;
	}

	DisplayOut& displays_;
	MidiPort* midi_;
};

// What the Push 2 sends, parsed, played on the link; each message printed first, if asked (from this thread, the
// runner's, never the audio thread).
class LinkFromPush : public MidiInSink {
public:
	LinkFromPush(Link& link, bool log) : link_(link), log_(log) {}
	void message(MidiMessage message) override {
		messages++;
		if (log_) {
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
			            io.writeFailures == 0 ? "set" : "NOT set (the port took nothing)");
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
				readAll(*midi, parser, fromPush);
			}
			link.pump();
			displays.tick(nowSeconds());
			std::this_thread::sleep_for(kPumpEvery);
		}
		if (midi) {
			link.stop(); // the palette put back
			stats_.midiIn = fromPush.messages;
			stats_.sysexIn = fromPush.sysexes;
			stats_.midiInDropped = parser.sysexDropped();
			stats_.midiOut = io.messagesOut;
			stats_.sysexOut = io.sysexOut;
			stats_.midiWriteFailures = io.writeFailures;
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
