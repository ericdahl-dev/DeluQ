// The Push 2 plugged in late, or unplugged and plugged back, while the surface runner runs (Dex drxaap06,
// Runner::Options::lookAgainSeconds): the runner finds its display and its MIDI port again, from its own thread, and
// starts them as it does at the start of a run. The USB is a fake the test plugs and unplugs: while unplugged nothing
// opens, a display transfer fails (as libusb's does with no device) and the MIDI port says it is gone (as ALSA's does).
// Needs only the serial ports module and the surface adapter, not the firmware: HeadlessTests runs it, and so does
// ThreadTests (../../threads), under ThreadSanitizer.
#include "CppUTest/TestHarness.h"
extern "C" {
#include "RZA1/uart/sio_char.h"
#include "drivers/oled/oled.h"
}
#include "definitions.h"
#include "display_pin.h"
#include "pretend_push.h"
#include "push_palette_file.h"
#include "surface_runner.h"
#include <algorithm>
#include <chrono>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;

/// Push 2 doc, MIDI Mode and Device Inquiry: the User mode command, whose reply is the same message, the Live mode
/// command, and the identity request with the doc's example reply (version 1.0, build 47).
Bytes const kUserMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
Bytes const kLiveMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
Bytes const kIdentityRequest{0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};
Bytes const kIdentityReply{0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x21, 0x1D, 0x67, 0x32, 0x02, 0x00,
                           0x01, 0x00, 0x2F, 0x00, 0x73, 0x4D, 0x1F, 0x08, 0x00, 0x01, 0xF7};
/// Push 2 doc, Pads: the first pad (note 36) unlit, which the surface link's start sends first.
Bytes const kFirstPadBlank{0x90, 36, 0x00};

bool contains(Bytes const& all, Bytes const& part) {
	return std::search(all.begin(), all.end(), part.begin(), part.end()) != all.end();
}

/// The test's USB: a Push 2 that is plugged in or not. Each time it is plugged in is a new connection: what was written
/// to the last one is forgotten, as a Push 2 switched on again has forgotten it. Locked: the test's thread, the
/// runner's and the Push screen's all use it.
class FakeUsb {
public:
	void plug() {
		std::lock_guard lock(mutex_);
		plugged_ = true;
		connection_++;
		written_.clear();
		arrived_.clear();
		framesBegun_ = 0;
		userModeAnswered_ = identityAnswered_ = false;
	}
	void unplug() {
		std::lock_guard lock(mutex_);
		plugged_ = false;
	}
	/// Bytes from the Push 2 (a press), read by the runner at its next pump.
	void arrive(Bytes burst) {
		std::lock_guard lock(mutex_);
		arrived_.push_back(std::move(burst));
	}
	/// As Runner::Options::openPush2Display and openPush2Midi: nothing while unplugged.
	std::unique_ptr<surface::DisplaySink> openDisplay() {
		std::lock_guard lock(mutex_);
		displayLooks_++;
		return plugged_ ? std::unique_ptr<surface::DisplaySink>(new Display(*this, connection_)) : nullptr;
	}
	std::unique_ptr<surface::MidiPort> openMidi() {
		std::lock_guard lock(mutex_);
		midiLooks_++;
		return plugged_ ? std::unique_ptr<surface::MidiPort>(new Port(*this, connection_)) : nullptr;
	}
	/// Display frames begun (their headers) on this connection.
	int framesBegun() {
		std::lock_guard lock(mutex_);
		return framesBegun_;
	}
	/// Every byte written to the MIDI port on this connection.
	Bytes written() {
		std::lock_guard lock(mutex_);
		return written_;
	}
	int displayLooks() {
		std::lock_guard lock(mutex_);
		return displayLooks_;
	}
	int midiLooks() {
		std::lock_guard lock(mutex_);
		return midiLooks_;
	}
	/// A pretend Push 2 with a palette, for the tests of it: it answers everything itself, and keeps what it holds over
	/// connections and runs. Without one, only the start's commands are answered.
	void connect(pretend::Push& push) { push_ = &push; }
	/// Something asked of it, or done to it, while the runner's thread may be writing to it.
	template <typename F>
	auto withPush(F&& f) {
		std::lock_guard lock(mutex_);
		return f(*push_);
	}

private:
	/// Whether this connection is the one plugged in now. Call it locked.
	bool live(int connection) const { return plugged_ && connection == connection_; }

	struct Display : surface::DisplaySink {
		Display(FakeUsb& u, int c) : usb(u), connection(c) {}
		bool write(std::span<uint8_t const> transfer) override {
			std::lock_guard lock(usb.mutex_);
			if (!usb.live(connection)) {
				return false; // libusb: LIBUSB_ERROR_NO_DEVICE
			}
			usb.framesBegun_ += transfer.size() == surface::kDisplayFrameHeader.size() ? 1 : 0;
			return true;
		}
		FakeUsb& usb;
		int connection;
	};
	/// It answers the runner's start as the Push 2 does: User mode once it is asked for, the identity once that is.
	struct Port : surface::MidiPort {
		Port(FakeUsb& u, int c) : usb(u), connection(c) {}
		size_t read(std::span<uint8_t> into) override {
			std::lock_guard lock(usb.mutex_);
			if (!usb.live(connection) || usb.arrived_.empty()) {
				return 0;
			}
			Bytes& burst = usb.arrived_.front();
			size_t const n = std::min(into.size(), burst.size());
			std::copy_n(burst.begin(), n, into.begin());
			burst.erase(burst.begin(), burst.begin() + long(n));
			if (burst.empty()) {
				usb.arrived_.pop_front();
			}
			return n;
		}
		size_t write(std::span<uint8_t const> bytes) override {
			std::lock_guard lock(usb.mutex_);
			if (!usb.live(connection)) {
				return 0; // rawmidi: -ENODEV, nothing taken
			}
			usb.written_.insert(usb.written_.end(), bytes.begin(), bytes.end());
			if (usb.push_ != nullptr) { // the runner offers whole messages, and this port takes all it is offered
				if (bytes[0] != 0xF0) {
					usb.push_->message(bytes[0], bytes[1], bytes[2]);
				}
				else if (Bytes reply = usb.push_->sysex(bytes); !reply.empty()) {
					usb.arrived_.push_back(std::move(reply));
				}
				return bytes.size();
			}
			if (!usb.userModeAnswered_ && contains(usb.written_, kUserMode)) {
				usb.userModeAnswered_ = true;
				usb.arrived_.push_back(kUserMode);
			}
			if (!usb.identityAnswered_ && contains(usb.written_, kIdentityRequest)) {
				usb.identityAnswered_ = true;
				usb.arrived_.push_back(kIdentityReply);
			}
			return bytes.size();
		}
		bool outputEmpty() override { return true; }
		bool gone() override {
			std::lock_guard lock(usb.mutex_);
			return !usb.live(connection);
		}
		FakeUsb& usb;
		int connection;
	};

	std::mutex mutex_;
	bool plugged_ = false;
	int connection_ = 0;
	int framesBegun_ = 0;
	Bytes written_;
	std::deque<Bytes> arrived_;
	bool userModeAnswered_ = false;
	bool identityAnswered_ = false;
	int displayLooks_ = 0;
	int midiLooks_ = 0;
	pretend::Push* push_ = nullptr;
};

/// The runner on the fake USB, looking again every 20 ms (a second, on the board).
surface::Runner::Options onUsb(FakeUsb& usb, double lookAgainSeconds = 0.02) {
	return {.repeatSeconds = 0.05,
	        .openPush2Display = [&usb] { return usb.openDisplay(); },
	        .push2Midi = true,
	        .openPush2Midi = [&usb] { return usb.openMidi(); },
	        .lookAgainSeconds = lookAgainSeconds};
}

/// What the surface sent the firmware over the PIC link (the firmware's own reads), kept as it comes.
class PicBytes {
public:
	PicBytes() { take(); } // what earlier runs left
	/// Whether part has come, in order, reading what has arrived.
	bool has(Bytes const& part) {
		take();
		return contains(bytes_, part);
	}
	/// How many times part has come, reading what has arrived.
	int count(Bytes const& part) {
		take();
		int n = 0;
		for (auto at = bytes_.begin(); (at = std::search(at, bytes_.end(), part.begin(), part.end())) != bytes_.end(); ++at) {
			n++;
		}
		return n;
	}

private:
	void take() {
		char byte = 0;
		while (uartGetChar(UART_ITEM_PIC, &byte) != 0) {
			bytes_.push_back(static_cast<uint8_t>(byte));
		}
	}
	Bytes bytes_;
};

/// Waits up to 3 s for something to be so: whether it was.
template <typename F>
bool soon(F&& so) {
	for (int i = 0; i < 3000; i++) {
		if (so()) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return false;
}

/// Whether the Push 2 on the USB has been started as at the start of a run: a frame on its display, User mode asked
/// for, then its identity, then the surface link's start (the pads blanked first).
bool started(FakeUsb& usb) {
	Bytes const all = usb.written();
	auto const mode = std::search(all.begin(), all.end(), kUserMode.begin(), kUserMode.end());
	auto const identity = std::search(mode, all.end(), kIdentityRequest.begin(), kIdentityRequest.end());
	auto const blank = std::search(identity, all.end(), kFirstPadBlank.begin(), kFirstPadBlank.end());
	return usb.framesBegun() >= 1 && blank != all.end();
}
} // namespace

TEST_GROUP(SurfaceRunnerReplug){};

// Plugged in late: the run starts with no Push 2, and the firmware shows an image meanwhile. Once the Push 2 is there,
// its display gets that image (the firmware won't draw it again), and its MIDI port the start's commands.
TEST(SurfaceRunnerReplug, APush2PluggedInAfterTheStartIsFoundAndStarted) {
	FakeUsb usb;
	surface::Runner runner;
	runner.start(onUsb(usb));
	enqueueOLEDFrame(display_pin::pins()[0].image.data());
	CHECK(soon([&] { return usb.displayLooks() >= 3 && usb.midiLooks() >= 3; })); // looked for again, and again
	CHECK_EQUAL(0, usb.framesBegun());
	usb.plug();
	bool const wasStarted = soon([&] { return started(usb); });
	auto const stats = runner.stop();
	CHECK(wasStarted);
	CHECK(stats.pushFound);
	CHECK(stats.midiFound);
	CHECK_EQUAL(1, stats.displayOpens);
	CHECK_EQUAL(1, stats.midiOpens);
	CHECK_EQUAL(1, stats.firmwareFrames);
}

// Unplugged and plugged back: the runner lets the display and the port go, finds them again, and starts the Push 2
// as it did the first time, with the image the firmware last showed.
TEST(SurfaceRunnerReplug, APush2UnpluggedAndPluggedBackIsFoundAndStartedAgain) {
	FakeUsb usb;
	usb.plug();
	surface::Runner runner;
	runner.start(onUsb(usb));
	enqueueOLEDFrame(display_pin::pins()[0].image.data());
	CHECK(soon([&] { return started(usb); }));
	usb.unplug();
	int const displayLooks = usb.displayLooks();
	int const midiLooks = usb.midiLooks();
	// Both let go of, and looked for again
	CHECK(soon([&] { return usb.displayLooks() > displayLooks && usb.midiLooks() > midiLooks; }));
	usb.plug();
	bool const startedAgain = soon([&] { return started(usb); });
	auto const stats = runner.stop();
	CHECK(startedAgain);
	CHECK_EQUAL(2, stats.displayOpens);
	CHECK_EQUAL(2, stats.midiOpens);
	CHECK(contains(usb.written(), kLiveMode)); // and at the stop it is handed back to Live, as ever
}

// A run stopped while the Push 2 is unplugged stops at once: it doesn't wait out the stop's deadline (0.7 s) for a
// port that is gone.
TEST(SurfaceRunnerReplug, AStopWhileThePush2IsUnpluggedDoesNotWaitForIt) {
	FakeUsb usb;
	usb.plug();
	surface::Runner runner;
	runner.start(onUsb(usb));
	CHECK(soon([&] { return contains(usb.written(), kFirstPadBlank); }));
	usb.unplug();
	int const midiLooks = usb.midiLooks();
	CHECK(soon([&] { return usb.midiLooks() > midiLooks; }));
	auto const before = std::chrono::steady_clock::now();
	runner.stop();
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
	CHECK(took < 0.3);
}

// A run that looks once (lookAgainSeconds 0, the default: the suites' runs) leaves a Push 2 plugged in late alone.
TEST(SurfaceRunnerReplug, ARunThatLooksOnceLeavesAPush2PluggedInLateAlone) {
	FakeUsb usb;
	surface::Runner runner;
	runner.start(onUsb(usb, 0));
	usb.plug();
	std::this_thread::sleep_for(std::chrono::milliseconds(150));
	auto const stats = runner.stop();
	CHECK_EQUAL(1, usb.displayLooks());
	CHECK_EQUAL(1, usb.midiLooks());
	CHECK_FALSE(stats.pushFound);
	CHECK_FALSE(stats.midiFound);
}

// The Push 2 unplugged while a pad is held (Dex drxaap06): its release never comes from it, so the runner releases it
// to the firmware as the port goes, or the firmware holds the note forever. Note 36 is pad (0, 0) (surface_tests.cpp,
// SurfacePads), whose PIC byte is 0 (Pad::toChar(), hid/matrix/pad.cpp: 9 * y + x / 2); a release is 252 (the next
// byte is a release, pic_protocol.h) and then the pad's byte.
TEST(SurfaceRunnerReplug, APadHeldWhenThePush2IsUnpluggedIsReleasedToTheFirmware) {
	FakeUsb usb;
	usb.plug();
	surface::Runner runner;
	runner.start(onUsb(usb));
	CHECK(soon([&] { return contains(usb.written(), kFirstPadBlank); })); // the link started: presses go through
	PicBytes pic;
	usb.arrive({0x90, 36, 100});
	CHECK(soon([&] { return pic.has({0}); }));
	CHECK_FALSE(pic.has({252, 0}));
	usb.unplug();
	bool const released = soon([&] { return pic.has({252, 0}); });
	runner.stop();
	CHECK(released);
}

// The Push 2 unplugged while SHIFT and a pad are held (Dex cvkp2qx6): both are released to the firmware as the port
// goes. SHIFT is CC 49 (surface_mapping.cpp), button {8, 0} (shiftButtonCoord), PIC byte 9 * 16 + 8 = 152
// (front_panel_tests.cpp); pad (0, 0) is note 36, byte 0. A release is 252 then the byte, and each comes once.
TEST(SurfaceRunnerReplug, AShiftAndAPadHeldWhenThePush2IsUnpluggedAreReleasedToTheFirmware) {
	FakeUsb usb;
	usb.plug();
	surface::Runner runner;
	runner.start(onUsb(usb));
	CHECK(soon([&] { return contains(usb.written(), kFirstPadBlank); })); // the link started: presses go through
	PicBytes pic;
	usb.arrive({0xB0, 49, 127, 0x90, 36, 100});
	CHECK(soon([&] { return pic.has({152, 0}); })); // SHIFT pressed, then the pad
	CHECK_FALSE(pic.has({252, 152}));
	CHECK_FALSE(pic.has({252, 0}));
	usb.unplug();
	bool const released = soon([&] { return pic.has({252, 0}) && pic.has({252, 152}); });
	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // a second release, if any, has time to come
	runner.stop();
	CHECK(released);
	CHECK_EQUAL(1, pic.count({252, 152})); // each once
	CHECK_EQUAL(1, pic.count({252, 0}));
}

// The Push 2's own colors over whole runs (Dex 1ju3sf73), with the file they are kept in. A killed run left DeluQ's in
// it, so the first run here learns nothing. The Push 2 switched off and on while DeluQ is stopped, the next run learns
// them and keeps them in the file. Another is killed (here: all it set is in the Push 2 again), and the run after it,
// given only the file, brings the factory colors back at its stop, with the pads and buttons dark and Live mode set.
TEST(SurfaceRunnerReplug, TheFactoryColorsAreLearnedOnceKeptInTheFileAndPutBackAfterAKilledRun) {
	char name[] = "/tmp/push-palette-XXXXXX";
	CHECK(mkdtemp(name) != nullptr);
	std::string const file = std::string(name) + "/push-palette.txt";
	pretend::Push push;
	FakeUsb usb;
	usb.connect(push);
	usb.plug();
	auto options = onUsb(usb);
	options.pushPaletteFile = file;
	auto const setByDeluQ = [&] { // the whole read done, and all 63 entries set
		int const before = usb.withPush([](auto& p) { return p.setsTaken; });
		return [&usb, before] { return usb.withPush([before](auto& p) { return p.setsTaken >= before + 63; }); };
	};
	auto const run = [&] {
		surface::Runner runner;
		auto const set = setByDeluQ();
		runner.start(options);
		bool const wasSet = soon(set);
		runner.stop();
		return wasSet;
	};
	auto const leaveAsKilled = [&] {
		surface::PushPalette palette;
		surface::PushPalette::Messages out;
		palette.start(out);
		for (size_t i = 0; i < out.size(); i++) {
			Bytes const reply = push.sysex(Bytes(out[i]));
			palette.fromPush(reply, out);
		}
	};

	leaveAsKilled();
	CHECK(run());
	CHECK_FALSE(std::filesystem::exists(file));
	CHECK_FALSE(push.factoryColors());

	push.powerCycle();
	CHECK(run());
	CHECK(surface::push_palette_file::load(file).colors == std::optional<surface::PushPalette::Colors>(pretend::kFactory));
	CHECK(push.factoryColors());

	leaveAsKilled();
	CHECK_FALSE(push.factoryColors());
	CHECK(run());
	CHECK(push.factoryColors());
	CHECK(push.dark());
	CHECK_FALSE(push.userMode);
	std::filesystem::remove(file);
	std::filesystem::remove(name);
}

// The Push 2 switched off and on while DeluQ runs, after a killed run: found again, it is read afresh, and what it held
// is put back at the stop.
TEST(SurfaceRunnerReplug, APush2SwitchedOffAndOnDuringARunIsReadAfresh) {
	pretend::Push push;
	FakeUsb usb;
	usb.connect(push);
	usb.plug();
	surface::Runner runner;
	runner.start(onUsb(usb));
	CHECK(soon([&] { return usb.withPush([](auto& p) { return p.setsTaken >= 63; }); }));
	usb.unplug();
	int const midiLooks = usb.midiLooks();
	CHECK(soon([&] { return usb.midiLooks() > midiLooks; }));
	usb.withPush([](auto& p) { p.powerCycle(); });
	usb.plug();
	CHECK(soon([&] { return usb.withPush([](auto& p) { return p.setsTaken >= 126; }); }));
	Bytes const written = usb.written(); // on the new connection
	runner.stop();
	CHECK(contains(written, {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, 63, 0xF7})); // read again, to the last entry
	CHECK(push.factoryColors());
}
