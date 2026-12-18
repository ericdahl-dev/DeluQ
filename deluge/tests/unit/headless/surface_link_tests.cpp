// The surface adapter (surface::Link) between the Push 2 and the running firmware: its Push 2 side a recording of
// what the adapter sends, its other side the PIC's plug in the serial ports module.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_song.h"
#include "host_audio.h"
#include "host_main.h"
#include "drivers/pic/pic.h"
extern "C" {
#include "drivers/oled/oled.h"
#include "drivers/uart/uart.h"
}
#include "hid/button.h"
#include "hid/buttons.h"
#include "hid/encoders.h"
#include "hid/led/pad_leds.h"
#include "gui/views/instrument_clip_view.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/melodic_instrument.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/output.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "serial_ports.h"
#include "surface_link.h"
#include "surface_mapping.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <thread>
#include <vector>

// The buttons-and-pads task (deluge.cpp's registerTasks()).
void readButtonsAndPadsOnce();

namespace {
/// The Push 2 as the tests see it: what the adapter sent it.
struct RecordedPush : surface::Push2Io {
	std::vector<surface::MidiMessage> messages;
	std::vector<std::vector<uint8_t>> sysex;
	void send(surface::MidiMessage message) override { messages.push_back(message); }
	void sendSysex(std::span<uint8_t const> message) override { sysex.emplace_back(message.begin(), message.end()); }
};

/// The Push 2 as a timed run sees it: how many messages the adapter sent, none of them kept.
struct CountedPush : surface::Push2Io {
	size_t messages = 0;
	size_t sysex = 0;
	void send(surface::MidiMessage /*message*/) override { messages++; }
	void sendSysex(std::span<uint8_t const> /*message*/) override { sysex++; }
};

/// Calls its function when it goes out of scope, a failing check's exit included.
template <typename Function>
struct AtScopeExit {
	Function function;
	~AtScopeExit() { function(); }
};
template <typename Function>
AtScopeExit(Function) -> AtScopeExit<Function>;
} // namespace

TEST_GROUP(SurfaceLink){};

// Start-up's PIC handshake (host_main::boot(), as deluge_main() has it) with the surface link plugged in and pumping:
// the firmware asks for the PIC's version (245) and for the button states (22), the link drains both and passes them to
// the surface core, and the PIC chip's answer still waits for the firmware: 245, then version 1 with an OLED (1 | 128),
// then 253, which ends start-up's read. The link's core keeps its framing through those bytes: an LED the firmware
// lights next still lights the Push 2 button (shift's, as in AnLedTheFirmwareLightsLightsThePush2Button).
TEST(SurfaceLink, StartUpsPicHandshakeIsAnsweredWithTheLinkPluggedAndItsLedsStillReachThePush2) {
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	PIC::flush(); // What the firmware wrote before, passed on
	link.pump();
	push.messages.clear();

	// The PIC chip's answers this test leaves unread, if a check fails before its read, are read here, so the tests
	// after it start with none waiting.
	AtScopeExit const repliesRead{[] {
		char byte = 0;
		while (serial_ports::picRepliesWaiting() > 0) {
			uartGetChar(UART_ITEM_PIC, &byte);
		}
	}};
	PIC::requestFirmwareVersion();
	PIC::resendButtonStates();
	PIC::flush();
	link.pump();
	CHECK_EQUAL(0, uartGetTxBufferFullnessByItem(UART_ITEM_PIC)); // The link drained both requests
	CHECK_EQUAL(3u, serial_ports::picRepliesWaiting());
	bool readingVersion = false;
	int version = -1;
	PIC::read(0x8000, [&readingVersion, &version](auto response) {
		auto const value = static_cast<int>(response);
		if (readingVersion) {
			readingVersion = false;
			version = value;
			return 0;
		}
		if (response == PIC::Response::FIRMWARE_VERSION_NEXT) {
			readingVersion = true;
			return 0;
		}
		return response == PIC::Response::UNKNOWN_BREAK ? 1 : 0;
	});
	CHECK_EQUAL(1 | 128, version);
	CHECK_EQUAL(0u, serial_ports::picRepliesWaiting());

	PIC::setLEDOn(8);
	PIC::flush();
	link.pump();
	CHECK((push.messages == std::vector<surface::MidiMessage>{{0xB0, 49, 127}}));
}

// Push 2 doc, Buttons: shift is CC 49, 127 pressed and 0 released (surface_mapping.cpp); the firmware's
// buttons-and-pads task reads the PIC's bytes for it, one a run.
TEST(SurfaceLink, APush2ButtonPressReachesTheFirmwaresButtonsAndPadsTask) {
	using namespace deluge::hid::button;
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	link.fromPush({0xB0, 49, 127});
	link.pump();
	readButtonsAndPadsOnce();
	CHECK(Buttons::isButtonPressed(SHIFT));

	link.fromPush({0xB0, 49, 0});
	link.pump();
	readButtonsAndPadsOnce();
	readButtonsAndPadsOnce();
	CHECK_FALSE(Buttons::isButtonPressed(SHIFT));
}

// A Push 2 encoder turn played through the link reaches the firmware's encoders: Push 2 doc, MIDI Implementation
// Chart, CC 14 is the tempo encoder, one step a detent (surface_mapping.cpp), so two steps clockwise are two detents of
// the Deluge's tempo encoder once the firmware has polled its pins (hid/encoders.cpp poll_encoder_pins(), one pin
// change a poll, four a detent). What an earlier test left is taken first.
TEST(SurfaceLink, APush2EncoderTurnThroughTheLinkReachesTheFirmware) {
	namespace encoders = deluge::hid::encoders;
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	encoders::tempo.take();
	link.fromPush({0xB0, 14, 1});
	link.fromPush({0xB0, 14, 1});
	link.pump();
	for (int i = 0; i < 64; i++) {
		encoders::poll_encoder_pins();
	}
	LONGS_EQUAL(2, encoders::tempo.take());
}

// The firmware lights shift's LED: SET_LED_ON (188) + LED index 8 (pic.h; x 8 + 9 * y 0). Push 2 doc: shift (CC 49)
// has a white LED, 127 full brightness (as in SurfaceButtons).
TEST(SurfaceLink, AnLedTheFirmwareLightsLightsThePush2Button) {
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	PIC::flush(); // What the firmware wrote before, passed on
	link.pump();
	push.messages.clear();
	PIC::setLEDOn(8);
	PIC::flush();
	link.pump();
	CHECK((push.messages == std::vector<surface::MidiMessage>{{0xB0, 49, 127}}));
}

// A link that isn't pumped in time never holds the firmware up (PicLinkPeer.BytesWrittenOverBeforeTheyAreDrainedAreCountedLost):
// the bytes written over are lost, and the link counts them, so a run can say whether its pumping kept up. 1100 LED
// offs, a buffer less one byte drained, the rest lost.
TEST(SurfaceLink, PicBytesWrittenOverBeforeThePumpAreCountedLost) {
	bootOnce();
	CountedPush push;
	surface::Link link(push);
	PIC::flush();
	link.pump();
	CHECK_EQUAL(0, link.picBytesLost());
	for (int i = 0; i < 1100; i++) {
		PIC::setLEDOff(i % 36);
		if (i % 100 == 99) {
			PIC::flush();
		}
	}
	link.pump();
	CHECK_EQUAL(1100u - (PIC_TX_BUFFER_SIZE - 1), link.picBytesLost());
}

// The pump that takes an OLED frame the firmware queued says there's a new image, which the mirror then holds; the next
// says there's none. (What the Push 2's display gets for it: surface_runner_display_tests.cpp.)
TEST(SurfaceLink, APumpSaysWhetherTheFirmwareShowedANewOledImage) {
	bootOnce();
	RecordedPush push;
	surface::Link link(push);
	std::array<uint8_t, 768> image{};
	image[0] = 1;
	enqueueOLEDFrame(image.data());
	CHECK(link.pump());
	CHECK(link.mirror().oled == image);
	CHECK_FALSE(link.pump());
}

namespace {
/// The palette's sysex among those sent (Push 2 doc: Set 03, Get 04, Reapply 05), without the touch strip's
/// (configuration 17, LEDs 19; SurfaceTouchStrip in the surface tests).
std::vector<std::vector<uint8_t>> paletteOf(std::vector<std::vector<uint8_t>> const& sent) {
	std::vector<std::vector<uint8_t>> palette;
	for (auto const& m : sent) {
		if (m.size() > 6 && m[6] >= 0x03 && m[6] <= 0x05) {
			palette.push_back(m);
		}
	}
	return palette;
}
} // namespace

// When the Push 2 is opened the link starts it as the surface core does: it reads the first palette entry it will
// change (Push 2 doc, Get LED Color Palette Entry: F0 00 21 1D 01 01, 04, the index, F7; entry 1, surface_mapping.h).
TEST(SurfaceLink, StartingThePush2ReadsItsPalette) {
	RecordedPush push;
	surface::Link link(push);
	link.start();
	auto const palette = paletteOf(push.sysex);
	CHECK_EQUAL(1, palette.size());
	CHECK((palette[0] == std::vector<uint8_t>{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, 0x01, 0xF7}));
}

namespace {
/// The Push 2's reply to Get LED Color Palette Entry (Push 2 doc): 04, the index, then r g b w, each as its low 7 bits
/// and its high bit. All zero here.
std::vector<uint8_t> paletteReply(uint8_t entry) {
	return {0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x04, entry, 0, 0, 0, 0, 0, 0, 0, 0, 0xF7};
}
} // namespace

// The Push 2's sysex replies reach the core: once it has read entries 1 to 63 it sets them to the Deluge's colors and
// reapplies the palette (Push 2 doc, Set LED Color Palette Entry 03, Reapply Color Palette 05); stopping puts them
// back, 63 entries and a reapply.
TEST(SurfaceLink, ThePush2sPaletteRepliesReachTheCoreAndStopPutsThePaletteBack) {
	RecordedPush push;
	surface::Link link(push);
	link.start();
	for (uint8_t entry = 1; entry <= 63; entry++) {
		link.fromPushSysex(paletteReply(entry));
	}
	auto const started = paletteOf(push.sysex);
	CHECK_EQUAL(1 + 62 + 63 + 1, started.size()); // the first ask, the next 62, the 63 sets and a reapply
	CHECK_EQUAL(0x05, started.back()[6]);
	push.sysex.clear();
	link.stop();
	auto const stopped = paletteOf(push.sysex);
	CHECK_EQUAL(63 + 1, stopped.size());
	CHECK_EQUAL(0x03, stopped.front()[6]);
	CHECK_EQUAL(0x05, stopped.back()[6]);
}

// A Push 2 pad press played through the surface link sounds, with the firmware running as it does on the device: its
// scheduler on this thread (host_main::run(): the buttons-and-pads task and the audio routine among its tasks), the
// sound card (HEADLESS_AUDIO, e.g. hw:EVO4) playing what the audio routine renders, and the link pumped on a thread of
// its own, the surface thread, as the Push 2's I/O will pump it: never on the firmware's thread, where the audio
// routine runs, nor on the sound card's (host_audio's player). Needs the card's song (HEADLESS_CARD).
//
// The card's song opens in clip view on its first clip, a synth (beingEdited="1"), with the transport stopped. There a
// press on a main-grid pad of one of the clip's rows (InstrumentClipView::editPadAction()) adds a note on that square
// and, while held with playback stopped, auditions the row's note (reassessAuditionStatus(): getVelocityForAudition()
// counts held edit pads only when stopped); the release ends the audition and keeps the note. So with the transport
// stopped nothing sounds but the press: the card's output for SURFACE_BASELINE_SECONDS (default 2) before it peaks
// below -60 dBFS, for SURFACE_PRESS_SECONDS (default 2) from it, the pad held the first second, above -40 dBFS, and for
// SURFACE_RELEASED_SECONDS (default 1) after that below -60 dBFS again: once released the view holds no edit pad
// (numEditPadPresses) and the synth auditions nothing. The card never runs dry in any of them. The press is on column 2
// of the lowest row on screen holding the clip's notes; none of the song's notes reaches column 2 (each row's starts at
// 0, 96, 192 or 288 ticks and is 48 long, 24 ticks a column: columns 0-1, 4-5, 8-9, 12-13), so the press adds one note
// to that row, at column 2's position (48 ticks, as the view's own getPosFromSquare(2) gives), which shows the firmware
// took it as that pad. Push 2 doc, MIDI Mapping: pads are notes 36 (bottom left) to 99 (top right), rows of 8 upward,
// note on to press and note off to release; with the window on columns 0-7 (the core's start) pad note 36 + 8 y + x is
// main-grid pad (x, y).
TEST_GROUP(SurfaceLinkPadPress){};

TEST(SurfaceLinkPadPress, APush2PadPressOnASynthClipsRowSoundsWithNoUnderruns) {
	char const* device = std::getenv("HEADLESS_AUDIO");
	if (device == nullptr || std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	double const baselineSeconds = envSeconds("SURFACE_BASELINE_SECONDS", 2);
	double const pressSeconds = envSeconds("SURFACE_PRESS_SECONDS", 2);
	double const releasedSeconds = envSeconds("SURFACE_RELEASED_SECONDS", 1);
	double const holdSeconds = 1;
	CHECK(pressSeconds > holdSeconds);
	bootOnce();
	loadHeadlessSong();
	CHECK(getRootUI() == &instrumentClipView);
	InstrumentClip* clip = getCurrentInstrumentClip();
	CHECK(clip->output->type == OutputType::SYNTH);
	CHECK_FALSE(playbackHandler.isEitherClockActive());

	int row = -1;
	for (int y = 0; y < 8 && row < 0; y++) {
		NoteRow* noteRow = clip->getNoteRowOnScreen(y, currentSong);
		if (noteRow != nullptr && !noteRow->hasNoNotes()) {
			row = y;
		}
	}
	CHECK(row >= 0);
	NoteRow* pressedRow = clip->getNoteRowOnScreen(row, currentSong);
	auto* const synth = static_cast<MelodicInstrument*>(clip->output);
	int const notesBefore = pressedRow->notes.getNumElements();
	auto const hasNoteAt = [pressedRow](int32_t pos) {
		for (int i = 0; i < pressedRow->notes.getNumElements(); i++) {
			if (pressedRow->notes.getElement(i)->pos == pos) {
				return true;
			}
		}
		return false;
	};
	int32_t const column2 = 48; // 24 ticks a column at the song's zoom
	CHECK_EQUAL(column2, instrumentClipView.getPosFromSquare(2));
	CHECK_FALSE(hasNoteAt(column2));
	auto const padNote = uint8_t(36 + 8 * row + 2);

	enum class Ask { nothing, press, release, stop };
	std::atomic<Ask> ask{Ask::nothing};
	std::atomic<int> asksPumped{0}; // Each press or release the surface thread has pumped to the firmware
	std::atomic<std::thread::id> pumpedOn{};
	std::atomic<size_t> oledImages{0};
	CountedPush push; // The surface thread's only, until it's joined
	std::thread surfaceThread([&ask, &asksPumped, &pumpedOn, &oledImages, &push, padNote] {
		surface::Link link(push);
		timespec const oneMillisecond{.tv_sec = 0, .tv_nsec = 1000000};
		for (;;) {
			Ask const asked = ask.exchange(Ask::nothing);
			if (asked == Ask::stop) {
				return;
			}
			if (asked == Ask::press) {
				link.fromPush({0x90, padNote, 100});
			}
			if (asked == Ask::release) {
				link.fromPush({0x80, padNote, 0});
			}
			oledImages += link.pump() ? 1 : 0;
			pumpedOn = std::this_thread::get_id();
			if (asked != Ask::nothing) {
				asksPumped++;
			}
			nanosleep(&oneMillisecond, nullptr);
		}
	});
	// A failing check below leaves the test at once (CppUTest throws): these stop the surface thread, which holds the
	// PIC's plug and pumps into this frame, and the sound card, before the frame goes.
	auto const stopSurfaceThread = [&ask, &surfaceThread] {
		ask = Ask::stop;
		if (surfaceThread.joinable()) {
			surfaceThread.join();
		}
	};
	AtScopeExit const surfaceThreadStopped{stopSurfaceThread};
	AtScopeExit const soundCardStopped{[] { host_audio::stop(); }};
	// Asks the surface thread for a press or release and waits (up to a second) until it's pumped to the firmware, so
	// the scheduler's run after it times the pad's hold from when the firmware can read it.
	auto const askAndWait = [&ask, &asksPumped](Ask asked) {
		int const pumpedBefore = asksPumped;
		ask = asked;
		timespec const oneMillisecond{.tv_sec = 0, .tv_nsec = 1000000};
		for (int i = 0; i < 1000 && asksPumped == pumpedBefore; i++) {
			nanosleep(&oneMillisecond, nullptr);
		}
		CHECK_EQUAL(pumpedBefore + 1, asksPumped.load());
	};

	// Before the press: the transport stopped, nothing held.
	CHECK(host_audio::start(device));
	host_main::run(baselineSeconds);
	host_audio::stop();
	host_audio::Stats const before = host_audio::getStats();

	// The press, held a second, then released, while the scheduler runs.
	CHECK(host_audio::start(device));
	host_main::resetAudioRoutineTiming();
	uint32_t const samplesBefore = AudioEngine::audioSampleTimer;
	askAndWait(Ask::press);
	host_main::run(holdSeconds);
	int const editPadsWhileHeld = instrumentClipView.numEditPadPresses;
	bool const auditioningWhileHeld = synth->isAnyAuditioningHappening();
	askAndWait(Ask::release);
	host_main::run(pressSeconds - holdSeconds);
	int const editPadsAfterRelease = instrumentClipView.numEditPadPresses;
	bool const auditioningAfterRelease = synth->isAnyAuditioningHappening();
	auto const timing = host_main::audioRoutineTiming();
	uint32_t const rendered = AudioEngine::audioSampleTimer - samplesBefore;
	host_audio::stop();
	host_audio::Stats const after = host_audio::getStats();

	// After it: nothing held, so nothing sounds again.
	CHECK(host_audio::start(device));
	host_main::run(releasedSeconds);
	host_audio::stop();
	host_audio::Stats const released = host_audio::getStats();

	stopSurfaceThread();

	auto const dBFS = [](int32_t peak) { return 20 * std::log10(std::max(peak, 1) / 2147483647.0); };
	printf("\nbefore the press %.1f s: peak %.1f dBFS, %zu underruns; from the press %.1f s: peak %.1f dBFS, %zu "
	       "underruns, engine rendered %u samples\n",
	       baselineSeconds, dBFS(before.peak), before.underruns, pressSeconds, dBFS(after.peak), after.underruns,
	       rendered);
	printf("after the press %.1f s: peak %.1f dBFS, %zu underruns\n", releasedSeconds, dBFS(released.peak),
	       released.underruns);
	printf("audio routine from the press: %llu calls, %.1f %% of real time, worst call %.0f us; link pumped on the "
	       "surface thread, not the firmware's\n",
	       (unsigned long long)timing.calls, 100 * timing.seconds / pressSeconds, timing.worstSeconds * 1e6);
	printf("the link sent the Push 2 %zu messages, %zu sysex, and the firmware showed %zu OLED images\n", push.messages, push.sysex,
	       oledImages.load());
	CHECK(pumpedOn.load() != std::thread::id{});
	CHECK(pumpedOn.load() != std::this_thread::get_id());
	CHECK_EQUAL(notesBefore + 1, pressedRow->notes.getNumElements());
	CHECK(hasNoteAt(column2));
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	CHECK_EQUAL(1, editPadsWhileHeld);
	CHECK(auditioningWhileHeld);
	CHECK_EQUAL(0, editPadsAfterRelease);
	CHECK_FALSE(auditioningAfterRelease);
	CHECK(dBFS(before.peak) < -60);
	CHECK(dBFS(after.peak) > -40);
	CHECK_EQUAL(0, before.underruns);
	CHECK_EQUAL(0, after.underruns);
	CHECK(dBFS(released.peak) < -60);
	CHECK_EQUAL(0, released.underruns);
	CHECK(rendered >= (uint32_t)(0.95 * pressSeconds * 44100));
}

// The firmware's own pad colors, after the card's song loads, reach the Push 2's pads through the surface link: the
// firmware sends its pad image over the PIC link (PadLEDs::sendOutMainPadColours(): two columns a message), the front
// panel reads it into its mirror, and the surface core sends each pad in the Push's window as a note on whose velocity
// is the color's palette entry (paletteIndex(), docs/push2-ux-spec.md section 7.1). Push 2 doc, MIDI Mapping: pad note
// 36 + 8 y + x is the window's column x, row y from the bottom. The song opens in clip view on its synth clip, whose
// note heads the view draws in their row's color (from the clip's color), scaled by velocity: the clip's colors.
// The firmware runs its own scheduler in short slices with the link pumped between them, as the surface thread pumps
// it on the device. Needs the card's song (HEADLESS_CARD).
TEST_GROUP(SurfaceLinkPadColors){};

namespace {
/// The latest velocity the Push 2 was sent for each pad note (36-99), by note.
std::map<uint8_t, uint8_t> padColorsSent(std::vector<surface::MidiMessage> const& messages) {
	std::map<uint8_t, uint8_t> sent;
	for (auto const& m : messages) {
		if (m.status == 0x90 && m.data1 >= 36 && m.data1 < 36 + 64) {
			sent[m.data1] = m.data2;
		}
	}
	return sent;
}

/// The palette entry the surface shows the firmware's color for main-grid pad (x, y) in.
uint8_t firmwaresColorAt(int x, int y) {
	RGB const c = PadLEDs::image[y][x];
	return surface::mapping::paletteIndex(c.r, c.g, c.b);
}

/// The card's song loaded, with the link plugged in from before the load, and the firmware's scheduler run until it
/// has sent its pads, the link pumped after each slice. Leaving the load's greyout fades the pads back to their colors
/// on the audio clock (AudioEngine::audioSampleTimer, PadLEDs' greyout progress), which stands still with no sound
/// card, so the fade is skipped, as the firmware's own UIs skip it, and the pads sent again.
void loadTheSongWithTheLinkPlugged(surface::Link& link) {
	bootOnce();
	loadHeadlessSong();
	CHECK(getRootUI() == &instrumentClipView);
	PadLEDs::skipGreyoutFade();
	PadLEDs::sendOutMainPadColoursSoon();
	for (int i = 0; i < 20; i++) {
		link.pump();
		host_main::run(0.01);
	}
	link.pump();
}

/// Checks that each pad of the window whose left column is windowLeft was last sent the firmware's color, and that
/// each note head of the synth clip in it was sent its row's color.
void checkTheWindowShowsTheFirmwaresColors(std::vector<surface::MidiMessage> const& messages, int windowLeft) {
	auto const sent = padColorsSent(messages);
	CHECK_EQUAL(64u, sent.size());
	int lit = 0;
	for (int y = 0; y < 8; y++) {
		for (int x = 0; x < 8; x++) {
			auto const note = uint8_t(36 + 8 * y + x);
			auto const it = sent.find(note);
			CHECK(it != sent.end());
			LONGS_EQUAL(firmwaresColorAt(windowLeft + x, y), it->second);
			lit += it->second != 0;
		}
	}
	CHECK(lit > 0); // The window shows some of the clip

	InstrumentClip* clip = getCurrentInstrumentClip();
	int heads = 0;
	for (int y = 0; y < 8; y++) {
		NoteRow* row = clip->getNoteRowOnScreen(y, currentSong);
		if (row == nullptr) {
			continue;
		}
		// The row's color (InstrumentClipView::recalculateColour()), and a note head's, scaled by its velocity
		// (NoteRow::renderRow())
		RGB const rowColor =
		    clip->getMainColourFromY(clip->getYNoteFromYDisplay(y, currentSong), row->getColourOffset(clip));
		for (int i = 0; i < row->notes.getNumElements(); i++) {
			Note const* note = row->notes.getElement(i);
			bool onSquare = false;
			int const square = instrumentClipView.getSquareFromPos(note->pos, &onSquare);
			if (onSquare && square >= windowLeft && square < windowLeft + 8) {
				RGB const head = rowColor.adjustFractional((65 + note->velocity + (note->velocity / 2)) << 8, 255 << 8);
				LONGS_EQUAL(surface::mapping::paletteIndex(head.r, head.g, head.b),
				            sent.at(uint8_t(36 + 8 * y + square - windowLeft)));
				heads++;
			}
		}
	}
	CHECK(heads > 0); // The window holds some of the clip's notes
}
} // namespace

TEST(SurfaceLinkPadColors, AfterTheSongLoadsThePush2sPadsShowTheFirmwaresColorsForTheWindow) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	RecordedPush push;
	surface::Link link(push);
	loadTheSongWithTheLinkPlugged(link);
	CHECK_EQUAL(0u, link.picBytesLost());
	checkTheWindowShowsTheFirmwaresColors(push.messages, 0);
}

// Push 2 doc, Buttons: the right arrow is CC 45, 127 pressed. The window moves to columns 8-15, and all 64 pads repaint
// from the firmware's colors there at once, with nothing new from the firmware.
TEST(SurfaceLinkPadColors, MovingTheWindowRightRepaintsThePadsFromTheFirmwaresColors) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	RecordedPush push;
	surface::Link link(push);
	loadTheSongWithTheLinkPlugged(link);
	push.messages.clear();
	link.fromPush({0xB0, 45, 127});
	checkTheWindowShowsTheFirmwaresColors(push.messages, 8);
}
