// The surface runner talking MIDI with the Push 2 (surface_runner.h): its port a fake that behaves as ALSA rawmidi does
// in non-blocking mode (a read takes what has arrived, or nothing; a write may take fewer bytes than offered, or none),
// its other side the firmware's PIC link. Bytes in, what the firmware sees out; what the link says, bytes written out.
// Expected bytes from the Push 2 doc (Ableton's "Push 2 MIDI and Display Interface Manual", as surface_tests.cpp cites
// it) and the firmware's own PIC handling.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "definitions.h"
#include "drivers/pic/pic.h"
#include "freeze_wait.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "host_main.h"
#include "host_stop.h"
#include "popup_text.h"
#include "scheduler_api.h"
#include "surface_runner.h"
#include <algorithm>
#include <chrono>
#include <csignal>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unistd.h>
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
	bool waiting() {
		std::lock_guard lock(mutex_);
		return !arrived_.empty();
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
	bool outputEmpty() override {
		std::lock_guard lock(mutex_);
		return !neverEmpties_;
	}
	/// A port whose output never leaves its buffer: what was written stays there.
	void neverEmpties() {
		std::lock_guard lock(mutex_);
		neverEmpties_ = true;
	}

private:
	std::mutex mutex_;
	std::deque<Bytes> arrived_;
	Bytes written_;
	size_t takePerWrite_ = SIZE_MAX;
	bool neverEmpties_ = false;
};

/// A port that passes everything to one the test keeps: the runner owns this, the test the port.
struct Borrowed : surface::MidiPort {
	explicit Borrowed(FakePort& p) : port(p) {}
	size_t read(std::span<uint8_t> into) override { return port.read(into); }
	size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
	bool outputEmpty() override { return port.outputEmpty(); }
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

// Presses at moments of their own, on a port that says when bytes come, as ALSA's does: they wake the runner between two
// pumps. Held pads' pressure without end wakes it no more than once a millisecond, and the pumps go on.
TEST(SurfaceRunnerMidi, WhatThePush2SendsWakesTheRunnerBetweenPumps) {
	bootOnce();
	struct WakingPort : FakePort {
		bool wait(std::chrono::nanoseconds atMost) override {
			auto const until = std::chrono::steady_clock::now() + atMost;
			while (!waiting() && std::chrono::steady_clock::now() < until) {
				std::this_thread::sleep_for(std::chrono::microseconds(50));
			}
			return waiting();
		}
	} port;
	auto const options = [&port] {
		surface::Runner::Options o = midiOnly(port);
		o.openPush2Midi = [&port] {
			struct Borrowed : surface::MidiPort {
				explicit Borrowed(WakingPort& p) : port(p) {}
				size_t read(std::span<uint8_t> into) override { return port.read(into); }
				size_t write(std::span<uint8_t const> bytes) override { return port.write(bytes); }
				bool outputEmpty() override { return port.outputEmpty(); }
				bool wait(std::chrono::nanoseconds atMost) override { return port.wait(atMost); }
				WakingPort& port;
			};
			return std::unique_ptr<surface::MidiPort>(new Borrowed(port));
		};
		return o;
	};
	surface::Runner runner;
	runner.start(options());
	for (int i = 0; i < 20; i++) {
		std::this_thread::sleep_for(std::chrono::microseconds(7300));
		port.arrive({0xB0, 0x31, uint8_t(i % 2 == 0 ? 0x7F : 0x00)});
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	auto const taps = runner.stop();
	CHECK_EQUAL(20, taps.midiIn);
	CHECK(taps.readsBetweenPumps >= 5); // nearly all, unless the machine is busy

	surface::Runner pressed;
	pressed.start(options());
	auto const end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
	while (std::chrono::steady_clock::now() < end) {
		port.arrive({0xD0, 0x40});
		std::this_thread::sleep_for(std::chrono::microseconds(100));
	}
	auto const pressure = pressed.stop();
	CHECK(double(pressure.readsBetweenPumps) <= pressure.seconds * 1000);
	CHECK(pressure.pumps > 5);
	shiftBecomes(false);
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
/// Push 2 doc, MIDI Mode: Set MIDI Mode (0A), 1 User, 0 Live. The reply is the same bytes: "MIDI mode set to User".
Bytes const kUserMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x01, 0xF7};
Bytes const kLiveMode{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x0A, 0x00, 0xF7};
/// Push 2 doc, Device Inquiry: the identity request, and the doc's example reply (version 1.0, build 47).
Bytes const kIdentityRequest{0xF0, 0x7E, 0x01, 0x06, 0x01, 0xF7};
Bytes const kIdentityReply{0xF0, 0x7E, 0x01, 0x06, 0x02, 0x00, 0x21, 0x1D, 0x67, 0x32, 0x02, 0x00,
                           0x01, 0x00, 0x2F, 0x00, 0x73, 0x4D, 0x1F, 0x08, 0x00, 0x01, 0xF7};
/// Answers as the Push 2 does: User mode once it is asked for, the identity once that is.
void answerUserModeAndIdentity(FakePort& port) {
	CHECK(written(port, kUserMode));
	port.arrive(kUserMode);
	CHECK(written(port, kIdentityRequest));
	port.arrive(kIdentityReply);
}
} // namespace

// The runner starts the link once the Push 2 has answered User mode and the identity request: the surface core reads palette entries 1 to 63 one at a
// time, each asked for once the last one's reply has been read from the port, then sets them and reapplies the
// palette. At the stop it puts each entry back as read and reapplies, then blanks the pads, then hands the Push 2 back
// to Live.
TEST(SurfaceRunnerMidi, ThePaletteIsReadOverThePortAndPutBackAtTheStop) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	answerUserModeAndIdentity(port);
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
	auto const at = std::search(all.begin(), all.end(), putBack.begin(), putBack.end());
	CHECK(at != all.end());
	Bytes const blank{0x90, 36, 0x00};
	auto const blanked = std::search(at, all.end(), blank.begin(), blank.end());
	CHECK(blanked != all.end()); // the pads blanked after it
	CHECK(std::search(blanked, all.end(), kLiveMode.begin(), kLiveMode.end()) != all.end()); // Live mode last
	CHECK_EQUAL(65, stats.sysexIn); // the 63 entries, the User mode reply and the identity reply
}

// A port whose buffer stays full takes nothing (rawmidi's write gives -EAGAIN): the runner never waits for it while it
// runs, and at the stop waits 700 ms at most (the stop's one deadline: the board's guard kills 2 s after its SIGTERM). What never went out is counted unsent, none as sent.
TEST(SurfaceRunnerMidi, MessagesAPortThatStaysFullNeverTakesAreCountedUnsentAtTheStop) {
	bootOnce();
	FakePort port;
	port.takePerWrite(0);
	surface::Runner runner;
	runner.start(midiOnly(port));
	auto const before = std::chrono::steady_clock::now();
	auto const stats = runner.stop();
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
	CHECK(took < 1.0); // the 700 ms deadline, with room for a loaded machine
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

// Push 2 doc, General Command Format: "Before sending the next command the host should wait for the reply, if any is
// expected, of the previous command. Otherwise, pending replies might be dropped." User mode has a reply, so the
// identity request (F0 7E 01 06 01 F7) waits for it; the identity request has one too, so the link (the palette's
// first request, Get entry 1) waits for that. Sent back to back, the Push 2 dropped replies (Dex 59jyduv9).
TEST(SurfaceRunnerMidi, EachCommandWaitsForThePreviousOnesReply) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	CHECK(written(port, kUserMode));
	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // several pumps, no reply
	bool const identityEarly = holds(port.written(), kIdentityRequest);
	port.arrive(kUserMode);
	bool const identity = written(port, kIdentityRequest);
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	bool const linkEarly = holds(port.written(), getEntry(1));
	port.arrive(kIdentityReply);
	bool const link = written(port, getEntry(1));
	runner.stop();
	CHECK_FALSE(identityEarly);
	CHECK(identity);
	CHECK_FALSE(linkEarly);
	CHECK(link);
}

// A Push 2 that doesn't answer holds the start up for the reply timeout at most, each command: then the runner goes
// on, the identity request and then the link. With a 50 ms timeout and no replies, the link's first message (Get entry
// 1) comes after both waits (100 ms) and well before a second.
TEST(SurfaceRunnerMidi, AReplyThatNeverComesIsWaitedForOnlyTheTimeout) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	auto options = midiOnly(port);
	options.replyTimeoutSeconds = 0.05;
	auto const before = std::chrono::steady_clock::now();
	runner.start(options);
	bool const link = written(port, getEntry(1));
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
	runner.stop();
	CHECK(link);
	CHECK(holds(port.written(), kIdentityRequest));
	CHECK(took >= 0.1);
	CHECK(took < 0.5); // both waits and the pump's slack, with room for a loaded machine
}

// Ticket 59jyduv9: at the stop the Push 2 is handed back to Live, Set MIDI Mode 0 (F0 00 21 1D 01 01 0A 00 F7), the
// last message written, after the pads are blanked (note 36 black, 90 24 00, among them). So Ableton finds it as it
// left it, with no power cycle.
TEST(SurfaceRunnerMidi, AtTheStopThePadsAreBlankedThenThePush2GoesBackToLive) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	answerUserModeAndIdentity(port);
	size_t const before = port.written().size();
	runner.stop();
	Bytes const all = port.written();
	Bytes const atStop(all.begin() + before, all.end());
	CHECK(atStop.size() >= kLiveMode.size());
	CHECK(std::equal(kLiveMode.begin(), kLiveMode.end(), atStop.end() - kLiveMode.size()));
	CHECK(holds(atStop, {0x90, 36, 0x00}));
}

// What the firmware shows before the start's commands are answered isn't kept to send later: a slow start could fill the
// queue with it and crowd out the link's own start (its palette read). The link's start shows the Push 2 what the
// firmware shows anyway, after the blanking. Shift's LED lit meanwhile (B0 31 7F) goes out once, from the start, not
// twice.
TEST(SurfaceRunnerMidi, WhatTheFirmwareShowsBeforeTheStartIsAnsweredGoesOutOnceFromTheStart) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	CHECK(written(port, kUserMode));
	PIC::setLEDOn(8);
	PIC::flush();
	std::this_thread::sleep_for(std::chrono::milliseconds(50)); // pumps that take the LED from the PIC link
	answerUserModeAndIdentity(port);
	bool const asked = written(port, getEntry(1));
	runner.stop();
	PIC::setLEDOff(8);
	PIC::flush();
	Bytes const all = port.written();
	Bytes const lit{0xB0, 0x31, 0x7F};
	int times = 0;
	for (auto at = all.begin(); (at = std::search(at, all.end(), lit.begin(), lit.end())) != all.end(); ++at) {
		times++;
	}
	CHECK(asked);
	CHECK_EQUAL(1, times);
}

// A palette reply that never comes (lost) doesn't end the read: after the reply timeout with no reply, the runner asks
// for the same entry again (Get entry 1 written twice), and the reply to that goes on to entry 2.
TEST(SurfaceRunnerMidi, APaletteEntryWhoseReplyIsLostIsAskedForAgain) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	auto options = midiOnly(port);
	options.replyTimeoutSeconds = 0.05;
	runner.start(options);
	answerUserModeAndIdentity(port);
	Bytes const get1 = getEntry(1);
	bool twice = false;
	for (int i = 0; i < 200 && !twice; i++) {
		Bytes const all = port.written();
		auto const first = std::search(all.begin(), all.end(), get1.begin(), get1.end());
		twice = first != all.end() && std::search(first + 1, all.end(), get1.begin(), get1.end()) != all.end();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	port.arrive(entryReply(1));
	bool const next = written(port, getEntry(2));
	runner.stop();
	CHECK(twice);
	CHECK(next);
}

// The stop waits for what it wrote (the palette put back, Live mode) to leave the port's buffer for the driver, not
// only to reach that buffer, since closing the port could drop it, but within the same 700 ms deadline: a port whose
// buffer never empties holds the stop that long, and no longer.
TEST(SurfaceRunnerMidi, TheStopWaitsForThePortToSendWhatItWroteUntilItsDeadline) {
	bootOnce();
	FakePort port;
	port.neverEmpties();
	surface::Runner runner;
	runner.start(midiOnly(port));
	auto const before = std::chrono::steady_clock::now();
	runner.stop();
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
	CHECK(took >= 0.6);
	CHECK(took < 1.0); // 700 ms and the pump's slack, with room for a loaded machine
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
	answerUserModeAndIdentity(port); // what the link sends waits until the start's commands are answered
	PIC::setLEDOn(8);
	PIC::flush();
	bool const lit = written(port, {0xB0, 0x31, 0x7F});
	auto const stats = runner.stop();
	CHECK(lit);
	CHECK(stats.midiOut >= 1);
	PIC::setLEDOff(8); // as the tests after this expect it
	PIC::flush();
}

namespace {
/// Waits up to a second for the runner to have written needle at least n times.
bool writtenTimes(FakePort& port, Bytes const& needle, int n) {
	for (int i = 0; i < 200; i++) {
		Bytes const all = port.written();
		int found = 0;
		for (auto at = all.begin(); (at = std::search(at, all.end(), needle.begin(), needle.end())) != all.end(); ++at) {
			found++;
		}
		if (found >= n) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}
} // namespace

// docs/ux/push-button-leds.md section 3.2: the runner is Setup's (CC 30, B0 1E) one LED writer, with no WAV take as
// well (no recorder here): once the link has started, Setup is dim 16 (10); held, 127 (7F); let go, 16 again.
TEST(SurfaceRunnerMidi, SetupIsDimAndBrightWhileHeldWithNoWavTake) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	answerUserModeAndIdentity(port);
	bool const dim = written(port, {0xB0, 0x1E, 0x10});
	port.arrive({0xB0, 0x1E, 0x7F});
	bool const held = written(port, {0xB0, 0x1E, 0x7F});
	port.arrive({0xB0, 0x1E, 0x00});
	bool const let = writtenTimes(port, {0xB0, 0x1E, 0x10}, 2);
	runner.stop();
	CHECK(dim);
	CHECK(held);
	CHECK(let);
}

// A port whose buffer is full for a while (rawmidi's write gives -EAGAIN) holds the runner's messages back, not loses
// them: once it takes bytes again, an LED the firmware lit meanwhile still reaches the Push 2, whole (B0 31 7F, as in
// AnLedTheFirmwareLightsIsWrittenToThePort).
TEST(SurfaceRunnerMidi, AMessageAFullPortWontTakeGoesOutWholeOnceItTakesBytesAgain) {
	bootOnce();
	FakePort port;
	port.takePerWrite(0);
	surface::Runner runner;
	auto options = midiOnly(port);
	options.replyTimeoutSeconds = 0.01; // the full port can't take the start's commands, so no reply comes
	runner.start(options);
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

// The firmware frozen by an error (freeze_wait.h) with the Push 2 as the surface: the runner's thread goes on.
// A port that stays full for long: the queue fills (1024 messages) and what comes after is dropped, so the Push 2 has
// missed something. Once the port takes bytes again and the queue has emptied, it is shown everything again, from User
// mode on, once. The right and left arrows (CC 45 and 44) repaint the 64 pads each.
TEST(SurfaceRunnerMidi, APushThatMissedMessagesIsShownEverythingAgainOnceItsPortTakesBytes) {
	bootOnce();
	FakePort port;
	surface::Runner runner;
	auto options = midiOnly(port);
	options.replyTimeoutSeconds = 0.05;
	runner.start(options);
	answerUserModeAndIdentity(port);
	CHECK(written(port, getEntry(1))); // started
	port.takePerWrite(0);
	for (int i = 0; i < 12; i++) {
		port.arrive({0xB0, 45, 127, 0xB0, 45, 0});
		port.arrive({0xB0, 44, 127, 0xB0, 44, 0});
	}
	for (int i = 0; i < 200 && port.waiting(); i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(30));
	size_t const before = port.written().size();
	port.takePerWrite(SIZE_MAX);
	auto const starts = [&] {
		Bytes const all = port.written();
		int times = 0;
		for (auto at = all.begin() + long(before); (at = std::search(at, all.end(), kUserMode.begin(), kUserMode.end())) != all.end();
		     ++at) {
			times++;
		}
		return times;
	};
	for (int i = 0; i < 200 && starts() == 0; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(200)); // the start over, and a second one, if any, begun
	int const again = starts();
	auto const stats = runner.stop();
	CHECK_EQUAL(1, again);
	CHECK(stats.midiOutDropped > 0);
	CHECK_EQUAL(1, stats.shownAgain);
	CHECK_EQUAL(1, stats.midiOpens); // the same port all along
}

TEST_GROUP(SurfaceRunnerFreeze) {
	void setup() override {
		bootOnce();
		freeze_wait::enable(nullptr);
	}
	void teardown() override {
		freeze_wait::disable();
		std::this_thread::sleep_for(std::chrono::milliseconds(50)); // the stop thread done with a signal sent
		host_stop::reset();
	}
};

namespace {
/// Waits up to two seconds for the popup slot to show a freeze.
bool frozenShows() {
	for (int i = 0; i < 400; i++) {
		if (popup_text::slot().read().kind == popup_text::Kind::freeze) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return false;
}
void freezeInATask() {
	freezeWithError("TEST");
}
} // namespace

// The Push 2's Master button is CC 28 (Push 2 doc, MIDI Mapping): its press resumes the firmware.
TEST(SurfaceRunnerFreeze, ThePush2sMasterButtonResumesTheFirmware) {
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	bool shown = false;
	std::thread player([&] {
		shown = frozenShows();
		port.arrive({0xB0, 28, 0x7F});
		port.arrive({0xB0, 28, 0x00});
	});
	freezeWithError("TEST"); // returns: resumed
	player.join();
	runner.stop();
	CHECK(shown);
	CHECK_FALSE(host_stop::requested());
}

// SIGTERM while the firmware is frozen in one of its tasks: the main loop ends, and the runner's stop gives the Push 2
// back, its palette put back and Live mode last. The palette is read during the freeze, on the runner's own thread.
TEST(SurfaceRunnerFreeze, AStopWhileFrozenEndsTheRunAndGivesThePush2Back) {
	FakePort port;
	surface::Runner runner;
	runner.start(midiOnly(port));
	bool shown = false;
	bool asked = true;
	std::chrono::steady_clock::time_point stoppedAt;
	std::thread player([&] {
		shown = frozenShows();
		answerUserModeAndIdentity(port);
		for (uint8_t entry = 1; entry <= 63 && asked; entry++) {
			asked = written(port, getEntry(entry));
			port.arrive(entryReply(entry));
		}
		asked = asked && written(port, kReapply);
		stoppedAt = std::chrono::steady_clock::now();
		kill(getpid(), SIGTERM);
	});
	addOnceTask(&freezeInATask, 0, 0.01, "freeze", RESOURCE_NONE);
	host_main::run(60);
	auto const ended = std::chrono::steady_clock::now();
	player.join();
	runner.stop();
	CHECK(shown);
	CHECK(asked);
	CHECK(host_stop::requested());
	CHECK(std::chrono::duration<double>(ended - stoppedAt).count() < 1.0);
	Bytes const all = port.written();
	Bytes const firstPutBack{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, 1, 1, 0, 0, 0, 0, 0, 0x7F, 0, 0xF7};
	auto const putBack = std::search(all.begin(), all.end(), firstPutBack.begin(), firstPutBack.end());
	CHECK(putBack != all.end());
	CHECK(all.size() >= kLiveMode.size());
	CHECK(std::equal(kLiveMode.begin(), kLiveMode.end(), all.end() - kLiveMode.size()));
}
