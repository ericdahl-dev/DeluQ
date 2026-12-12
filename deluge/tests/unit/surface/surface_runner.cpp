#include "surface_runner.h"
#include "push2_display.h"
#include "push2_usb.h"
#include "surface_link.h"
#include <chrono>
#include <cstdio>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

namespace surface {
namespace {
double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The Push 2 as the surface link sees it, display only: frames go to the writer, MIDI and sysex are dropped.
class DisplayOnlyIo : public Push2Io {
public:
	explicit DisplayOnlyIo(DisplayWriter& writer) : writer_(writer) {}
	void send(MidiMessage) override { dropped++; }
	void sendSysex(std::span<uint8_t const>) override { dropped++; }
	void sendDisplayFrame(std::span<uint8_t const> frame) override {
		frames++;
		writer_.show(frame, nowSeconds());
	}
	uint64_t dropped = 0;
	uint64_t frames = 0;

private:
	DisplayWriter& writer_;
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
	stopping_ = false;
	stats_ = {};
	thread_ = std::thread([this, options] { run(options); });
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
	auto display = Push2UsbDisplay::open();
	if (!display) {
		return; // open() said why; the PIC link stays with nothing connected
	}
	stats_.pushFound = true;
	double const started = nowSeconds();
	{
		DisplayWriter writer(*display, options.repeatSeconds);
		DisplayOnlyIo io(writer);
		Link link(io); // plugs into the PIC link, from this thread, which uses it from now on
		while (!stopping_) {
			link.pump();
			writer.tick(nowSeconds());
			std::this_thread::sleep_for(kPumpEvery);
		}
		stats_.firmwareFrames = io.frames;
		stats_.midiDropped = io.dropped;
		stats_.framesSent = writer.counts().sent;
		stats_.framesFailed = writer.counts().failed;
	}
	stats_.seconds = nowSeconds() - started;
}

} // namespace surface
