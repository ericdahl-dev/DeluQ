// USB MIDI out (usb_midi_out.h): the USB MIDI ports other than the Push 2's, found by name, written from the MIDI
// writer, never from the engine's side. The ports are the test's own (a fake rawmidi port behind
// surface::MidiPort), and the times are seconds the test makes up.
#include "CppUTest/TestHarness.h"
#include "usb_midi_out.h"
#include <array>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <unistd.h>
#include <vector>

using usb_midi::Event;
using usb_midi::Out;
using usb_midi::PortInfo;

namespace {
/// What one fake port was given, kept after the port itself is closed.
struct Wire {
	std::vector<uint8_t> bytes; ///< Everything the port took, in order
	bool gone = false;          ///< Set by the test: the port has stopped working (unplugged)
	size_t takes = 1 << 20;     ///< How many bytes the port takes at most, per write
	bool closed = false;        ///< The port was closed
	std::deque<uint8_t> incoming; ///< Bytes the far end has sent (a keyboard), not read yet (USB MIDI in, v6gzc943)
	int file = -1;                ///< The port's file for poll() (a pipe's reading end), or -1: it has none
	int reads = 0;                ///< Times the port was read
};

class FakePort : public surface::MidiPort {
public:
	explicit FakePort(std::shared_ptr<Wire> wire) : wire_(std::move(wire)) {}
	~FakePort() override { wire_->closed = true; }
	/// As a non-blocking rawmidi read: what has arrived, at most into.size(), 0 if nothing.
	int inputFile() const override { return wire_->file; }
	size_t read(std::span<uint8_t> into) override {
		wire_->reads++;
		size_t n = 0;
		while (n < into.size() && !wire_->incoming.empty()) {
			into[n++] = wire_->incoming.front();
			wire_->incoming.pop_front();
		}
		return n;
	}
	size_t write(std::span<uint8_t const> bytes) override {
		if (wire_->gone) {
			return 0;
		}
		size_t const n = std::min(bytes.size(), wire_->takes);
		wire_->bytes.insert(wire_->bytes.end(), bytes.begin(), bytes.begin() + long(n));
		return n;
	}
	bool outputEmpty() override { return true; }
	bool gone() override { return wire_->gone; }

private:
	std::shared_ptr<Wire> wire_;
};

PortInfo const kPushLive{.address = "hw:0,0,0", .name = "Ableton Push 2 Live Port", .usbId = "2982:1967"};
PortInfo const kPushUser{.address = "hw:0,0,1", .name = "Ableton Push 2 User Port", .usbId = "2982:1967"};
PortInfo midihub(char letter) {
	int const sub = letter - 'A';
	return {.address = "hw:1,0," + std::to_string(sub), .name = std::string("Midihub MH-24V00BD ") + letter,
	        .usbId = "16d0:0c9c", .subdevice = sub};
}

/// The ports the test has plugged in, and the wires of the ports opened on them, by name.
struct Plugs {
	std::vector<PortInfo> there;
	std::vector<std::pair<std::string, std::shared_ptr<Wire>>> opened;
	std::vector<std::string> log;

	Out::Options options() {
		return {.list = [this] { return there; },
		        .open =
		            [this](PortInfo const& port) -> std::unique_ptr<surface::MidiPort> {
			            auto wire = std::make_shared<Wire>();
			            opened.emplace_back(port.name, wire);
			            return std::make_unique<FakePort>(wire);
		            },
		        .log = [this](std::string const& line) { log.push_back(line); },
		        .lookEverySeconds = 1.0};
	}
	/// The last port opened by this name.
	Wire& wire(std::string const& name) {
		for (auto it = opened.rbegin(); it != opened.rend(); ++it) {
			if (it->first == name) {
				return *it->second;
			}
		}
		FAIL("no port of that name was opened");
		return *opened.front().second;
	}
};

/// CC123 (all notes off) on each of the 16 channels, as a port gets it when it is found.
std::vector<uint8_t> allNotesOffEverywhere() {
	std::vector<uint8_t> bytes;
	for (uint8_t channel = 0; channel < 16; channel++) {
		bytes.insert(bytes.end(), {uint8_t(0xB0 | channel), 123, 0});
	}
	return bytes;
}

/// The engine's side takes what the writer has to tell it: every event, in order.
std::vector<Event> events(Out& out) {
	std::vector<Event> all;
	Event event{};
	while (out.nextEvent(event)) {
		all.push_back(event);
	}
	return all;
}
} // namespace

TEST_GROUP(UsbMidiOut){};

// A note the engine sends to a port's slot reaches that port, as raw MIDI, when the writer pumps.
TEST(UsbMidiOut, ANoteSentToAPortsSlotReachesThePort) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	auto const found = events(out);
	CHECK_EQUAL(1, found.size());
	CHECK(found[0].kind == Event::Kind::found);
	STRCMP_EQUAL("Midihub MH-24V00BD A", found[0].name);
	Wire& wire = plugs.wire("Midihub MH-24V00BD A");
	wire.bytes.clear();

	uint8_t const noteOn[] = {0x90, 60, 100};
	CHECK(out.send(found[0].slot, noteOn));
	out.pump(0.001);
	CHECK(std::vector<uint8_t>({0x90, 60, 100}) == wire.bytes);
}

// Only USB MIDI ports other than the Push 2's are opened: not the Push's Live Port nor its User Port (the surface
// runner's), and not a port of no USB device (a virtual one).
TEST(UsbMidiOut, ThePush2sPortsAndPortsOfNoUsbDeviceAreNotOpened) {
	Plugs plugs;
	plugs.there = {kPushLive, kPushUser, {.address = "hw:4,0,0", .name = "Virtual Raw MIDI 4-0", .usbId = ""},
	               midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	CHECK_EQUAL(1, plugs.opened.size());
	STRCMP_EQUAL("Midihub MH-24V00BD A", plugs.opened[0].first.c_str());
}

// Each of a Midihub's four ports is a port of its own, named as the system names it, in a slot of its own, with
// product ID of its own (the vendor ID stays the device's), so the engine keeps four devices, not one renamed.
TEST(UsbMidiOut, EachPortOfADeviceIsAPortOfItsOwn) {
	Plugs plugs;
	plugs.there = {kPushLive, kPushUser, midihub('A'), midihub('B'), midihub('C'), midihub('D')};
	Out out(plugs.options());
	out.pump(0.0);
	auto const found = events(out);
	CHECK_EQUAL(4, found.size());
	char const* const names[] = {"Midihub MH-24V00BD A", "Midihub MH-24V00BD B", "Midihub MH-24V00BD C",
	                             "Midihub MH-24V00BD D"};
	for (int i = 0; i < 4; i++) {
		STRCMP_EQUAL(names[i], found[i].name);
		CHECK_EQUAL(i, found[i].slot);
		CHECK_EQUAL(0x16d0, found[i].vendorId);
		CHECK(found[i].productId != 0);
		for (int j = 0; j < i; j++) {
			CHECK(found[i].productId != found[j].productId);
		}
	}
	CHECK(std::vector<std::string>({"Midihub MH-24V00BD A: found", "Midihub MH-24V00BD B: found",
	                                "Midihub MH-24V00BD C: found", "Midihub MH-24V00BD D: found"})
	      == plugs.log);
}

// A port found gets all notes off (CC123) on all 16 channels before anything the engine sends it.
TEST(UsbMidiOut, APortFoundGetsAllNotesOffOnEveryChannelFirst) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	auto const found = events(out);
	uint8_t const noteOn[] = {0x91, 64, 90};
	CHECK(out.send(found[0].slot, noteOn));
	out.pump(0.001);
	std::vector<uint8_t> expected = allNotesOffEverywhere();
	expected.insert(expected.end(), {0x91, 64, 90});
	CHECK(expected == plugs.wire("Midihub MH-24V00BD A").bytes);
}

// What the engine sends before it has taken the found event goes nowhere: the slot isn't attached yet.
TEST(UsbMidiOut, ASlotTakesNothingUntilTheEngineHasTakenItsPort) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	uint8_t const noteOn[] = {0x90, 60, 100};
	CHECK_FALSE(out.send(0, noteOn));
	out.pump(0.0);
	CHECK_FALSE(out.send(0, noteOn));
	out.pump(0.001);
	CHECK(allNotesOffEverywhere() == plugs.wire("Midihub MH-24V00BD A").bytes);
}

// A port whose buffer is full takes what it can; the rest goes on a later pass, in order, nothing lost.
TEST(UsbMidiOut, WhatAFullPortDoesntTakeGoesOnALaterPassInOrder) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	auto const found = events(out);
	Wire& wire = plugs.wire("Midihub MH-24V00BD A");
	wire.takes = 5;
	uint8_t const on[] = {0x90, 60, 100};
	uint8_t const off[] = {0x80, 60, 0};
	CHECK(out.send(found[0].slot, on));
	CHECK(out.send(found[0].slot, off));
	for (int pass = 1; pass <= 20; pass++) {
		out.pump(0.001 * pass);
	}
	std::vector<uint8_t> expected = allNotesOffEverywhere();
	expected.insert(expected.end(), {0x90, 60, 100, 0x80, 60, 0});
	CHECK(expected == wire.bytes);
}

// Playback stopped: CC123 on each channel that has a note held, and only those; the notes are then forgotten.
TEST(UsbMidiOut, AllNotesOffGoesToEachChannelWithANoteHeld) {
	Plugs plugs;
	plugs.there = {midihub('A'), midihub('B')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	uint8_t const onA1[] = {0x90, 60, 100};
	uint8_t const onA2[] = {0x92, 62, 100};
	uint8_t const onOffA4[] = {0x93, 64, 100};
	uint8_t const offA4[] = {0x83, 64, 0};
	uint8_t const zeroVelocityOffB[] = {0x95, 40, 0};
	uint8_t const onB[] = {0x95, 40, 100};
	for (auto message : {std::span<uint8_t const>(onA1), std::span<uint8_t const>(onA2), std::span<uint8_t const>(onOffA4),
	                     std::span<uint8_t const>(offA4)}) {
		CHECK(out.send(0, message));
	}
	CHECK(out.send(1, onB));
	CHECK(out.send(1, zeroVelocityOffB));
	out.pump(0.001);
	plugs.wire("Midihub MH-24V00BD A").bytes.clear();
	plugs.wire("Midihub MH-24V00BD B").bytes.clear();

	out.allNotesOff();
	out.pump(0.002);
	CHECK(std::vector<uint8_t>({0xB0, 123, 0, 0xB2, 123, 0}) == plugs.wire("Midihub MH-24V00BD A").bytes);
	CHECK(plugs.wire("Midihub MH-24V00BD B").bytes.empty());
	CHECK_FALSE(out.held(0, 0, 60));
	out.allNotesOff(); // nothing held now: nothing sent
	out.pump(0.003);
	CHECK(std::vector<uint8_t>({0xB0, 123, 0, 0xB2, 123, 0}) == plugs.wire("Midihub MH-24V00BD A").bytes);
}

// Unplugged mid-note, then plugged back: the port is closed and said gone, its held note forgotten (nothing can reach
// a port that isn't there), what the engine sent meanwhile is dropped, and when it is back, in the same slot, all
// notes off on all 16 channels comes first, then only what was sent after the engine took it back.
TEST(UsbMidiOut, UnpluggedMidNoteThenPluggedBack) {
	Plugs plugs;
	plugs.there = {midihub('A'), midihub('B')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	uint8_t const noteOn[] = {0x90, 60, 100};
	CHECK(out.send(1, noteOn));
	out.pump(0.001);
	CHECK(out.held(1, 0, 60));

	Wire& first = plugs.wire("Midihub MH-24V00BD B");
	first.gone = true;
	plugs.there = {midihub('A')};
	uint8_t const noteOff[] = {0x80, 60, 0};
	CHECK(out.send(1, noteOff)); // the engine hasn't heard yet: taken, and dropped by the writer
	out.pump(0.002);
	CHECK(first.closed);
	auto const gone = events(out);
	CHECK_EQUAL(1, gone.size());
	CHECK(gone[0].kind == Event::Kind::gone);
	CHECK_EQUAL(1, gone[0].slot);
	CHECK_FALSE(out.held(1, 0, 60));
	CHECK_FALSE(out.send(1, noteOn)); // detached: nothing taken
	CHECK_EQUAL("Midihub MH-24V00BD B: gone", plugs.log.back());

	plugs.there = {midihub('A'), midihub('B')};
	out.pump(0.5); // not looked for again yet
	CHECK_EQUAL(2, plugs.opened.size()); // A and B, once each: B not opened again yet
	out.pump(1.0);
	auto const back = events(out);
	CHECK_EQUAL(1, back.size());
	CHECK(back[0].kind == Event::Kind::found);
	CHECK_EQUAL(1, back[0].slot);
	CHECK_EQUAL("Midihub MH-24V00BD B: found", plugs.log.back());
	uint8_t const nextNote[] = {0x90, 67, 80};
	CHECK(out.send(1, nextNote));
	out.pump(1.001);
	Wire& second = plugs.wire("Midihub MH-24V00BD B");
	CHECK(&first != &second);
	std::vector<uint8_t> expected = allNotesOffEverywhere();
	expected.insert(expected.end(), {0x90, 67, 80});
	CHECK(expected == second.bytes);
	CHECK(std::vector<uint8_t>({0x90, 60, 100}) == std::vector<uint8_t>(first.bytes.end() - 3, first.bytes.end()));
}

// A port that disappears from the list goes, though nothing was written to it to find out.
TEST(UsbMidiOut, APortNoLongerListedGoesWithoutAWrite) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	plugs.there = {};
	out.pump(1.0);
	CHECK(plugs.wire("Midihub MH-24V00BD A").closed);
	auto const gone = events(out);
	CHECK_EQUAL(1, gone.size());
	CHECK(gone[0].kind == Event::Kind::gone);
}

// More ports than the engine has slots for: the rest aren't used, and that is said once.
TEST(UsbMidiOut, PortsPastTheSlotsAreNotUsed) {
	Plugs plugs;
	for (char c = 'A'; c <= 'H'; c++) {
		plugs.there.push_back(midihub(c));
	}
	Out out(plugs.options());
	out.pump(0.0);
	out.pump(1.0);
	CHECK_EQUAL(usb_midi::kSlots, plugs.opened.size());
	CHECK_EQUAL(usb_midi::kSlots, events(out).size());
	int notUsed = 0;
	for (auto const& line : plugs.log) {
		notUsed += line.find("not used") != std::string::npos;
	}
	CHECK_EQUAL(2, notUsed);
}

// A port of no USB device known gets vendor 0 and a product ID from its name, never 0.
TEST(UsbMidiOut, APortOfNoKnownDeviceGetsIdsFromItsName) {
	auto const a = usb_midi::engineIds({.address = "hw:5,0,0", .name = "Some Port A"});
	auto const b = usb_midi::engineIds({.address = "hw:5,0,1", .name = "Some Port B"});
	CHECK_EQUAL(0, a.first);
	CHECK(a.second != 0);
	CHECK(a.second != b.second);
}

// The real product ID goes with a device's first port alone: its other ports, and one of no USB device, have none.
TEST(UsbMidiOut, OnlyADevicesFirstPortHasItsRealProductId) {
	CHECK_EQUAL(0x0061, usb_midi::usbProductId({.address = "hw:2,0,0", .name = "XL MIDI 1", .usbId = "1235:0061"}));
	CHECK_EQUAL(0, usb_midi::usbProductId({.address = "hw:2,0,1", .name = "XL MIDI 2", .usbId = "1235:0061"}));
	CHECK_EQUAL(0, usb_midi::usbProductId({.address = "hw:2,1,0", .name = "XL MIDI 3", .usbId = "1235:0061"}));
	CHECK_EQUAL(0, usb_midi::usbProductId({.address = "hw:2,0,0", .name = "Some Port"}));

	Plugs plugs;
	plugs.there = {{.address = "hw:2,0,0", .name = "XL MIDI 1", .usbId = "1235:0061"},
	               {.address = "hw:2,0,1", .name = "XL MIDI 2", .usbId = "1235:0061", .subdevice = 1}};
	Out out(plugs.options());
	out.pump(1.0);
	auto const found = events(out);
	CHECK_EQUAL(2, found.size());
	CHECK_EQUAL(0x0061, found[0].usbProductId);
	CHECK_EQUAL(0, found[1].usbProductId);
}

// A port that won't open (busy: another program has it) is tried again every second, and said once, not every time.
TEST(UsbMidiOut, APortThatWontOpenIsSaidOnce) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out::Options options = plugs.options();
	bool busy = true;
	auto open = options.open;
	options.open = [&](PortInfo const& port) -> std::unique_ptr<surface::MidiPort> {
		return busy ? nullptr : open(port);
	};
	Out out(options);
	out.pump(0.0);
	out.pump(1.0);
	out.pump(2.0);
	CHECK(std::vector<std::string>({"Midihub MH-24V00BD A: can't open; tried again every 1 s"}) == plugs.log);
	CHECK_EQUAL(0, events(out).size());
	busy = false;
	out.pump(3.0);
	CHECK_EQUAL("Midihub MH-24V00BD A: found", plugs.log.back());
	CHECK_EQUAL(1, events(out).size());
}

// Unplugged and plugged back between two looks, the port comes back at another address (the card renumbered): the
// handle open on the old address is stale, so the port is closed and said gone, then opened again at its new address.
TEST(UsbMidiOut, APortBackAtAnotherAddressIsOpenedAgainThere) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	std::vector<std::string> addresses;
	Out::Options options = plugs.options();
	auto open = options.open;
	options.open = [&](PortInfo const& port) {
		addresses.push_back(port.address);
		return open(port);
	};
	Out out(options);
	out.pump(0.0);
	events(out);
	Wire& first = plugs.wire("Midihub MH-24V00BD A");
	PortInfo moved = midihub('A');
	moved.address = "hw:2,0,0";
	plugs.there = {moved};
	out.pump(1.0);
	CHECK(first.closed);
	auto const got = events(out);
	CHECK_EQUAL(2, got.size());
	CHECK(got[0].kind == Event::Kind::gone);
	CHECK(got[1].kind == Event::Kind::found);
	CHECK_EQUAL(got[0].slot, got[1].slot);
	CHECK(std::vector<std::string>({"hw:1,0,0", "hw:2,0,0"}) == addresses);
}

// Two ports of the same name (two Midihubs of one model): the first is used, the second isn't, and that is said once.
TEST(UsbMidiOut, ASecondPortOfTheSameNameIsNotUsedAndSaidOnce) {
	Plugs plugs;
	PortInfo twin = midihub('A');
	twin.address = "hw:2,0,0";
	plugs.there = {midihub('A'), twin};
	Out out(plugs.options());
	out.pump(0.0);
	out.pump(1.0);
	out.pump(2.0);
	CHECK_EQUAL(1, plugs.opened.size());
	CHECK_EQUAL(1, events(out).size());
	CHECK(std::vector<std::string>({"Midihub MH-24V00BD A: found",
	                                "Midihub MH-24V00BD A: another port of this name, at hw:2,0,0, not used"})
	      == plugs.log);
}

// A port unplugged frees its slot for another: four ports come and go, four others are plugged in, and all four are
// used, the slots of the ports gone longest reused once no slot is left that was never used.
TEST(UsbMidiOut, APortUnpluggedFreesItsSlotForAnother) {
	Plugs plugs;
	plugs.there = {midihub('A'), midihub('B'), midihub('C'), midihub('D')};
	Out out(plugs.options());
	out.pump(0.0);
	CHECK_EQUAL(4, events(out).size());
	plugs.there = {};
	out.pump(1.0);
	auto const gone = events(out);
	CHECK_EQUAL(4, gone.size());
	plugs.there = {midihub('E'), midihub('F'), midihub('G'), midihub('H')};
	out.pump(2.0);
	auto const found = events(out);
	CHECK_EQUAL(4, found.size());
	int const slots[] = {4, 5, 0, 1}; // two never used, then A's and B's, which went first
	for (int i = 0; i < 4; i++) {
		CHECK(found[i].kind == Event::Kind::found);
		CHECK_EQUAL(slots[i], found[i].slot);
	}
	for (auto const& line : plugs.log) {
		CHECK(line.find("not used") == std::string::npos);
	}
}

// A note off dropped for a full ring would leave its note held until the song stops: its channel is owed all notes
// off, which goes as soon as there is room, at the next send or sendOwed() (the engine's task calls it), before
// anything else.
TEST(UsbMidiOut, ANoteOffDroppedForAFullRingIsMadeGoodWithAllNotesOff) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	out.pump(0.001);
	Wire& wire = plugs.wire("Midihub MH-24V00BD A");
	wire.bytes.clear();
	uint8_t const on[] = {0x93, 60, 100};
	CHECK(out.send(0, on));
	uint8_t const clock[] = {0xF8};
	while (out.send(0, clock)) {
	}
	uint8_t const off[] = {0x83, 60, 0};
	CHECK_FALSE(out.send(0, off));
	CHECK(out.held(0, 3, 60));
	out.pump(0.002); // the ring emptied
	CHECK_EQUAL(0xF8, wire.bytes.back());

	out.sendOwed();
	out.pump(0.003);
	CHECK(std::vector<uint8_t>({0xB3, 123, 0}) == std::vector<uint8_t>(wire.bytes.end() - 3, wire.bytes.end()));
	CHECK_FALSE(out.held(0, 3, 60));
	out.sendOwed(); // paid: nothing more
	out.pump(0.004);
	CHECK(std::vector<uint8_t>({0xB3, 123, 0}) == std::vector<uint8_t>(wire.bytes.end() - 3, wire.bytes.end()));

	// Owed again, then paid by the next send, ahead of it.
	CHECK(out.send(0, on));
	while (out.send(0, clock)) {
	}
	CHECK_FALSE(out.send(0, off));
	out.pump(0.005);
	uint8_t const next[] = {0x95, 40, 90};
	CHECK(out.send(0, next));
	out.pump(0.006);
	CHECK(std::vector<uint8_t>({0xB3, 123, 0, 0x95, 40, 90})
	      == std::vector<uint8_t>(wire.bytes.end() - 6, wire.bytes.end()));
}

// At the end (the writer's thread stopped), drain() writes out what waits, without looking for ports, until every port
// has taken it all, however little a port takes at once; a port that takes nothing holds it up no longer than its
// bound.
TEST(UsbMidiOut, DrainWritesOutWhatWaitsWithinItsBound) {
	Plugs plugs;
	plugs.there = {midihub('A'), midihub('B')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	plugs.wire("Midihub MH-24V00BD A").takes = 5;
	plugs.wire("Midihub MH-24V00BD B").takes = 0;
	uint8_t const off[] = {0xB2, 123, 0};
	CHECK(out.send(0, off));
	CHECK(out.send(1, off));
	plugs.there = {}; // not looked for again: nothing is closed
	auto const started = std::chrono::steady_clock::now();
	out.drain(0.05);
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	std::vector<uint8_t> expected = allNotesOffEverywhere();
	expected.insert(expected.end(), {0xB2, 123, 0});
	CHECK(expected == plugs.wire("Midihub MH-24V00BD A").bytes);
	CHECK_FALSE(plugs.wire("Midihub MH-24V00BD A").closed);
	CHECK(took >= 0.04);
	CHECK(took < 0.5);
}

// The stop's note off found the ring full: all notes off goes out in its place as the drain makes room, before the port
// closes, or the synth would sound on after the engine has gone.
TEST(UsbMidiOut, DrainPaysTheNoteOffsThatFoundNoRoom) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	out.pump(0.001);
	uint8_t const on[] = {0x93, 60, 100};
	CHECK(out.send(0, on));
	uint8_t const clock[] = {0xF8};
	while (out.send(0, clock)) {
	}
	uint8_t const off[] = {0x83, 60, 0};
	CHECK_FALSE(out.send(0, off));
	Wire& wire = plugs.wire("Midihub MH-24V00BD A");
	wire.takes = 100; // a pass doesn't empty it
	out.drain(0.5);
	CHECK(std::vector<uint8_t>({0xB3, 123, 0}) == std::vector<uint8_t>(wire.bytes.end() - 3, wire.bytes.end()));
	CHECK_FALSE(out.held(0, 3, 60));
}

// The writer's thread asks to be real-time (Options::realtime) before its first pass, on itself; refused, it runs on
// as an ordinary thread, and the log says so once, with why. Either way it finds the ports.
namespace {
struct Started {
	std::vector<std::string> log;
	std::thread::id asked;
	bool found = false;
};
Started startWith(bool allowed) {
	Started started;
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out::Options options = plugs.options();
	std::mutex mutex;
	options.log = [&](std::string const& line) {
		std::lock_guard const lock(mutex);
		started.log.push_back(line);
	};
	options.realtime = [&, allowed](std::string& how) {
		started.asked = std::this_thread::get_id();
		how = allowed ? "SCHED_FIFO 30" : "not allowed here";
		return allowed;
	};
	Out out(options);
	out.start();
	Event event{};
	auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!started.found && std::chrono::steady_clock::now() < deadline) {
		started.found = out.nextEvent(event);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	out.stop();
	return started;
}
} // namespace

TEST(UsbMidiOut, TheWriterAsksForRealtimeOnItsOwnThread) {
	Started const started = startWith(true);
	CHECK(started.asked != std::thread::id{});
	CHECK(started.asked != std::this_thread::get_id());
	CHECK(started.found);
	CHECK_EQUAL("MIDI writer: real-time (SCHED_FIFO 30)", started.log.front());
}

TEST(UsbMidiOut, RefusedRealtimeTheWriterRunsOrdinaryAndSaysSoOnce) {
	Started const started = startWith(false);
	CHECK(started.found);
	int said = 0;
	for (auto const& line : started.log) {
		said += line.find("MIDI writer") != std::string::npos;
	}
	CHECK_EQUAL(1, said);
	CHECK_EQUAL("MIDI writer: not real-time (not allowed here); an ordinary thread", started.log.front());
}

// The writer's passes, on its thread, as the times its port was asked whether it had gone (once a pass).
namespace {
struct Passes {
	std::mutex mutex;
	std::vector<std::chrono::steady_clock::time_point> at;
	int slowPass = -1;         ///< This pass (counted from 0) takes slowSeconds
	double slowSeconds = 0;
	double seconds = 0; ///< How long the writer ran: as long as asked, or longer on a busy machine
};
class TimingPort : public surface::MidiPort {
public:
	explicit TimingPort(std::shared_ptr<Passes> passes) : passes_(std::move(passes)) {}
	size_t read(std::span<uint8_t> /*into*/) override { return 0; }
	size_t write(std::span<uint8_t const> bytes) override { return bytes.size(); }
	bool outputEmpty() override { return true; }
	/// When each pass got here, after the slow one's wait: so the gap after it is from where it ended.
	bool gone() override {
		double slow = 0;
		{
			std::lock_guard const lock(passes_->mutex);
			slow = int(passes_->at.size()) == passes_->slowPass ? passes_->slowSeconds : 0;
		}
		if (slow > 0) {
			std::this_thread::sleep_for(std::chrono::duration<double>(slow));
		}
		std::lock_guard const lock(passes_->mutex);
		passes_->at.push_back(std::chrono::steady_clock::now());
		return false;
	}

private:
	std::shared_ptr<Passes> passes_;
};
std::shared_ptr<Passes> runPasses(double every, double seconds, int slowPass, double slowSeconds) {
	auto passes = std::make_shared<Passes>();
	passes->slowPass = slowPass;
	passes->slowSeconds = slowSeconds;
	Out out({.list = [] { return std::vector<PortInfo>{midihub('A')}; },
	         .open = [passes](PortInfo const&) -> std::unique_ptr<surface::MidiPort> {
		         return std::make_unique<TimingPort>(passes);
	         },
	         .log = [](std::string const&) {},
	         .lookEverySeconds = 10.0,
	         .pumpEverySeconds = every});
	auto const started = std::chrono::steady_clock::now();
	out.start();
	std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
	out.stop();
	passes->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	return passes;
}
} // namespace

// The writer passes on deadlines a period apart: never more passes than periods in the time it really ran (a sleep never
// ends early, but the test's own can end late), and not far fewer (loose: the tests also run under qemu).
TEST(UsbMidiOut, TheWriterPassesOncePerPeriod) {
	auto const passes = runPasses(0.02, 0.4, -1, 0);
	size_t const count = passes->at.size();
	CHECK(count <= size_t(passes->seconds / 0.02) + 1);
	CHECK(count >= 5);
}

// A pass that runs long (5 periods) isn't made up for with passes back to back: the next one is a period later.
TEST(UsbMidiOut, ASlowPassIsNotFollowedByABurst) {
	auto const passes = runPasses(0.02, 0.4, 3, 0.1);
	CHECK(passes->at.size() > 5);
	double const gap = std::chrono::duration<double>(passes->at[4] - passes->at[3]).count(); // after the slow one
	std::string const said = "the pass after the slow one came " + std::to_string(gap) + " s after it";
	CHECK_TEXT(gap >= 0.01, said.c_str());
}

// Looking for ports (listing them, opening them: ALSA calls that can wait for milliseconds) is a thread of its own's,
// not the writer's: a list that takes 200 ms holds up nothing the engine sends.
TEST(UsbMidiOut, ASlowLookHoldsUpNothingSent) {
	auto record = std::make_shared<Wire>();
	std::atomic<int> lists{0};
	std::atomic<bool> listing{false};
	std::mutex wireMutex;
	struct LockedPort : public surface::MidiPort {
		std::shared_ptr<Wire> wire;
		std::mutex* mutex;
		size_t read(std::span<uint8_t> /*into*/) override { return 0; }
		size_t write(std::span<uint8_t const> bytes) override {
			std::lock_guard const lock(*mutex);
			wire->bytes.insert(wire->bytes.end(), bytes.begin(), bytes.end());
			return bytes.size();
		}
		bool outputEmpty() override { return true; }
	};
	Out out({.list =
	             [&] {
		             if (lists.fetch_add(1) == 1) {
			             listing = true;
			             std::this_thread::sleep_for(std::chrono::milliseconds(200));
			             listing = false;
		             }
		             return std::vector<PortInfo>{midihub('A')};
	             },
	         .open = [&](PortInfo const&) -> std::unique_ptr<surface::MidiPort> {
		         auto port = std::make_unique<LockedPort>();
		         port->wire = record;
		         port->mutex = &wireMutex;
		         return port;
	         },
	         .log = [](std::string const&) {},
	         .lookEverySeconds = 0.05,
	         .pumpEverySeconds = 0.001});
	out.start();
	Event event{};
	auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!out.nextEvent(event) && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	while (!listing && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(listing);
	uint8_t const noteOn[] = {0x90, 60, 100};
	CHECK(out.send(event.slot, noteOn));
	auto const sent = std::chrono::steady_clock::now();
	bool arrived = false;
	while (!arrived && std::chrono::steady_clock::now() - sent < std::chrono::milliseconds(150)) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		std::lock_guard const lock(wireMutex);
		arrived = record->bytes.size() >= 3 && record->bytes.back() == 100;
	}
	double const took = std::chrono::duration<double>(std::chrono::steady_clock::now() - sent).count();
	bool const stillListing = listing;
	out.stop();
	CHECK(arrived);
	CHECK(stillListing); // it came while the list was still being made
	CHECK(took < 0.1);
}

// With no port open the writer has nothing to do: it sleeps until a port is found, not every period.
TEST(UsbMidiOut, WithNoPortTheWriterSleeps) {
	Out out({.list = [] { return std::vector<PortInfo>{}; },
	         .open = [](PortInfo const&) -> std::unique_ptr<surface::MidiPort> { return nullptr; },
	         .log = [](std::string const&) {},
	         .lookEverySeconds = 1.0,
	         .pumpEverySeconds = 0.0005});
	out.start();
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	out.stop();
	CHECK(out.stats().passes <= 5);
}

// The writer's thread is asked again, about every look, whether it is real-time (the engine's thread may have become
// real-time, or stopped being, or the spin guard made the writer ordinary): each change is said once, from the thread
// that looks, not the writer's.
TEST(UsbMidiOut, EachChangeInTheWritersRealtimeIsSaidOnce) {
	std::vector<std::string> log;
	std::mutex mutex;
	std::atomic<int> asked{0};
	std::atomic<std::thread::id> writer{};
	Out out({.list = [] { return std::vector<PortInfo>{midihub('A')}; },
	         .open = [](PortInfo const&) -> std::unique_ptr<surface::MidiPort> {
		         return std::make_unique<FakePort>(std::make_shared<Wire>());
	         },
	         .log =
	             [&](std::string const& line) {
		             std::lock_guard const lock(mutex);
		             if (line.find("MIDI writer") != std::string::npos) {
			             bool const fromTheWriter = std::this_thread::get_id() == writer.load();
			             log.push_back(line + (fromTheWriter ? " (from the writer)" : ""));
		             }
	             },
	         .lookEverySeconds = 0.01,
	         .realtime =
	             [&](std::string& how) {
		             writer.store(std::this_thread::get_id());
		             int const n = asked.fetch_add(1);
		             bool const realtime = n < 3 || n >= 6; // yes, yes, yes, no, no, no, yes...
		             how = realtime ? "SCHED_FIFO 30" : "given up by the spin guard";
		             return realtime;
	             },
	         .pumpEverySeconds = 0.001});
	out.start();
	auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (asked < 9 && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	out.stop();
	std::lock_guard const lock(mutex);
	CHECK(std::vector<std::string>({"MIDI writer: real-time (SCHED_FIFO 30)",
	                                "MIDI writer: not real-time (given up by the spin guard); an ordinary thread",
	                                "MIDI writer: real-time (SCHED_FIFO 30)"})
	      == log);
	STRCMP_EQUAL("real-time (SCHED_FIFO 30)", out.writerPolicy().c_str());
}

// USB MIDI in (Dex v6gzc943): the writer reads each port it has open into the port's input ring, and the engine's side
// takes it (takeInput()) once it has attached the port.
namespace {
/// Every byte the engine's side can take from a slot now.
std::vector<uint8_t> input(Out& out, int slot) {
	std::vector<uint8_t> all;
	uint8_t chunk[64];
	for (size_t n; (n = out.takeInput(slot, chunk)) > 0;) {
		all.insert(all.end(), chunk, chunk + n);
	}
	return all;
}
} // namespace

// A key played on Midihub port C reaches port C's slot, and only it, when the writer pumps.
TEST(UsbMidiOut, BytesAPortSendsReachItsSlotsInput) {
	Plugs plugs;
	plugs.there = {midihub('A'), midihub('C')};
	Out out(plugs.options());
	out.pump(0.0);
	auto const found = events(out);
	int const slotC = found[1].slot;
	plugs.wire("Midihub MH-24V00BD C").incoming = {0x90, 0x3C, 0x64};
	out.pump(0.001);
	CHECK((input(out, slotC) == std::vector<uint8_t>{0x90, 0x3C, 0x64}));
	CHECK(input(out, found[0].slot).empty());
}

// The Push 2's ports are the surface runner's: never opened here, so never read, whatever they send.
TEST(UsbMidiOut, ThePush2sPortsAreNeverRead) {
	Plugs plugs;
	plugs.there = {kPushLive, kPushUser, midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	for (auto const& [name, wire] : plugs.opened) {
		CHECK(name.find("Push 2") == std::string::npos);
	}
	LONGS_EQUAL(1, events(out).size());
}

// Nothing reaches the engine's side from a port it hasn't attached yet: bytes read before are kept for it, in order,
// from the connection's start.
TEST(UsbMidiOut, InputWaitsForTheEngineToTakeThePort) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	plugs.wire("Midihub MH-24V00BD A").incoming = {0xF8};
	out.pump(0.001);
	CHECK(input(out, 0).empty()); // the found event not taken yet
	events(out);
	CHECK((input(out, 0) == std::vector<uint8_t>{0xF8}));
}

// A port that goes: what it sent before going reaches the engine ahead of the gone event; plugged back, nothing from
// the old connection is left in the slot.
TEST(UsbMidiOut, ThePortsLastBytesComeBeforeItsGoneAndNoneSurviveAReplug) {
	Plugs plugs;
	plugs.there = {midihub('B')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	Wire& first = plugs.wire("Midihub MH-24V00BD B");
	first.incoming = {0x90, 0x3C, 0x64};
	first.gone = true;
	plugs.there = {};
	out.pump(0.001);
	CHECK((input(out, 0) == std::vector<uint8_t>{0x90, 0x3C, 0x64})); // read before the port was closed
	auto const gone = events(out);
	CHECK(gone[0].kind == Event::Kind::gone);

	plugs.there = {midihub('B')};
	out.pump(1.001);
	events(out);
	plugs.wire("Midihub MH-24V00BD B").incoming = {0x80, 0x3E, 0x40};
	out.pump(1.002);
	CHECK((input(out, 0) == std::vector<uint8_t>{0x80, 0x3E, 0x40}));
}

// The engine's side not keeping up: the writer stops reading the port once the slot's ring is full, so the rest waits
// in the port (ALSA's buffer), and nothing is lost or reordered.
TEST(UsbMidiOut, AFullInputRingLeavesTheRestInThePort) {
	Plugs plugs;
	plugs.there = {midihub('A')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	Wire& wire = plugs.wire("Midihub MH-24V00BD A");
	std::vector<uint8_t> sent;
	for (size_t i = 0; i < usb_midi::kRingBytes * 2; i++) {
		sent.push_back(uint8_t(i & 0x7F));
	}
	wire.incoming.assign(sent.begin(), sent.end());
	out.pump(0.001);
	CHECK(!wire.incoming.empty());
	std::vector<uint8_t> got = input(out, 0);
	while (!wire.incoming.empty()) {
		out.pump(0.002);
		auto more = input(out, 0);
		got.insert(got.end(), more.begin(), more.end());
	}
	CHECK(got == sent);
}

// A device that only sends and one that only receives can have one name, and the engine knows a port by its name. The
// one that can be played to is used, as before inputs alone were listed, wherever it is in the list.
TEST(UsbMidiOut, OfTwoPortsOfOneNameTheOneWithAnOutputIsUsed) {
	Plugs plugs;
	PortInfo const in{.address = "hw:1,0,0", .name = "Box MIDI 1", .usbId = "1234:0001", .hasOutput = false};
	PortInfo const both{.address = "hw:1,1,0", .name = "Box MIDI 1", .usbId = "1234:0001"};
	plugs.there = {in, both};
	std::vector<std::string> opened;
	auto options = plugs.options();
	options.open = [&, open = options.open](PortInfo const& port) {
		opened.push_back(port.address);
		return open(port);
	};
	Out out(options);
	out.pump(0.0);
	CHECK_EQUAL(1u, opened.size());
	STRCMP_EQUAL("hw:1,1,0", opened[0].c_str());
}

// With several ports in, one call asks them all whether anything came: an idle port isn't read, and one with bytes is
// read in the same pass. A port with no file to ask is read each pass, and so is one that hung up, to find that out.
TEST(UsbMidiOut, OnlyPortsWithSomethingToReadAreRead) {
	Plugs plugs;
	plugs.there = {midihub('A'), midihub('B'), midihub('C')};
	Out out(plugs.options());
	out.pump(0.0);
	events(out);
	Wire& a = plugs.wire("Midihub MH-24V00BD A");
	Wire& b = plugs.wire("Midihub MH-24V00BD B");
	Wire& c = plugs.wire("Midihub MH-24V00BD C"); // no file
	int pipeA[2];
	int pipeB[2];
	CHECK_EQUAL(0, pipe(pipeA));
	CHECK_EQUAL(0, pipe(pipeB));
	a.file = pipeA[0];
	b.file = pipeB[0];
	a.reads = b.reads = c.reads = 0;
	for (int pass = 1; pass <= 10; pass++) {
		out.pump(0.0005 * pass);
	}
	CHECK_EQUAL(0, a.reads);
	CHECK_EQUAL(0, b.reads);
	CHECK(c.reads >= 10);

	b.incoming = {0x90, 60, 100};
	CHECK_EQUAL(1, write(pipeB[1], "x", 1)); // its file says so
	out.pump(0.006);
	std::array<uint8_t, 8> got{};
	CHECK_EQUAL(3u, out.takeInput(1, got));
	CHECK_EQUAL(0, a.reads);

	close(pipeA[1]); // hung up
	out.pump(0.007);
	CHECK(a.reads > 0);
	for (int const file : {pipeA[0], pipeB[0], pipeB[1]}) {
		close(file);
	}
}
