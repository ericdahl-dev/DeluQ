// USB MIDI in in the running firmware (Dex v6gzc943): a keyboard on a Midihub port, as a fake rawmidi port the test
// plays into, reaches the engine the way a Deluge's USB host port delivers incoming MIDI. The MIDI writer
// (usb_midi_out.h, pumped by the test, not its thread) reads the port into the slot's input ring; the link
// (usb_midi_link.h) takes the writer's events and turns each port's bytes into USB-MIDI packets (usb_midi_in.h); the
// host's USB stack stand-in, usb_cstd_usb_task() (host_usb_midi.h), hands them to the engine as the port's received
// data; and the engine's own MidiEngine::checkIncomingUsbMidi() reads them and calls midiMessageReceived() with the
// port's hosted cable. Everything after that (MIDI Follow, recording, learned knobs, clock in) is the firmware's.
// The song is the instrument tests' (a synth, a kit, an audio output); with no sound card the audio clock stands
// still, so the tests move it.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "host_usb_midi.h"
#include "instruments.h"
#include "io/midi/cable_types/usb_hosted.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/midi_instrument.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/voice/voice.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "usb_midi_link.h"
#include "usb_midi_out.h"
extern "C" {
#include "drivers/ssi/ssi.h" // C, as the firmware includes it
}
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace AudioEngine {
extern volatile int voices_started_this_render;
} // namespace AudioEngine

namespace {
using usb_midi::PortInfo;
using Bytes = std::vector<uint8_t>;

/// A port's far end: what the keyboard has sent, not read yet, and whether it is unplugged.
struct Wire {
	std::deque<uint8_t> incoming;
	Bytes sent; ///< What the port was given
	bool gone = false;
	bool closed = false; ///< The writer let the port go
};
class FakePort : public surface::MidiPort {
public:
	explicit FakePort(std::shared_ptr<Wire> wire) : wire_(std::move(wire)) {}
	~FakePort() override { wire_->closed = true; }
	size_t read(std::span<uint8_t> into) override {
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
		wire_->sent.insert(wire_->sent.end(), bytes.begin(), bytes.end());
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
std::string nameOf(char letter) {
	return std::string("Midihub MH-24V00BD ") + letter;
}

MIDICableUSBHosted* hostedByName(std::string const& name) {
	for (int i = 0; i < MIDIDeviceManager::hostedMIDIDevices.getNumElements(); i++) {
		auto* device = static_cast<MIDICableUSBHosted*>(MIDIDeviceManager::hostedMIDIDevices.getElement(i));
		if (name == device->name.get()) {
			return device;
		}
	}
	return nullptr;
}

/// Whether the synth holds a note: a voice not told its note off yet (its key down), or one whose note off waits for
/// the pedal. A voice let go rings out its release, which the tests never render: it is still there, but not held.
bool holdsANote(SoundInstrument const& synth) {
	return std::ranges::any_of(synth.voices(), [](auto const& voice) {
		// A note off marks every source's guide (Voice::noteOff()); a note on unmarks those it plays.
		bool const noteOff = std::ranges::all_of(voice->guides, [](auto const& guide) { return guide.noteOffReceived; });
		return !noteOff || voice->sustainDeferredNoteOff;
	});
}

constexpr uint32_t kSamplesPerTick = 2205; ///< The instruments' tempo (Instruments)

/// The instrument tests' song, the booted one set aside, the synth's clip selected; Midihub ports A and B plugged in,
/// the USB MIDI link installed on a writer the test pumps. The engine's MIDI in settings put back after.
struct KeyboardWorld {
	Song* const booted;
	std::unique_ptr<Instruments> world;
	std::vector<PortInfo> there{midihub('A'), midihub('B')};
	std::vector<std::pair<std::string, std::shared_ptr<Wire>>> opened;
	std::unique_ptr<usb_midi::Out> out;
	double now = 0;
	LearnedMIDI const followWas = midiEngine.midiFollowChannelType[kFollowA];
	bool const differentiatingWas = MIDIDeviceManager::differentiatingInputsByDevice;
	bool const clockInWas = playbackHandler.midiInClockEnabled;
	bool const clockOutWas = playbackHandler.midiOutClockEnabled;
	uint32_t const ringWas = AudioEngine::i2sTXBufferPos;

	KeyboardWorld() : booted((bootOnce(), currentSong)) {
		AudioEngine::audioRoutineLocked = true;
		// The codec's ring filled up to where it plays, as the routine leaves it: between renders the firmware lets a
		// voice start only if the ring has room for it, and with the routine locked nothing would fill what an earlier
		// test left.
		AudioEngine::i2sTXBufferPos = (uint32_t)(uintptr_t)getTxBufferCurrentPlace();
		world = std::make_unique<Instruments>();
		world->song->setCurrentClip(world->synth_clip);
		playbackHandler.midiOutClockEnabled = false;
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
		deliver(); // the ports found, and attached
	}
	~KeyboardWorld() {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		usb_midi_link::uninstall();
		AudioEngine::killAllVoices();
		world->song->setCurrentClip(nullptr);
		world.reset();
		currentSong = booted;
		AudioEngine::audioRoutineLocked = false;
		midiEngine.midiFollowChannelType[kFollowA] = followWas;
		MIDIDeviceManager::differentiatingInputsByDevice = differentiatingWas;
		playbackHandler.midiInClockEnabled = clockInWas;
		playbackHandler.midiOutClockEnabled = clockOutWas;
		AudioEngine::i2sTXBufferPos = ringWas;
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
	/// The keyboard on this port plays these bytes.
	void play(char port, Bytes const& bytes) {
		auto& w = wire(nameOf(port));
		w.incoming.insert(w.incoming.end(), bytes.begin(), bytes.end());
	}
	/// The writer's pass, then the firmware's: the link's task and the MIDI routine's USB check, a few times (the first
	/// check arms each port's receive, the next fill and read it, 16 packets or one clock a time).
	void deliver(int rounds = 8) {
		AudioEngine::voices_started_this_render = 0; // as each render does: it limits how many voices may start
		now += 0.001;
		out->pump(now);
		for (int i = 0; i < rounds; i++) {
			usb_midi_link::service();
			midiEngine.checkIncomingUsbMidi();
		}
		usb_midi_link::service();
	}
	/// The engine stops, as Instance::stop() stops it: the keys let go, then what the engine queued sent.
	void stop() {
		usb_midi_link::letGo();
		{
			CriticalSectionGuard guard;
			midiEngine.flushAllQueuedMIDI(guard);
		}
		usb_midi_link::service();
		now += 0.001;
		out->pump(now);
	}
	/// A second on: the writer looks for ports again, and the firmware takes what it found or lost.
	void look() {
		now += 1.0;
		deliver();
	}
	/// MIDI Follow's channel A on channel 1 of any device: notes go to the selected clip's instrument.
	void followAnyDeviceOnChannel1() {
		midiEngine.midiFollowChannelType[kFollowA].cable = nullptr;
		midiEngine.midiFollowChannelType[kFollowA].channelOrZone = 0;
	}
	/// The synth's clip playing alone on the internal clock and recording, as play and record pressed do.
	void record() {
		for (int32_t i = 0; i < world->song->sessionClips.getNumElements(); ++i) {
			Clip* clip = world->song->sessionClips.getClipAtIndex(i);
			clip->activeIfNoSolo = clip == world->synth_clip;
		}
		playbackHandler.setupPlaybackUsingInternalClock();
		playbackHandler.recording = RecordingMode::NORMAL;
	}
	/// Plays on for some ticks, each actioned as it falls due (note_recording_tests.cpp's Recording::play()).
	static void playTicks(int32_t ticks) {
		uint32_t const end = AudioEngine::audioSampleTimer + (static_cast<uint32_t>(ticks) * kSamplesPerTick);
		while (true) {
			auto next = static_cast<uint32_t>(playbackHandler.timeNextTimerTickBig >> 32);
			bool swung = false;
			if (playbackHandler.swungTickScheduled
			    && static_cast<int32_t>(playbackHandler.scheduledSwungTickTime - next) < 0) {
				next = playbackHandler.scheduledSwungTickTime;
				swung = true;
			}
			if (static_cast<int32_t>(next - AudioEngine::audioSampleTimer) <= 0) {
				if (swung) {
					playbackHandler.actionSwungTick();
					playbackHandler.scheduleSwungTick();
				}
				else {
					playbackHandler.actionTimerTick();
				}
				continue;
			}
			if (static_cast<int32_t>(end - AudioEngine::audioSampleTimer) <= 0) {
				break;
			}
			AudioEngine::audioSampleTimer += std::min(next, end) - AudioEngine::audioSampleTimer;
		}
	}
	/// The synth clip's row for this note, if it has one.
	NoteRow* rowFor(int32_t note) {
		for (int32_t i = 0; i < world->synth_clip->noteRows.getNumElements(); i++) {
			NoteRow* row = world->synth_clip->noteRows.getElement(i);
			if (row->y == note) {
				return row;
			}
		}
		return nullptr;
	}
};
} // namespace

TEST_GROUP(UsbMidiInInTheFirmware){};

// A key on channel 1 plays the selected clip's synth (MIDI Follow A), and its release lets it go.
TEST(UsbMidiInInTheFirmware, AKeyPlaysTheSelectedClipsSynthAndItsReleaseLetsItGo) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	CHECK_FALSE(holdsANote(*w.world->synth));
	w.play('A', {0x90, 0x3C, 0x64});
	w.deliver();
	CHECK_TRUE(holdsANote(*w.world->synth));
	w.play('A', {0x80, 0x3C, 0x40});
	w.deliver();
	CHECK_FALSE(holdsANote(*w.world->synth));
}

// A key plays however much of the codec's ring an earlier test left unfilled: between renders, the firmware's voice
// start budget counts the room in the ring, and with this world's audio routine locked nothing fills it.
TEST(UsbMidiInInTheFirmware, AKeyPlaysWhateverRoomTheRingWasLeftWith) {
	uint32_t const wasAt = AudioEngine::i2sTXBufferPos;
	auto const start = (uint32_t)(uintptr_t)getTxBufferStart();
	auto const bytes = (uint32_t)((uintptr_t)getTxBufferEnd() - (uintptr_t)getTxBufferStart());
	auto const place = (uint32_t)(uintptr_t)getTxBufferCurrentPlace();
	constexpr uint32_t kFrameBytes = NUM_MONO_OUTPUT_CHANNELS * sizeof(int32_t);
	AudioEngine::i2sTXBufferPos = start + (place - start + bytes - 96 * kFrameBytes) % bytes; // 96 frames unfilled
	{
		KeyboardWorld w;
		w.followAnyDeviceOnChannel1();
		w.play('A', {0x90, 0x3C, 0x64});
		w.deliver();
		CHECK_TRUE(holdsANote(*w.world->synth));
		w.play('A', {0x80, 0x3C, 0x40});
		w.deliver();
	}
	AudioEngine::i2sTXBufferPos = wasAt;
}

// Running status and a note on at velocity 0, as many keyboards send a release, let the note go too.
TEST(UsbMidiInInTheFirmware, ANoteOnAtVelocityZeroLetsTheNoteGo) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.play('B', {0x90, 0x3C, 0x64});
	w.deliver();
	CHECK_TRUE(holdsANote(*w.world->synth));
	w.play('B', {0x3C, 0x00});
	w.deliver();
	CHECK_FALSE(holdsANote(*w.world->synth));
}

// A key on another channel than Follow's plays nothing.
TEST(UsbMidiInInTheFirmware, AKeyOnAnotherChannelPlaysNothing) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.play('A', {0x93, 0x3C, 0x64});
	w.deliver();
	CHECK_FALSE(holdsANote(*w.world->synth));
}

// Played while the song records, a key goes into the selected clip as a note, as long as it was held.
TEST(UsbMidiInInTheFirmware, AKeyPlayedWhileRecordingGoesIntoTheClip) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	CHECK(w.rowFor(61) == nullptr);
	w.record();
	KeyboardWorld::playTicks(4);
	w.play('A', {0x90, 61, 0x64});
	w.deliver();
	KeyboardWorld::playTicks(12);
	w.play('A', {0x80, 61, 0x40});
	w.deliver();
	KeyboardWorld::playTicks(4);
	NoteRow* row = w.rowFor(61);
	CHECK(row != nullptr);
	CHECK_EQUAL(1, row->notes.getNumElements());
	CHECK(row->notes.getElement(0)->length > 0);
}

// A knob learned from port A (as the learn UI learns it, learnKnob()) is turned by port A's CC. With MIDI input device
// differentiation on, the same CC from port B leaves it alone.
TEST(UsbMidiInInTheFirmware, ACcLearnedFromOnePortTurnsItsKnobAndTheOtherPortsDoesNot) {
	KeyboardWorld w;
	MIDIDeviceManager::differentiatingInputsByDevice = true;
	MIDICableUSBHosted* const a = hostedByName(nameOf('A'));
	CHECK(a != nullptr);
	ParamDescriptor descriptor;
	descriptor.setToHaveParamOnly(params::LOCAL_PAN);
	CHECK(w.world->synth->learnKnob(a, descriptor, 74, 0, 0, w.world->song));
	w.world->synth->midi_knobs.back().relative = false;
	int32_t const before = w.world->ofSynth(params::LOCAL_PAN);
	w.play('B', {0xB0, 74, 0x7F});
	w.deliver();
	CHECK_EQUAL(before, w.world->ofSynth(params::LOCAL_PAN));
	w.play('A', {0xB0, 74, 0x7F});
	w.deliver();
	CHECK(w.world->ofSynth(params::LOCAL_PAN) != before);
}

// Clock in: with MIDI clock in on, Start from a port starts the song on the external clock, each clock is an input
// tick, and Stop ends it.
TEST(UsbMidiInInTheFirmware, StartClocksAndStopFromAPortRunTheSongOnTheExternalClock) {
	KeyboardWorld w;
	playbackHandler.midiInClockEnabled = true;
	w.play('A', {0xFA});
	w.deliver();
	CHECK_TRUE(playbackHandler.isExternalClockActive());
	// Six clocks at 120 BPM, 24 to the quarter note: 44100 * 60 / 120 / 24 samples apart. The engine reads each one's
	// time as when it reads it (no timestamp on the host), so the audio clock moves on between them.
	int64_t const ticksBefore = playbackHandler.lastInputTickReceived;
	for (int i = 0; i < 6; i++) {
		AudioEngine::audioSampleTimer += 919;
		w.play('A', {0xF8});
		w.deliver();
	}
	CHECK_EQUAL(ticksBefore + 6, playbackHandler.lastInputTickReceived);
	w.play('A', {0xFC});
	w.deliver();
	CHECK_FALSE(playbackHandler.isEitherClockActive());
}

// Playing to its own clock, a Start from outside is taken for the echo of its own for 50 ms after it sent one; any later one
// is somebody else's, and followed. However much later: the engine counts samples in 32 bits, and half of those, 13.5 hours
// (counted from its start, if it never sent a Start), once read as "just now" (engine patch 0071).
TEST(UsbMidiInInTheFirmware, AStartFromOutsideIsFollowedHoweverLongAgoItsOwnWas) {
	KeyboardWorld w;
	constexpr uint32_t kSecond = 44100;
	playbackHandler.midiInClockEnabled = true;
	for (uint32_t const ago : {kSecond, 13 * 3600 * kSecond, 14 * 3600 * kSecond, 27 * 3600 * kSecond}) {
		playbackHandler.setupPlaybackUsingInternalClock(0, false);
		playbackHandler.timeLastMIDIStartOrContinueMessageSent = AudioEngine::audioSampleTimer - ago;
		playbackHandler.startMessageReceived();
		CHECK_TEXT(playbackHandler.isExternalClockActive(), std::to_string(ago / kSecond).c_str());
		playbackHandler.endPlayback();
	}
	playbackHandler.setupPlaybackUsingInternalClock(0, false);
	playbackHandler.timeLastMIDIStartOrContinueMessageSent = AudioEngine::audioSampleTimer - kSecond / 50; // 20 ms: its own
	playbackHandler.startMessageReceived();
	CHECK(playbackHandler.isInternalClockActive());
	playbackHandler.endPlayback();
}

// Unplugged with a key down: the engine gets the key's release before the port is detached, so nothing is left
// held; plugged back, the port is attached again and plays.
TEST(UsbMidiInInTheFirmware, UnpluggedWithAKeyDownLeavesNothingHeld) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.play('A', {0x90, 0x3C, 0x64});
	w.deliver();
	CHECK_TRUE(holdsANote(*w.world->synth));
	MIDICableUSBHosted* const a = hostedByName(nameOf('A'));
	w.wire(nameOf('A')).gone = true;
	w.there = {midihub('B')};
	w.deliver();
	CHECK_FALSE(holdsANote(*w.world->synth));
	CHECK_EQUAL(0, a->connectionFlags); // detached
	w.there = {midihub('A'), midihub('B')};
	w.look();
	CHECK(a->connectionFlags != 0);
	w.play('A', {0x90, 0x3E, 0x64});
	w.deliver();
	CHECK_TRUE(holdsANote(*w.world->synth));
}

// Unplugged and plugged back between two looks, at another address (the card renumbered), with a key held: within the
// one look the old port goes and the new one is found. The engine gets the key's release (and the last bytes the old
// port sent) before the old connection is detached, and the new one is attached after: nothing stays held, and nothing
// from the old connection reaches the new one.
TEST(UsbMidiInInTheFirmware, ReplugAtANewAddressWithAKeyHeldReleasesThenAttachesAfresh) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.play('A', {0x90, 0x3C, 0x64});
	w.deliver();
	CHECK_TRUE(holdsANote(*w.world->synth));
	Wire& old = w.wire(nameOf('A'));
	old.incoming = {0x90, 0x40, 0x64}; // sent just before the cable came out: read, then released with the rest
	PortInfo moved = midihub('A');
	moved.address = "hw:2,0,0";
	w.there = {moved, midihub('B')};
	w.look();
	CHECK_TRUE(old.closed);
	CHECK(&w.wire(nameOf('A')) != &old); // opened again, at the new address
	CHECK_FALSE(holdsANote(*w.world->synth));
	MIDICableUSBHosted* const a = hostedByName(nameOf('A'));
	CHECK(a != nullptr && a->connectionFlags != 0); // attached again, after the detach
	w.play('A', {0x90, 0x3E, 0x64});
	w.deliver();
	CHECK_TRUE(holdsANote(*w.world->synth));
}

// Unplugged with the sustain pedal down: the engine gets the pedal up before the port is detached, so the synth isn't
// left sustaining every note played after.
TEST(UsbMidiInInTheFirmware, UnpluggedWithThePedalDownLetsThePedalUp) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.play('A', {0xB0, 0x40, 0x7F});
	w.deliver();
	CHECK_TRUE(w.world->synth->sustainPedalDown);
	w.wire(nameOf('A')).gone = true;
	w.there = {midihub('B')};
	w.deliver();
	CHECK_FALSE(w.world->synth->sustainPedalDown);
}

// A gone port whose releases the engine never reads (its MIDI routine not running) is detached anyway, a second or so
// on, so ports found after it aren't held up for good.
TEST(UsbMidiInInTheFirmware, AGonePortIsDetachedInTimeEvenIfTheEngineNeverReads) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.play('A', {0x90, 0x3C, 0x64});
	w.deliver();
	MIDICableUSBHosted* const a = hostedByName(nameOf('A'));
	w.wire(nameOf('A')).gone = true;
	w.there = {midihub('B')};
	w.now += 0.001;
	w.out->pump(w.now);
	usb_midi_link::service();
	CHECK(a->connectionFlags != 0); // its release waits for the engine
	for (int i = 0; i < usb_midi_link::kDetachWaitPasses; i++) {
		usb_midi_link::service();
	}
	CHECK_EQUAL(0, a->connectionFlags);
}

// Unplugged while recording with a key down: the recorded note gets its end where the port went.
TEST(UsbMidiInInTheFirmware, UnpluggedWhileRecordingEndsTheRecordedNote) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.record();
	KeyboardWorld::playTicks(4);
	w.play('A', {0x90, 62, 0x64});
	w.deliver();
	KeyboardWorld::playTicks(8);
	w.wire(nameOf('A')).gone = true;
	w.there = {midihub('B')};
	w.deliver();
	KeyboardWorld::playTicks(30);
	NoteRow* row = w.rowFor(62);
	CHECK(row != nullptr);
	CHECK_EQUAL(1, row->notes.getNumElements());
	// Held 8 ticks, then the port went: the note ends there (give or take the recording's quantizing), not at the
	// clip's end or wherever the song stopped.
	int32_t const length = row->notes.getElement(0)->length;
	LONGS_EQUAL(8, length);
}

// The engine stops with a key and the pedal down, the keyboard playing a MIDI track: the synth on the other port gets the
// key's own note off and the pedal up, as it would if the player let go. (All notes off alone, which follows at the stop, is
// ignored by some synths.)
TEST(UsbMidiInInTheFirmware, StoppedWithAKeyAndThePedalDownTheSynthGetsTheirRelease) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	InstrumentClip* const clip = w.world->addMidiClip();
	static_cast<MIDIInstrument*>(clip->output)->setChannel(4);
	w.world->song->setCurrentClip(clip);
	w.play('A', {0xB0, 0x40, 0x7F, 0x90, 0x3C, 0x64});
	w.deliver();
	Bytes& sent = w.wire(nameOf('B')).sent;
	auto const got = [&](Bytes const& bytes) { return !std::ranges::search(sent, bytes).empty(); };
	sent.clear();
	w.stop();
	CHECK(got({0x84, 0x3C}));
	CHECK(got({0xB4, 0x40, 0x00}));
}

// A Start that comes as the engine stops isn't followed: nothing plays again after the stop.
TEST(UsbMidiInInTheFirmware, AStartThatWaitsAtTheStopPlaysNothing) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	playbackHandler.midiInClockEnabled = true;
	w.play('A', {0x90, 0x3C, 0x64});
	w.deliver();
	w.play('A', {0xFA, 0xF8});
	w.now += 0.001;
	w.out->pump(w.now);
	w.stop();
	CHECK_FALSE(holdsANote(*w.world->synth));
	CHECK_FALSE(playbackHandler.isEitherClockActive());
}

// The Push 2's ports are the surface's: listed with the Midihub's, they get no hosted device, nothing is read from
// them, and nothing they could send reaches the engine as MIDI in.
TEST(UsbMidiInInTheFirmware, ThePush2sPortsAreNeverMidiIn) {
	KeyboardWorld w;
	w.followAnyDeviceOnChannel1();
	w.there.push_back({.address = "hw:0,0,0", .name = "Ableton Push 2 Live Port", .usbId = "2982:1967"});
	w.there.push_back({.address = "hw:0,0,1", .name = "Ableton Push 2 User Port", .usbId = "2982:1967", .subdevice = 1});
	w.look();
	for (auto const& [name, wire] : w.opened) {
		CHECK(name.find("Push 2") == std::string::npos);
	}
	CHECK(hostedByName("Ableton Push 2 Live Port") == nullptr);
	CHECK(hostedByName("Ableton Push 2 User Port") == nullptr);
	CHECK_FALSE(holdsANote(*w.world->synth));
}

