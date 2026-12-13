// The surface runner talking MIDI with the Push 2 (surface_runner.h): its port a fake that behaves as ALSA rawmidi does
// in non-blocking mode (a read takes what has arrived, or nothing; a write may take fewer bytes than offered, or none),
// its other side the firmware's PIC link. Bytes in, what the firmware sees out; what the link says, bytes written out.
// Expected bytes from the Push 2 doc (Ableton's "Push 2 MIDI and Display Interface Manual", as surface_tests.cpp cites
// it) and the firmware's own PIC handling.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "drivers/pic/pic.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "surface_runner.h"
#include <algorithm>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// The buttons-and-pads task (deluge.cpp's registerTasks()).
void readButtonsAndPadsOnce();

namespace {
using Bytes = std::vector<uint8_t>;

/// The Push 2's MIDI port as the runner's thread sees it, and the test's thread meanwhile. Each chunk the test gives
/// arrives as one burst: a read takes as much of the first burst as fits, never more than one burst. A write takes at
/// most takePerWrite bytes. Locked: both threads use it.
class FakePort : public surface::MidiPort {
public:
	size_t read(std::span<uint8_t> into) override {
		std::lock_guard lock(mutex_);
		if (arrived_.empty()) {
			return 0;
		}
		Bytes& burst = arrived_.front();
		size_t const n = std::min(into.size(), burst.size());
		std::copy_n(burst.begin(), n, into.begin());
		burst.erase(burst.begin(), burst.begin() + n);
		if (burst.empty()) {
			arrived_.pop_front();
		}
		return n;
	}
	size_t write(std::span<uint8_t const> bytes) override {
		std::lock_guard lock(mutex_);
		size_t const n = std::min(bytes.size(), takePerWrite_);
		written_.insert(written_.end(), bytes.begin(), bytes.begin() + n);
		return n;
	}
	void arrive(Bytes burst) {
		std::lock_guard lock(mutex_);
		arrived_.push_back(std::move(burst));
	}
	Bytes written() {
		std::lock_guard lock(mutex_);
		return written_;
	}
	void takePerWrite(size_t n) {
		std::lock_guard lock(mutex_);
		takePerWrite_ = n;
	}

private:
	std::mutex mutex_;
	std::deque<Bytes> arrived_;
	Bytes written_;
	size_t takePerWrite_ = SIZE_MAX;
};

/// A port that passes everything to one the test keeps: the runner owns this, the test the port.
struct Borrowed : surface::MidiPort {
	explicit Borrowed(FakePort& p) : port(p) {}
	size_t read(std::span<uint8_t> into) override { return port.read(into); }
	size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
	FakePort& port;
};

/// Runner options for MIDI only, on a port the test keeps (no display, no HDMI mirror).
surface::Runner::Options midiOnly(FakePort& port) {
	return {.push2Display = false,
	        .hdmiMirror = false,
	        .push2Midi = true,
	        .openPush2Midi = [&port] { return std::unique_ptr<surface::MidiPort>(new Borrowed(port)); }};
}
} // namespace

TEST_GROUP(SurfaceRunnerMidi){};

namespace {
/// Runs the firmware's buttons-and-pads task until shift is down as wanted, for at most a second: whether it got there.
bool shiftBecomes(bool pressed) {
	using namespace deluge::hid::button;
	for (int i = 0; i < 200; i++) {
		readButtonsAndPadsOnce();
		if (Buttons::isButtonPressed(SHIFT) == pressed) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}
} // namespace

// Push 2 doc, Buttons: shift is CC 49 (B0 31), 127 pressed, 0 released. Bytes the Push 2 sends, split across two bursts
// with a clock byte (F8) in between, reach the firmware's buttons-and-pads task through the runner as a shift press,
// and then as its release.
TEST(SurfaceRunnerMidi, APush2ButtonPressReadFromThePortReachesTheFirmware) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	port.arrive({0xB0, 0x31});
	port.arrive({0xF8, 0x7F});
	bool const pressed = shiftBecomes(true);
	port.arrive({0xB0, 0x31, 0x00});
	bool const released = shiftBecomes(false);
	auto const stats = runner.stop();
	CHECK(pressed);
	CHECK(released);
	CHECK_EQUAL(2, stats.midiIn);
}

namespace {
/// Whether needle appears in haystack.
bool holds(Bytes const& haystack, Bytes const& needle) {
	return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end()) != haystack.end();
}
/// Waits up to a second for the runner to have written needle.
bool written(FakePort& port, Bytes const& needle) {
	for (int i = 0; i < 200; i++) {
		if (holds(port.written(), needle)) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}
/// Push 2 doc, Get LED Color Palette Entry (04, the index) and its reply: 04, the index, r g b w as each one's low 7
/// bits and its high bit. Set LED Color Palette Entry is 03 with the same arguments; Reapply Color Palette is 05.
Bytes getEntry(uint8_t entry) {
	return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, entry, 0xF7};
}
/// The reply here: red's low bits the entry's number, white's low bits 7F, the rest 0, so each entry's is its own.
Bytes entryReply(uint8_t entry) {
	return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, entry, entry, 0, 0, 0, 0, 0, 0x7F, 0, 0xF7};
}
Bytes const kReapply{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x05, 0xF7};
} // namespace

// The runner starts the link once the Push 2 is in User mode: the surface core reads palette entries 1 to 63 one at a
// time, each asked for once the last one's reply has been read from the port, then sets them and reapplies the
// palette. At the stop it puts each entry back as read, then reapplies: the last bytes written.
TEST(SurfaceRunnerMidi, ThePaletteIsReadOverThePortAndPutBackAtTheStop) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	bool asked = true;
	for (uint8_t entry = 1; entry <= 63 && asked; entry++) {
		asked = written(port, getEntry(entry));
		port.arrive(entryReply(entry));
	}
	bool const reapplied = written(port, kReapply);
	auto const stats = runner.stop();
	CHECK(asked);
	CHECK(reapplied);
	Bytes putBack;
	for (uint8_t entry = 1; entry <= 63; entry++) {
		Bytes const set{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, entry, entry, 0, 0, 0, 0, 0, 0x7F, 0, 0xF7};
		putBack.insert(putBack.end(), set.begin(), set.end());
	}
	putBack.insert(putBack.end(), kReapply.begin(), kReapply.end());
	Bytes const all = port.written();
	CHECK(all.size() >= putBack.size());
	CHECK(std::equal(putBack.begin(), putBack.end(), all.end() - putBack.size()));
	CHECK_EQUAL(63, stats.sysexIn);
}

// A port whose buffer stays full takes nothing (rawmidi's write gives -EAGAIN): the runner never waits for it while it
// runs, and at the stop waits a second at most. What never went out is counted unsent, none as sent.
TEST(SurfaceRunnerMidi, MessagesAPortThatStaysFullNeverTakesAreCountedUnsentAtTheStop) {
	bootOnce();
	FakePort port;
	port.takePerWrite(0);
	surface::Runner runner;
	runner.start(midiOnly(port));
	auto const stats = runner.stop();
	CHECK(port.written().empty());
	CHECK(stats.midiOutUnsent >= 1);
	CHECK_EQUAL(0, stats.sysexOut);
	CHECK_EQUAL(0, stats.midiOut);
}

// A port that takes fewer bytes than offered (rawmidi's write returns how many it took) is offered the rest: the User
// mode message still goes out whole, in order, and counts as sent.
TEST(SurfaceRunnerMidi, APortThatTakesPartOfAMessageIsOfferedTheRest) {
	bootOnce();
	FakePort port;
	port.takePerWrite(4);
	surface::Runner runner;
	runner.start(midiOnly(port));
	auto const stats = runner.stop();
	Bytes const userMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
	Bytes const written = port.written();
	CHECK(written.size() >= userMode.size());
	CHECK(std::equal(userMode.begin(), userMode.end(), written.begin()));
	CHECK_EQUAL(0, stats.midiOutUnsent);
	CHECK(stats.sysexOut >= 1);
}

// Push 2 doc, Device Inquiry: the identity request, F0 7E 01 06 01 F7, goes right after User mode, so a run's log shows
// the Push 2 answering over the port, before the link starts (the sidebar's colors, then the palette's first request).
TEST(SurfaceRunnerMidi, AnIdentityRequestFollowsUserMode) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	runner.stop();
	Bytes const expected{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7, 0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};
	Bytes const written = port.written();
	CHECK(written.size() >= expected.size());
	CHECK(std::equal(expected.begin(), expected.end(), written.begin()));
}

// The run says whether the Push 2's MIDI port was there. With none (unplugged: the opener gives null and says why), the
// runner starts and stops all the same, and the firmware runs on with nothing on the PIC link.
TEST(SurfaceRunnerMidi, TheStatsSayWhetherThePortWasThere) {
	bootOnce();
	FakePort port;
	surface::Runner withPort;
	withPort.start(midiOnly(port));
	CHECK(withPort.stop().midiFound);
	surface::Runner without;
	without.start({.push2Display = false,
	               .hdmiMirror = false,
	               .push2Midi = true,
	               .openPush2Midi = [] { return std::unique_ptr<surface::MidiPort>(); }});
	CHECK_FALSE(without.stop().midiFound);
}

// The firmware lights shift's LED (SET_LED_ON, 188, + LED index 8, pic.h): the runner writes the Push 2's shift button
// lit, B0 31 7F (Push 2 doc: shift, CC 49, a white LED, 127 full brightness), and counts it sent.
TEST(SurfaceRunnerMidi, AnLedTheFirmwareLightsIsWrittenToThePort) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	PIC::setLEDOn(8);
	PIC::flush();
	bool const lit = written(port, {0xB0, 0x31, 0x7F});
	auto const stats = runner.stop();
	CHECK(lit);
	CHECK(stats.midiOut >= 1);
	PIC::setLEDOff(8); // as the tests after this expect it
	PIC::flush();
}

// A port whose buffer is full for a while (rawmidi's write gives -EAGAIN) holds the runner's messages back, not loses
// them: once it takes bytes again, an LED the firmware lit meanwhile still reaches the Push 2, whole (B0 31 7F, as in
// AnLedTheFirmwareLightsIsWrittenToThePort).
TEST(SurfaceRunnerMidi, AMessageAFullPortWontTakeGoesOutWholeOnceItTakesBytesAgain) {
	bootOnce();
	FakePort port;
	port.takePerWrite(0);
	surface::Runner runner;
	runner.start(midiOnly(port));
	PIC::setLEDOn(8);
	PIC::flush();
	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // several pumps with the port full
	port.takePerWrite(SIZE_MAX);
	bool const lit = written(port, {0xB0, 0x31, 0x7F});
	runner.stop();
	CHECK(lit);
	PIC::setLEDOff(8);
	PIC::flush();
}
