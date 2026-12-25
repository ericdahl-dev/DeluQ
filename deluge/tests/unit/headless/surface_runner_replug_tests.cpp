// The Push 2 plugged in late, or unplugged and plugged back, while the surface runner runs (Dex drxaap06,
// Runner::Options::lookAgainSeconds): the runner finds its display and its MIDI port again, from its own thread, and
// starts them as it does at the start of a run. The USB is a fake the test plugs and unplugs (fake_usb.h).
// Needs only the serial ports module and the surface adapter, not the firmware: HeadlessTests runs it, and so does
// ThreadTests (../../threads), under ThreadSanitizer.
#include "CppUTest/TestHarness.h"
extern "C" {
#include "drivers/oled/oled.h"
}
#include "display_pin.h"
#include "fake_usb.h"
#include "pretend_push.h"
#include "push_palette_file.h"
#include "surface_runner.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <thread>
#include <vector>

namespace {
using namespace fake_usb;

/// Push 2 doc, Pads: the first pad (note 36) unlit, which the surface link's start sends first.
Bytes const kFirstPadBlank{0x90, 36, 0x00};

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
