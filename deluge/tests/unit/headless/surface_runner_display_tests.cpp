// What the Push 2's display and the HDMI mirror get for an OLED frame the firmware queues, through the whole surface
// runner: the bytes pinned from the documented format (display_pin.h). Needs only the serial ports module and the
// surface adapter, not the firmware: HeadlessTests runs it, and so does ThreadTests (../../threads), under
// ThreadSanitizer.
#include "CppUTest/TestHarness.h"
extern "C" {
#include "drivers/oled/oled.h"
}
#include "display_pin.h"
#include "hdmi_shm.h"
#include "master_record.h"
#include "surface_runner.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace {
struct BorrowedSink : surface::DisplaySink {
	explicit BorrowedSink(surface::DisplaySink& s) : sink(s) {}
	bool write(std::span<uint8_t const> transfer) override { return sink.write(transfer); }
	surface::DisplaySink& sink;
};

/// A display that counts the frames begun (their headers).
struct CountingSink : surface::DisplaySink {
	bool write(std::span<uint8_t const> transfer) override {
		begun += transfer.size() == surface::kDisplayFrameHeader.size() ? 1 : 0;
		return true;
	}
	std::atomic<int> begun{0};
};

/// The Push 2's MIDI port with a driver that never finishes sending, so the runner's stop waits out its whole deadline;
/// it notes how many frames the display had begun when the Live mode command came (Push 2 doc, MIDI Mode: mode 0).
struct StuckPort : surface::MidiPort {
	explicit StuckPort(CountingSink const& d) : display(d) {}
	size_t read(std::span<uint8_t> /*into*/) override { return 0; }
	size_t write(std::span<uint8_t const> bytes) override {
		constexpr uint8_t kLive[] = {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
		if (std::ranges::equal(bytes, kLive)) {
			begunAtLiveMode = display.begun.load();
		}
		return bytes.size();
	}
	bool outputEmpty() override { return false; }
	CountingSink const& display;
	static inline std::atomic<int> begunAtLiveMode{-1}; ///< Static: the runner destroys the port before the test looks
};

/// The Push 2's MIDI port, played from the test: bytes queued are read by the runner; whatever it sends is taken.
struct PlayedPort : surface::MidiPort {
	size_t read(std::span<uint8_t> into) override {
		std::lock_guard lock(mutex);
		size_t n = 0;
		while (n < into.size() && !queued.empty()) {
			into[n++] = queued.front();
			queued.pop_front();
		}
		return n;
	}
	size_t write(std::span<uint8_t const> bytes) override { return bytes.size(); }
	bool outputEmpty() override { return true; }
	void play(std::initializer_list<uint8_t> bytes) {
		std::lock_guard lock(mutex);
		queued.insert(queued.end(), bytes);
	}
	std::mutex mutex;
	std::deque<uint8_t> queued;
};
struct BorrowedPlayedPort : surface::MidiPort {
	explicit BorrowedPlayedPort(PlayedPort& p) : port(p) {}
	size_t read(std::span<uint8_t> into) override { return port.read(into); }
	size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
	bool outputEmpty() override { return port.outputEmpty(); }
	PlayedPort& port;
};

/// Waits (up to 2 s) until the sink has this many whole frames; the frames then.
std::vector<uint64_t> waitForFrames(display_pin::HashingSink const& sink, size_t count) {
	for (int i = 0; i < 2000 && sink.frames().size() < count; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return sink.frames();
}

// The Push can finish first. The mirror counts pictures across runner starts.
bool waitForMirror(surface::hdmi::SharedMirror const& mirror, surface::hdmi::MirrorSnapshot& shown, uint64_t frames) {
	for (int i = 0; i < 2000; i++) {
		if (surface::hdmi::readMirror(mirror, shown) && shown.frames >= frames) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return false;
}
} // namespace

TEST_GROUP(SurfaceRunnerDisplay){};

// Each image queued goes to the Push 2's display as the header and its frame, byte for byte; and the HDMI mirror holds
// the last one's pixels.
TEST(SurfaceRunnerDisplay, EachOledImageQueuedReachesThePush2AndTheMirrorAsPinned) {
	for (auto const& pin : display_pin::pins()) {
		display_pin::HashingSink sink;
		surface::Runner runner;
		runner.start({.hdmiMirror = true, .openPush2Display = [&sink] {
			              return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(sink));
		              }});
		enqueueOLEDFrame(pin.image.data());
		for (int i = 0; i < 2000 && sink.frames().empty(); i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		auto const stats = runner.stop();

		CHECK_EQUAL(1, stats.firmwareFrames);
		auto const frames = sink.frames();
		CHECK_TEXT(!frames.empty(), pin.name);
		for (auto const frame : frames) {
			CHECK_TEXT(frame == pin.wire, pin.name);
		}
		CHECK_EQUAL(0, sink.misplaced());

		CHECK(stats.mirrorOpen);
		auto const mirror = surface::hdmi::MappedMirror::open();
		CHECK(mirror != nullptr);
		surface::hdmi::MirrorSnapshot shown;
		CHECK(surface::hdmi::readMirror(mirror->shared(), shown));
		std::vector<uint8_t> pixels;
		for (uint16_t const pixel : shown.pixels) {
			pixels.push_back(static_cast<uint8_t>(pixel));
			pixels.push_back(static_cast<uint8_t>(pixel >> 8));
		}
		CHECK_TEXT(display_pin::hash(pixels) == pin.pixels, pin.name);
	}
}

// Once the runner is stopping, the display gets no more repeats: at most the frame already begun when the Live mode
// command goes, however long the MIDI port takes to finish (here the stop's whole 0.7 s deadline, at 100 repeats a
// second). The Push 2 is Ableton's again by then.
TEST(SurfaceRunnerDisplay, TheDisplayGetsNoRepeatsOnceTheRunnerIsStopping) {
	CountingSink display;
	StuckPort::begunAtLiveMode = -1;
	surface::Runner runner;
	runner.start({.repeatSeconds = 0.01,
	              .openPush2Display = [&display] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(display)); },
	              .push2Midi = true,
	              .openPush2Midi = [&display] { return std::unique_ptr<surface::MidiPort>(new StuckPort(display)); }});
	enqueueOLEDFrame(display_pin::pins()[0].image.data());
	for (int i = 0; i < 2000 && display.begun < 3; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(display.begun >= 3);
	runner.stop();
	CHECK(StuckPort::begunAtLiveMode >= 0);
	CHECK(display.begun - StuckPort::begunAtLiveMode <= 1);
}

// Mix (CC 112, push2-ux-spec section 3): the display shows the Mix page in place of the OLED, and so does the HDMI
// mirror; a page that didn't change isn't sent again. Session (CC 51), a view button,
// brings the OLED back at once. With no engine state the page says STARTING, which doesn't change.
TEST(SurfaceRunnerDisplay, MixShowsTheMixPageInPlaceOfTheOledAndAViewButtonBringsItBack) {
	auto const pins = display_pin::pins(); // by value: a reference into the call's result would dangle
	auto const& pin = pins[2];
	display_pin::HashingSink sink;
	PlayedPort port;
	surface::Runner runner;
	runner.start({.repeatSeconds = 3600, // no repeats: every frame here is one the runner chose to send
	              .hdmiMirror = true,
	              .openPush2Display = [&sink] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(sink)); },
	              .push2Midi = true,
	              .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new BorrowedPlayedPort(port)); }});
	surface::hdmi::MirrorSnapshot shown;
	auto const mirror = surface::hdmi::MappedMirror::open();
	CHECK(mirror != nullptr);
	CHECK(waitForMirror(mirror->shared(), shown, 0));
	enqueueOLEDFrame(pin.image.data());
	CHECK_EQUAL(1, waitForFrames(sink, 1).size());

	port.play({0xB0, 112, 127, 0xB0, 112, 0});
	auto frames = waitForFrames(sink, 2);
	CHECK_EQUAL(2, frames.size());
	CHECK(frames[1] != pin.wire);
	CHECK(waitForMirror(mirror->shared(), shown, shown.frames + 2));
	std::vector<uint8_t> pixels;
	for (uint16_t const pixel : shown.pixels) {
		pixels.push_back(static_cast<uint8_t>(pixel));
		pixels.push_back(static_cast<uint8_t>(pixel >> 8));
	}
	CHECK(display_pin::hash(pixels) != pin.pixels); // the page, not the OLED
	std::this_thread::sleep_for(std::chrono::milliseconds(400)); // four of the page's draws
	CHECK_EQUAL(2, sink.frames().size());

	port.play({0xB0, 51, 127, 0xB0, 51, 0});
	frames = waitForFrames(sink, 3);
	CHECK_EQUAL(3, frames.size());
	CHECK(frames[2] == pin.wire);
	auto const stats = runner.stop();
	CHECK_EQUAL(3, stats.pictures);
}

// Shift + Setup on the Push (CC 49, 30): the HDMI mirror's memory says which help page to show, with the dashboard's data; it
// follows the Push's page, and says none once it is closed (docs/ux/hdmi-help-page.md). With no WAV recorder.
TEST(SurfaceRunnerDisplay, ShiftAndSetupPublishTheHelpPageOfWhatIsOpen) {
	using surface::hdmi::help::View;
	CountingSink display;
	PlayedPort port;
	surface::Runner runner;
	runner.start({.repeatSeconds = 3600,
	              .hdmiMirror = true,
	              .dashboard =
	                  [](surface::hdmi::DashboardData& data) {
		                  data.statusRead = data.status.song = true;
		                  data.status.rootView = engine_status::RootView::clip;
	                  },
	              .openPush2Display = [&display] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(display)); },
	              .push2Midi = true,
	              .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new BorrowedPlayedPort(port)); }});
	auto const mirror = surface::hdmi::MappedMirror::open();
	CHECK(mirror != nullptr);
	auto const publishes = [&](View help) { // within 3 s
		surface::hdmi::MirrorSnapshot shown;
		for (int i = 0; i < 3000; i++) {
			if (surface::hdmi::readMirror(mirror->shared(), shown, surface::hdmi::Pixels::skip)
			    && shown.dashboard.statusRead && shown.dashboard.help == help) {
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	};
	CHECK(publishes(View::none));
	port.play({0xB0, 49, 127, 0xB0, 30, 127, 0xB0, 30, 0, 0xB0, 49, 0});
	CHECK(publishes(View::clip));
	port.play({0xB0, 112, 127, 0xB0, 112, 0}); // Mix
	CHECK(publishes(View::mix));
	port.play({0xB0, 49, 127, 0xB0, 30, 127, 0xB0, 30, 0, 0xB0, 49, 0});
	CHECK(publishes(View::none));
	runner.stop();
}

namespace {
/// The master recorder as the WAV take drives it, counting its calls (from the runner's thread).
struct CountingRecorder : surface::take::Control {
	bool start() override {
		starts++;
		recording = true;
		return true;
	}
	void stop() override {
		stops++;
		recording = false;
	}
	Status status() override { return {.recording = recording.load()}; }
	std::string name() override { return "DELUQ-20261221-213405.WAV"; }
	std::atomic<int> starts{0}, stops{0};
	std::atomic<bool> recording{false};
};
/// A played port that keeps what the runner sends.
struct KeepingPort : PlayedPort {
	size_t write(std::span<uint8_t const> bytes) override {
		std::lock_guard lock(mutex);
		sent.insert(sent.end(), bytes.begin(), bytes.end());
		return bytes.size();
	}
	/// Whether the runner sent these three bytes, in a row.
	bool wasSent(std::array<uint8_t, 3> message) {
		std::lock_guard lock(mutex);
		return std::ranges::search(sent, message).begin() != sent.end();
	}
	/// Whether, from byte from of what the runner sent, message first came and then, later, message then.
	bool sentThen(size_t from, std::array<uint8_t, 3> first, std::array<uint8_t, 3> then) {
		std::lock_guard lock(mutex);
		auto const at = std::search(sent.begin() + long(from), sent.end(), first.begin(), first.end());
		return at != sent.end() && std::search(at + 3, sent.end(), then.begin(), then.end()) != sent.end();
	}
	size_t sentSize() {
		std::lock_guard lock(mutex);
		return sent.size();
	}
	std::vector<uint8_t> sent;
};
struct BorrowedKeepingPort : surface::MidiPort {
	explicit BorrowedKeepingPort(KeepingPort& p) : port(p) {}
	size_t read(std::span<uint8_t> into) override { return port.read(into); }
	size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
	bool outputEmpty() override { return true; }
	KeepingPort& port;
};
} // namespace

// docs/ux/master-record.md: Setup held + Record on the Push starts the take; the Push's picture gets the red WAV tag at
// the top left over the OLED (the HDMI mirror shows the same picture), and the Setup LED pulses; the combo again a
// second later stops it.
TEST(SurfaceRunnerDisplay, SetupAndRecordStartAndStopAWavTakeWithItsTag) {
	auto const pins = display_pin::pins();
	auto const& pin = pins[2];
	display_pin::HashingSink sink;
	KeepingPort port;
	CountingRecorder recorder;
	surface::Runner runner;
	runner.start({.repeatSeconds = 3600,
	              .hdmiMirror = true,
	              .openPush2Display = [&sink] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(sink)); },
	              .push2Midi = true,
	              .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new BorrowedKeepingPort(port)); },
	              .wav = &recorder});
	surface::hdmi::MirrorSnapshot shown;
	auto const mirror = surface::hdmi::MappedMirror::open();
	CHECK(mirror != nullptr);
	CHECK(waitForMirror(mirror->shared(), shown, 0));
	enqueueOLEDFrame(pin.image.data());
	CHECK_EQUAL(1, waitForFrames(sink, 1).size());
	size_t const beforeCombo = port.sentSize();
	port.play({0xB0, 30, 127, 0xB0, 86, 127, 0xB0, 86, 0, 0xB0, 30, 0});
	auto const frames = waitForFrames(sink, 2);
	CHECK(frames.size() >= 2);
	LONGS_EQUAL(1, recorder.starts.load());
	CHECK(frames[1] != pin.wire);
	CHECK(waitForMirror(mirror->shared(), shown, shown.frames + 2));
	// The tag's red outline, top left: RED 0xFACA, red and blue swapped into the display's own order.
	LONGS_EQUAL(0x52DF, shown.pixels[0]);
	std::this_thread::sleep_for(std::chrono::milliseconds(1100));
	// The Setup LED, pulsing: the take's 127 and 16 each 500 ms, so a 16 and after it a 127, within a cycle and a half
	// of the take's start. Idle never sends that order: only the hold's 127, then the release's 16
	// (docs/ux/push-button-leds.md section 3.2).
	bool pulsed = false;
	for (int i = 0; i < 2000 && !pulsed; i++) {
		pulsed = port.sentThen(beforeCombo, {0xB0, 30, 16}, {0xB0, 30, 127});
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(pulsed);
	port.play({0xB0, 30, 127, 0xB0, 86, 127, 0xB0, 86, 0, 0xB0, 30, 0});
	for (int i = 0; i < 1000 && recorder.stops.load() == 0; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	LONGS_EQUAL(1, recorder.stops.load());
	runner.stop();
}

namespace {
/// A disk whose writes past the header wait while it is stalled (one that has stopped answering).
class StallingDisk : public master_record::Files {
public:
	void stall(bool on) {
		std::lock_guard lock(mutex_);
		stalled_ = on;
		changed_.notify_all();
	}
	int create(std::string const&) override { return 3; }
	long write(int, void const*, size_t count, uint64_t at) override {
		std::unique_lock lock(mutex_);
		changed_.wait(lock, [&] { return at == 0 || !stalled_; });
		return (long)count;
	}
	void close(int) override {}
	int rename(std::string const&, std::string const&) override { return 0; }
	bool exists(std::string const&) override { return false; }
	bool makeFolder(std::string const&) override { return true; }

private:
	std::mutex mutex_;
	std::condition_variable changed_;
	bool stalled_ = false;
};
/// The recorder as the engine hands it to the runner (deluq_instance.cpp's RecorderControl).
struct RealRecorder : surface::take::Control {
	explicit RealRecorder(master_record::Recorder& r) : recorder(r) {}
	bool start() override { return recorder.start(); }
	void stop() override { recorder.requestStop(); }
	Status status() override {
		auto const s = recorder.status();
		return {.recording = s.recording, .stopped = surface::take::Error(uint8_t(s.stopped)), .frames = s.frames};
	}
	std::string name() override { return recorder.name(); }
	master_record::Recorder& recorder;
};
/// Waits (up to 3 s) until the mirror's top left pixel is this color.
bool waitForTopLeft(uint16_t color) {
	auto const mirror = surface::hdmi::MappedMirror::open();
	surface::hdmi::MirrorSnapshot shown;
	for (int i = 0; i < 3000; i++) {
		if (mirror != nullptr && surface::hdmi::readMirror(mirror->shared(), shown) && !shown.pixels.empty()
		    && shown.pixels[0] == color) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return false;
}
} // namespace

// The combo to stop while the disk has stopped answering: the runner never waits on the writer. It goes on drawing,
// and the Push shows WAV SAVING (the tag's dim outline) until the writer has finished the file.
TEST(SurfaceRunnerDisplay, AStalledDiskNeverHoldsUpTheRunnerWhileATakeIsSaved) {
	auto const pins = display_pin::pins();
	auto const& pin = pins[2];
	display_pin::HashingSink sink;
	KeepingPort port;
	StallingDisk disk;
	master_record::Recorder recorder(
	    {.folder = "/r", .files = &disk, .ringFrames = 1024, .log = [](std::string const&) {}, .pollSeconds = 0.001});
	RealRecorder control(recorder);
	surface::Runner runner;
	runner.start({.repeatSeconds = 3600,
	              .hdmiMirror = true,
	              .openPush2Display = [&sink] { return std::unique_ptr<surface::DisplaySink>(new BorrowedSink(sink)); },
	              .push2Midi = true,
	              .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new BorrowedKeepingPort(port)); },
	              .wav = &control});
	enqueueOLEDFrame(pin.image.data());
	CHECK_EQUAL(1, waitForFrames(sink, 1).size());
	CHECK(waitForTopLeft(0)); // A previous runner may have left a red tag.
	port.play({0xB0, 30, 127, 0xB0, 86, 127, 0xB0, 86, 0, 0xB0, 30, 0});
	CHECK(waitForTopLeft(0x52DF)); // recording: the red outline
	std::vector<int32_t> const period(32 * master_record::kCardChannels, 0x100);
	recorder.period(period.data(), 32);
	disk.stall(true);
	recorder.period(period.data(), 32);
	std::this_thread::sleep_for(std::chrono::milliseconds(1100)); // past the 1 s a stop must wait
	port.play({0xB0, 30, 127, 0xB0, 86, 127, 0xB0, 86, 0, 0xB0, 30, 0});
	CHECK(waitForTopLeft(0x8C71)); // WAV SAVING, drawn while the writer waits on the disk
	CHECK(recorder.status().recording);
	disk.stall(false);
	CHECK(waitForTopLeft(0)); // saved: the OLED's black under the banner
	CHECK_FALSE(recorder.status().recording);
	LONGS_EQUAL(64, recorder.status().frames);
	runner.stop();
	recorder.shutdown();
}
