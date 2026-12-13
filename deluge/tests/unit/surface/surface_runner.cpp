#include "surface_runner.h"
#include "display_out.h"
#include "display_thread.h"
#include "hdmi_shm.h"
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

// The Push 2 as the surface link sees it, displays only: frames go through the display seam, MIDI and sysex are
// dropped.
class DisplayOnlyIo : public Push2Io {
public:
	explicit DisplayOnlyIo(DisplayOut& displays) : displays_(displays) {}
	void send(MidiMessage) override { dropped++; }
	void sendSysex(std::span<uint8_t const>) override { dropped++; }
	void sendDisplayFrame(std::span<uint8_t const> frame) override {
		frames++;
		displays_.show(frame, nowSeconds());
	}
	uint64_t dropped = 0;
	uint64_t frames = 0;

private:
	DisplayOut& displays_;
};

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
	if (!display && !mirror) {
		plugged_.set_value();
		return; // open() and create() said why; the PIC link stays with nothing connected
	}
	stats_.pushFound = display != nullptr;
	stats_.mirrorOpen = mirror != nullptr;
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
		DisplayOnlyIo io(displays);
		Link link(io); // plugs into the PIC link, from this thread, which uses it from now on
		plugged_.set_value(); // start() returns
		double lastPump = 0;
		while (!stopping_) {
			double const pumpAt = nowSeconds();
			if (stats_.pumps > 0) {
				stats_.worstPumpGapSeconds = std::max(stats_.worstPumpGapSeconds, pumpAt - lastPump);
			}
			lastPump = pumpAt;
			stats_.pumps++;
			link.pump();
			displays.tick(nowSeconds());
			std::this_thread::sleep_for(kPumpEvery);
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
