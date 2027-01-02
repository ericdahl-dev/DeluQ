// USB MIDI's ports over ALSA rawmidi (usb_midi_alsa.cpp), on a stand-in for ALSA (fake_rawmidi.h): which are listed, how
// one with no output is read, and what an unplug costs the MIDI writer's thread.
#include "CppUTest/TestHarness.h"
#include "fake_rawmidi.h"
#include "usb_midi_alsa.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <string>
#include <unistd.h>
#include <vector>

using fake_rawmidi::port;

namespace {
thread_local size_t allocated = 0; ///< operator new's calls on this thread
}
// This program's own operator new, to count with.
void* operator new(size_t size) {
	allocated++;
	if (void* const at = std::malloc(size == 0 ? 1 : size)) {
		return at;
	}
	throw std::bad_alloc();
}
void operator delete(void* at) noexcept {
	std::free(at);
}
void operator delete(void* at, size_t) noexcept {
	std::free(at);
}

namespace {
constexpr std::array<uint8_t, 3> kNote = {0x90, 60, 100};
std::unique_ptr<surface::MidiPort> openOnly(fake_rawmidi::Device device) {
	port = {};
	port.devices = {std::move(device)};
	auto const ports = usb_midi::listAlsaPorts();
	CHECK_EQUAL(1u, ports.size());
	auto opened = usb_midi::openAlsaPort(ports[0]);
	CHECK(opened != nullptr);
	return opened;
}
} // namespace

TEST_GROUP(UsbMidiAlsa){};

// A subdevice with an input alone is a port too, at its own address; one with both is one port, not two.
TEST(UsbMidiAlsa, PortsAreListedFromTheInputSideToo) {
	port = {};
	port.devices = {{.inputs = {"Keys"}, .outputs = {}},
	                {.inputs = {"Box 1", "Box 2"}, .outputs = {"Box 1"}},
	                {.inputs = {}, .outputs = {"Synth"}}};
	auto const ports = usb_midi::listAlsaPorts();
	CHECK_EQUAL(4u, ports.size());
	STRCMP_EQUAL("Keys", ports[0].name.c_str());
	STRCMP_EQUAL("hw:0,0,0", ports[0].address.c_str());
	CHECK_FALSE(ports[0].hasOutput);
	STRCMP_EQUAL("Box 1", ports[1].name.c_str());
	CHECK(ports[1].hasOutput);
	STRCMP_EQUAL("Box 2", ports[2].name.c_str());
	STRCMP_EQUAL("hw:0,1,1", ports[2].address.c_str());
	CHECK_FALSE(ports[2].hasOutput);
	STRCMP_EQUAL("Synth", ports[3].name.c_str());
	CHECK(ports[3].hasOutput);
}

// A port with no output is read, and takes what is sent to it, which goes nowhere: nothing waits for it to have room.
TEST(UsbMidiAlsa, APortWithNoOutputIsReadAndWhatIsSentToItGoesNowhere) {
	auto keys = openOnly({.inputs = {"Keys"}, .outputs = {}});
	port.incoming.assign(kNote.begin(), kNote.end());
	std::array<uint8_t, 8> into{};
	CHECK_EQUAL(3u, keys->read(into));
	CHECK(std::equal(kNote.begin(), kNote.end(), into.begin()));
	CHECK_EQUAL(3u, keys->write(kNote));
	CHECK_EQUAL(0u, port.waiting);
	CHECK(keys->outputEmpty());
	CHECK_FALSE(keys->gone());
	port.unplugged = true;
	CHECK_EQUAL(0u, keys->read(into));
	CHECK(keys->gone());
}

// The MIDI writer finds a port unplugged as it reads or writes: nothing is allocated there. The words are made by
// whoever closes the port.
TEST(UsbMidiAlsa, AnUnplugAllocatesNothingOnTheWritersThread) {
	std::array<uint8_t, 8> into{};
	for (bool const reading : {true, false}) {
		auto box = openOnly({.inputs = {"Box"}, .outputs = {"Box"}});
		port.unplugged = true;
		size_t const before = allocated;
		size_t const n = reading ? box->read(into) : box->write(kNote);
		bool const gone = box->gone();
		size_t const after = allocated;
		CHECK_EQUAL(0u, n);
		CHECK(gone);
		CHECK_EQUAL(before, after);
		STRCMP_EQUAL(reading ? "reading failed (No such device)" : "writing failed (No such device)",
		             box->whyGone().c_str());
	}
}
