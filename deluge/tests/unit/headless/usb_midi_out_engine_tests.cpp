// USB MIDI out in the running firmware (Dex exz8vwb8): the board's USB MIDI ports as the engine's hosted USB devices,
// each its own, by name; a MIDI track's notes and the MIDI clock reaching them through the USB host port's send
// (host_usb_midi.h), the rings and the MIDI writer (usb_midi_out.h), and the link between them on the firmware thread
// (usb_midi_link.h). The ports are fake rawmidi ports, and the writer is pumped by the test, not by its thread.
// With no sound card the audio clock (AudioEngine::audioSampleTimer) stands still, so the tests move it, as the note
// repeat tests do, and arm and dispatch the MIDI/gate output timer as the audio routine and the main loop do.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_song.h"
#include "host_main.h"
#include "host_time.h"
#include "host_usb_midi.h"
#include "instruments.h"
#include "io/midi/cable_types/usb_hosted.h"
#include "io/midi/midi_device_manager.h"
#include "processing/engines/audio_engine.h"
#include "usb_midi_link.h"
#include "usb_midi_out.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace AudioEngine {
void tickSongFinalizeWindows(size_t& numSamples);
void scheduleMidiGateOutISR(size_t numSamples);
extern volatile int voices_started_this_render;
} // namespace AudioEngine

namespace {
using usb_midi::PortInfo;

struct Wire {
	std::vector<uint8_t> bytes;
	bool gone = false;
};
class FakePort : public surface::MidiPort {
public:
	explicit FakePort(std::shared_ptr<Wire> wire) : wire_(std::move(wire)) {}
	size_t read(std::span<uint8_t> /*into*/) override { return 0; }
	size_t write(std::span<uint8_t const> bytes) override {
		if (wire_->gone) {
			return 0;
		}
		wire_->bytes.insert(wire_->bytes.end(), bytes.begin(), bytes.end());
		return bytes.size();
	}
	bool outputEmpty() override { return true; }
	bool gone() override { return wire_->gone; }

private:
	std::shared_ptr<Wire> wire_;
};

PortInfo midihub(char letter) {
	int const sub = letter - 'A';
	return {.address = "hw:1,0," + std::to_string(sub), .name = std::string("Midihub MH-24V00BD ") + letter,
	        .usbId = "16d0:0c9c", .subdevice = sub};
}

/// CC123 on each of the 16 channels: what a port gets first when it is found.
std::vector<uint8_t> allNotesOffEverywhere() {
	std::vector<uint8_t> bytes;
	for (uint8_t channel = 0; channel < 16; channel++) {
		bytes.insert(bytes.end(), {uint8_t(0xB0 | channel), 123, 0});
	}
	return bytes;
}

constexpr int kQuarter = 44100 * 60 / 100; ///< Samples in a quarter note of the card's song, at 100 BPM
constexpr int kStep = 32;                  ///< Samples the tests move the song at once

/// The instrument tests' song (a synth, a kit, an audio output), for a MIDI clip, the booted song set aside; or
/// (withSong false) the card's song, which playback and the main loop play. The USB MIDI link installed on a writer
/// the test pumps.
struct UsbMidiWorld {
	Song* const booted;
	std::vector<PortInfo> there;
	std::vector<std::pair<std::string, std::shared_ptr<Wire>>> opened;
	std::unique_ptr<usb_midi::Out> out;
	std::unique_ptr<Instruments> world;
	double now = 0;

	/// withSong false: the booted song stays, for the main loop to run.
	explicit UsbMidiWorld(bool withSong = true) : booted((bootOnce(), currentSong)) {
		if (withSong) {
			AudioEngine::audioRoutineLocked = true;
			world = std::make_unique<Instruments>();
		}
		else {
			loadHeadlessSong();
		}
		out = std::make_unique<usb_midi::Out>(usb_midi::Out::Options{
		    .list = [this] { return there; },
		    .open =
		        [this](PortInfo const& port) -> std::unique_ptr<surface::MidiPort> {
			        auto wire = std::make_shared<Wire>();
			        opened.emplace_back(port.name, wire);
			        return std::make_unique<FakePort>(wire);
		        },
		    .log = [](std::string const&) {},
		    .lookEverySeconds = 1.0});
		usb_midi_link::install(*out);
	}
	~UsbMidiWorld() {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		deliver();
		usb_midi_link::uninstall();
		if (world) {
			world.reset();
			currentSong = booted;
			AudioEngine::audioRoutineLocked = false;
		}
	}
	Wire& wire(std::string const& name) {
		for (auto it = opened.rbegin(); it != opened.rend(); ++it) {
			if (it->first == name) {
				return *it->second;
			}
		}
		FAIL("no port of that name was opened");
		return *opened.front().second;
	}
	/// The writer looks (a second on from the last look), and the engine takes what it found or lost.
	void look() {
		now += 1.0;
		out->pump(now);
		usb_midi_link::service();
	}
	/// What the engine has queued goes out, as the audio routine and the main loop send it: the MIDI/gate output timer
	/// armed and dispatched until it has nothing more due, the link's task, then the writer. Just after a render, MIDI is due
	/// a ring later, 3 ms, and at the most 10 (MIDIQueue::kMaxTicksAhead).
	void deliver() {
		AudioEngine::scheduleMidiGateOutISR(0);
		uint32_t due = 0;
		for (int i = 0; i < 20 || (i < 200 && midiEngine.nextMIDIDue(due)); i++) {
			std::this_thread::sleep_for(std::chrono::microseconds(100));
			host_time::dispatchInterrupts();
		}
		usb_midi_link::service();
		now += 0.001;
		out->pump(now);
	}
	/// Moves the song on, its ticks actioned as the audio routine does before each render, and what it sends delivered.
	void advance(int samples) {
		for (int done = 0; done < samples; done += kStep) {
			for (size_t left = kStep; left > 0;) {
				size_t window = left;
				AudioEngine::voices_started_this_render = 0;
				AudioEngine::tickSongFinalizeWindows(window);
				AudioEngine::audioSampleTimer += window;
				left -= window;
			}
			if (done % (kStep * 16) == 0) {
				deliver();
			}
		}
		deliver();
	}
	/// A MIDI track on this channel (0-15), its clip the song's.
	MIDIInstrument* midiTrack(uint8_t channel) {
		InstrumentClip* clip = world->addMidiClip();
		auto* midi = static_cast<MIDIInstrument*>(clip->output);
		midi->setChannel(channel);
		midiClip = clip;
		return midi;
	}
	/// The MIDI track plays (on) or ends (off) a note, as a pad or the sequencer does.
	void note(MIDIInstrument* midi, bool on, int32_t note, int32_t velocity) {
		alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
		std::array<int16_t, kNumExpressionDimensions> mpe{};
		auto* stack = setupModelStackWithSong(memory.data(), currentSong)
		                  ->addTimelineCounter(midiClip)
		                  ->addOtherTwoThingsButNoNoteRow(midi, &midiClip->paramManager);
		midi->sendNote(stack, on, note, mpe.data(), 0, velocity, 0, 0, 0);
	}
	InstrumentClip* midiClip = nullptr;
};

/// The bytes a port got after its first all notes off.
std::vector<uint8_t> sinceFound(Wire const& wire) {
	std::vector<uint8_t> const first = allNotesOffEverywhere();
	CHECK(wire.bytes.size() >= first.size());
	CHECK(std::equal(first.begin(), first.end(), wire.bytes.begin()));
	return {wire.bytes.begin() + long(first.size()), wire.bytes.end()};
}

MIDICableUSBHosted* hostedByName(char const* name) {
	for (int i = 0; i < MIDIDeviceManager::hostedMIDIDevices.getNumElements(); i++) {
		auto* device = static_cast<MIDICableUSBHosted*>(MIDIDeviceManager::hostedMIDIDevices.getElement(i));
		if (std::strcmp(device->name.get(), name) == 0) {
			return device;
		}
	}
	return nullptr;
}
} // namespace

TEST_GROUP(UsbMidiOutInTheFirmware){};

// Each of a Midihub's four ports is a hosted USB device of its own in the engine, named as the system names it, and
// a port unplugged and plugged back is the same device again (its settings are the engine's by name).
TEST(UsbMidiOutInTheFirmware, EachPortIsAHostedDeviceOfItsOwnByName) {
	UsbMidiWorld w;
	w.there = {midihub('A'), midihub('B'), midihub('C'), midihub('D')};
	w.look();
	MIDICableUSBHosted* const b = hostedByName("Midihub MH-24V00BD B");
	CHECK(b != nullptr);
	for (char const* name : {"Midihub MH-24V00BD A", "Midihub MH-24V00BD C", "Midihub MH-24V00BD D"}) {
		MIDICableUSBHosted* const other = hostedByName(name);
		CHECK(other != nullptr);
		CHECK(other != b);
		CHECK(other->connectionFlags != 0);
	}
	CHECK(b->connectionFlags != 0);

	w.wire("Midihub MH-24V00BD B").gone = true;
	w.there = {midihub('A'), midihub('C'), midihub('D')};
	w.look();
	CHECK_EQUAL(0, b->connectionFlags);
	w.there = {midihub('A'), midihub('B'), midihub('C'), midihub('D')};
	w.look();
	CHECK(hostedByName("Midihub MH-24V00BD B") == b);
	CHECK(b->connectionFlags != 0);
}

// Two ports on one card, on two rawmidi devices, each its device's subdevice 0 (as a card with two MIDI outputs lists
// them): still two hosted devices, by name, not one renamed.
TEST(UsbMidiOutInTheFirmware, PortsOnTwoDevicesOfOneCardAreTwoDevices) {
	UsbMidiWorld w;
	w.there = {{.address = "hw:3,0,0", .name = "Some Interface Out 1", .usbId = "1234:5678", .subdevice = 0},
	           {.address = "hw:3,1,0", .name = "Some Interface Out 2", .usbId = "1234:5678", .subdevice = 0}};
	w.look();
	MIDICableUSBHosted* const one = hostedByName("Some Interface Out 1");
	MIDICableUSBHosted* const two = hostedByName("Some Interface Out 2");
	CHECK(one != nullptr);
	CHECK(two != nullptr);
	CHECK(one != two);
	CHECK(one->connectionFlags != 0);
	CHECK(two->connectionFlags != 0);
}

// A MIDI track's note goes out on the track's channel, to every port (the Deluge sends a MIDI track to all of its
// MIDI outputs), and its note off after it.
TEST(UsbMidiOutInTheFirmware, AMidiTracksNoteReachesThePortsOnItsChannel) {
	UsbMidiWorld w;
	w.there = {midihub('A'), midihub('B')};
	w.look();
	MIDIInstrument* const midi = w.midiTrack(4);
	w.note(midi, true, 60, 100);
	w.deliver();
	w.note(midi, false, 60, 64);
	w.deliver();
	for (char const* name : {"Midihub MH-24V00BD A", "Midihub MH-24V00BD B"}) {
		CHECK(std::vector<uint8_t>({0x94, 60, 100, 0x84, 60, 64}) == sinceFound(w.wire(name)));
	}
}

// MIDI clock out is on (the Deluge's default): playback sends Start, then 24 clocks to the quarter note at the song's
// tempo, and Stop when it stops.
TEST(UsbMidiOutInTheFirmware, ClockGoesOutAt24ToTheQuarterNoteWithStartAndStop) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		UT_PRINT("skipped: it plays the card's song, and HEADLESS_CARD names no card");
		TEST_EXIT;
	}
	UsbMidiWorld w(false);
	CHECK_TRUE(playbackHandler.midiOutClockEnabled);
	w.there = {midihub('A')};
	w.look();
	playbackHandler.setupPlaybackUsingInternalClock();
	w.advance(4 * kQuarter - kQuarter / 48); // four quarter notes, less half a clock
	playbackHandler.endPlayback();
	w.deliver();
	std::vector<uint8_t> const got = sinceFound(w.wire("Midihub MH-24V00BD A"));
	int clocks = 0;
	int starts = 0;
	int stops = 0;
	for (uint8_t byte : got) {
		clocks += byte == 0xF8;
		starts += byte == 0xFA;
		stops += byte == 0xFC;
	}
	CHECK_EQUAL(1, starts);
	CHECK_EQUAL(96, clocks);
	CHECK_EQUAL(1, stops);
	CHECK_EQUAL(0xFA, got.front());
	CHECK_EQUAL(0xFC, got.back());
}

// The song stopped with a note still held: all notes off on that channel follows, so nothing sticks.
TEST(UsbMidiOutInTheFirmware, StoppingWithANoteHeldSendsAllNotesOffOnItsChannel) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		UT_PRINT("skipped: it plays the card's song, and HEADLESS_CARD names no card");
		TEST_EXIT;
	}
	UsbMidiWorld w(false);
	playbackHandler.midiOutClockEnabled = false;
	w.there = {midihub('A')};
	w.look();
	playbackHandler.setupPlaybackUsingInternalClock();
	w.advance(kStep);
	midiEngine.sendNote(MIDISource{}, true, 48, 90, 2, kMIDIOutputFilterNoMPE);
	w.advance(kStep);
	playbackHandler.endPlayback();
	w.deliver();
	playbackHandler.midiOutClockEnabled = true;
	std::vector<uint8_t> const got = sinceFound(w.wire("Midihub MH-24V00BD A"));
	CHECK(std::vector<uint8_t>({0x92, 48, 90, 0xB2, 123, 0}) == got);
}

// Unplugged with a note held, then plugged back: the note off sent while it was gone goes nowhere, and once back it
// gets all notes off on all 16 channels first, then only what the track sends after.
TEST(UsbMidiOutInTheFirmware, UnpluggedMidNoteThenPluggedBack) {
	UsbMidiWorld w;
	w.there = {midihub('A')};
	w.look();
	MIDIInstrument* const midi = w.midiTrack(0);
	w.note(midi, true, 60, 100);
	w.deliver();
	Wire& first = w.wire("Midihub MH-24V00BD A");
	CHECK(std::vector<uint8_t>({0x90, 60, 100}) == sinceFound(first));

	first.gone = true;
	w.there = {};
	w.look();
	w.note(midi, false, 60, 64);
	w.deliver();
	CHECK(std::vector<uint8_t>({0x90, 60, 100}) == sinceFound(first));

	w.there = {midihub('A')};
	w.look();
	w.note(midi, true, 62, 80);
	w.deliver();
	Wire& second = w.wire("Midihub MH-24V00BD A");
	CHECK(&first != &second);
	CHECK(std::vector<uint8_t>({0x90, 62, 80}) == sinceFound(second));
	w.note(midi, false, 62, 64);
}

// The main loop dispatches the MIDI/gate output timer: MIDI the engine queued goes out within the loop's run, with no
// one else calling the timer. On the booted song, which the main loop plays.
TEST(UsbMidiOutInTheFirmware, TheMainLoopSendsQueuedMidi) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		UT_PRINT("skipped: it plays the card's song, and HEADLESS_CARD names no card");
		TEST_EXIT;
	}
	UsbMidiWorld w(false);
	w.there = {midihub('A')};
	w.look();
	midiEngine.sendNote(MIDISource{}, true, 72, 99, 1, kMIDIOutputFilterNoMPE);
	AudioEngine::scheduleMidiGateOutISR(0);
	host_main::run(0.02);
	w.out->pump(w.now + 0.001);
	CHECK(std::vector<uint8_t>({0x91, 72, 99}) == sinceFound(w.wire("Midihub MH-24V00BD A")));
	midiEngine.sendNote(MIDISource{}, false, 72, 64, 1, kMIDIOutputFilterNoMPE);
	w.deliver();
}

// A USB-MIDI event packet carries as many MIDI bytes as its code index says (USB MIDI 1.0, table 4-1).
TEST(UsbMidiOutInTheFirmware, APacketCarriesTheBytesItsCodeIndexSays) {
	uint8_t out[3] = {};
	uint8_t const noteOn[] = {0x09, 0x90, 60, 100};
	CHECK_EQUAL(3, host_usb_midi::decodePacket(noteOn, out));
	CHECK_EQUAL(0x90, out[0]);
	uint8_t const programChange[] = {0x0C, 0xC3, 5, 0};
	CHECK_EQUAL(2, host_usb_midi::decodePacket(programChange, out));
	uint8_t const clock[] = {0x0F, 0xF8, 0, 0};
	CHECK_EQUAL(1, host_usb_midi::decodePacket(clock, out));
	CHECK_EQUAL(0xF8, out[0]);
	uint8_t const sysexEndsWithTwo[] = {0x06, 0x01, 0xF7, 0};
	CHECK_EQUAL(2, host_usb_midi::decodePacket(sysexEndsWithTwo, out));
	uint8_t const reserved[] = {0x01, 0x90, 60, 100};
	CHECK_EQUAL(0, host_usb_midi::decodePacket(reserved, out));
}
