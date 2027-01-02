// The Push 2's port over ALSA rawmidi (push2_rawmidi.cpp), on a stand-in for ALSA (fake_rawmidi.h): how it closes. In the
// kernel (sound/core/rawmidi.c, 7.0) closing an output drains it, and a drain waits up to 10 s for a
// buffer that isn't empty, also of a port that has been unplugged; an empty buffer costs it at most 50 ms, for the USB
// transfers under way. The stand-in counts those seconds and doesn't wait them.
#include "CppUTest/TestHarness.h"
#include "fake_rawmidi.h"
#include "push2_rawmidi.h"
#include <array>
#include <cstdint>

using fake_rawmidi::port;

namespace {
constexpr std::array<uint8_t, 3> kNote = {0x90, 36, 127};
std::unique_ptr<surface::MidiPort> opened() {
	port = {};
	port.devices = {{.inputs = {"Ableton Push 2 User Port"}, .outputs = {"Ableton Push 2 User Port"}}};
	auto to = surface::openPush2UserPort(true);
	CHECK(to != nullptr);
	CHECK_EQUAL(kNote.size(), to->write(kNote));
	return to;
}
} // namespace

TEST_GROUP(Push2RawMidi){};

// The clean stop: all of it seen gone to the driver, then the transfers under way waited for, so Live mode isn't cut off.
TEST(Push2RawMidi, ClosedOnceEmptyItWaitsForTheTransfersUnderWay) {
	auto push = opened();
	CHECK_FALSE(push->outputEmpty());
	port.waiting = 0; // the driver has taken it
	CHECK(push->outputEmpty());
	push.reset();
	CHECK(port.drained);
	CHECK_EQUAL(0, port.transfersCut);
	CHECK(port.waited < 0.2);
}

// A Push 2 that takes nothing any more, at a stop cut short by its deadline: what waits is dropped, not waited for.
TEST(Push2RawMidi, ClosedWithBytesWaitingItDoesntWaitForThem) {
	auto push = opened();
	CHECK_FALSE(push->outputEmpty());
	push.reset();
	CHECK(port.waited < 0.2);
}

// Unplugged with bytes still waiting: the surface's thread closes the port and looks for the Push 2 again at once.
TEST(Push2RawMidi, UnpluggedWithBytesWaitingItClosesAtOnce) {
	auto push = opened();
	port.unplugged = true;
	std::array<uint8_t, 8> into{};
	CHECK_EQUAL(0u, push->read(into));
	CHECK(push->gone());
	push.reset();
	CHECK(port.waited < 0.2);
}
