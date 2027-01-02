// Note repeat (docs/push2-ux-spec.md 7.4) in the running firmware: a Push 2 through the surface link, the repeater's
// task in the firmware (note_repeat_engine.h), and the keyboard screen playing the pads it presses.
// With no sound card the audio clock (AudioEngine::audioSampleTimer) stands still, and the song with it, so the tests
// move it: 32 samples at a time, the song's ticks actioned as the audio routine does before each render
// (tickSongFinalizeWindows()), and the repeater polled after each. Nothing is rendered.
// The card's song is at 100 BPM and 96 ticks a quarter note, so 1/16 is 24 ticks, or 44100 * 60 / 100 / 4 = 6615
// samples. Needs the card (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_song.h"
#include "instruments.h"
#include "no_card_timer.h"
#include "note_repeat.h"
#include "note_repeat_engine.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/keyboard/layout/velocity_drums.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/led/pad_leds.h"
#include "hid/matrix/matrix_driver.h"
#include "model/clip/instrument_clip.h"
#include "model/song/song.h"
#include "model/drum/drum.h"
#include "model/instrument/melodic_instrument.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "storage/flash_storage.h"
#include "push_on_link.h"
#include "simulated_time.h"
#include <cstdlib>
#include <memory>
#include <vector>

// The kit's drums layout (keyboard_screen.cpp).
namespace deluge::gui::ui::keyboard {
extern layout::KeyboardLayoutVelocityDrums keyboard_layout_velocity_drums;
}

// The buttons-and-pads task (deluge.cpp's registerTasks()).
void readButtonsAndPadsOnce();
namespace AudioEngine {
void tickSongFinalizeWindows(size_t& numSamples);
extern volatile int voices_started_this_render;
}

namespace {
constexpr int kSixteenth = 6615; ///< Samples in a 1/16 of the card's song
constexpr int kStep = 32;        ///< Samples the tests move the song at once
} // namespace

namespace {
constexpr uint8_t kPad = 36 + 8 * 6 + 3;      // Pad (3, 6): a note the clip has none of
constexpr uint8_t kOtherPad = 36 + 8 * 6 + 5; // Pad (5, 6)
} // namespace

TEST_GROUP(NoteRepeatInTheFirmware) {
	std::unique_ptr<PushOnLink> link;
	uint8_t quantizeWas = 0;
	uint8_t countInWas = 0;
	bool midiClockWas = false;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		quantizeWas = FlashStorage::recordQuantizeLevel;
		countInWas = playbackHandler.countInBars;
		midiClockWas = playbackHandler.midiInClockEnabled;
		link = std::make_unique<PushOnLink>();
		note_repeat::install();
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		note_repeat::uninstall();
		link.reset();
		AudioEngine::killAllVoices(); // Never rendered, so never over; and the count of starts, for the tests after
		AudioEngine::voices_started_this_render = 0;
		FlashStorage::recordQuantizeLevel = quantizeWas;
		playbackHandler.countInBars = countInWas;
		playbackHandler.midiInClockEnabled = midiClockWas;
	}

	/// The card's song, in Note view on its synth clip, entered with the Push 2's Note button (CC 50).
	void openNoteView() {
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		for (int i = 0; i < 10; i++) {
			link->pump();
			host_main::run(0.01);
		}
		CHECK(getRootUI() == &instrumentClipView);
		tap(50);
		CHECK(getRootUI() == &deluge::gui::keyboardScreen);
		CHECK(note_repeat::surfaceRepeater().inNoteView());
	}
	void send(surface::MidiMessage message) {
		link->fromPush(message);
		link->pump();
		for (int i = 0; i < 4; i++) {
			readButtonsAndPadsOnce();
		}
		note_repeat::poll();
	}
	void tap(uint8_t cc) {
		send({0xB0, cc, 127});
		send({0xB0, cc, 0});
	}
	int pollEvery = kStep; ///< Samples between polls in advance(): a multiple of kStep
	int sincePoll = 0;
	/// Moves the song on, polling the repeater every pollEvery samples, or (polling false) not at all.
	void advance(int samples, bool polling = true) {
		for (int done = 0; done < samples; done += kStep) {
			for (size_t left = kStep; left > 0;) {
				size_t window = left;
				AudioEngine::voices_started_this_render = 0; // As each render does: it limits how many may start
				AudioEngine::tickSongFinalizeWindows(window);
				AudioEngine::audioSampleTimer += window;
				left -= window;
			}
			sincePoll += kStep;
			if (polling && sincePoll >= pollEvery) {
				note_repeat::poll();
				sincePoll = 0;
			}
		}
	}
	/// The song at four times the card's resolution, 384 ticks a quarter note, at the same 100 BPM: a tick is 69
	/// samples, so polls a millisecond apart are more than a tick apart. Its clip, 384 ticks long, is a quarter note.
	static void fineResolution() {
		currentSong->insideWorldTickMagnitude += 2;
		currentSong->setTimePerTimerTick(currentSong->timePerTimerTickBig / 4, false);
		CHECK_EQUAL(384u, currentSong->getQuarterNoteLength());
		CHECK_EQUAL(96u, currentSong->getSixteenthNoteLength());
	}
	static MelodicInstrument* synth() { return static_cast<MelodicInstrument*>(getCurrentInstrumentClip()->output); }
	/// The velocity the note now held was last played at, or 0 with none held.
	static int soundingVelocity() {
		auto& notes = synth()->notesAuditioned;
		return notes.empty() ? 0 : notes.begin()->second.velocity;
	}
	static int padsDown() {
		int down = 0;
		for (int x = 0; x < 18; x++) {
			for (int y = 0; y < 8; y++) {
				down += matrixDriver.isPadPressed(x, y);
			}
		}
		return down;
	}
	static void checkNothingIsHeld() {
		CHECK_EQUAL(0, padsDown());
		CHECK_FALSE(synth()->isAnyAuditioningHappening());
		CHECK_FALSE(isUIModeActive(UI_MODE_AUDITIONING));
	}
	/// Note view on the song's first clip, a pad held, then Note view on its second clip (another synth), through song
	/// view, the pad still held: the first synth's note ends with the view, nothing repeats on the second, and the
	/// release leaves nothing held on either.
	void changeClipWithAPadHeld(bool repeatOn) {
		openNoteView();
		if (repeatOn) {
			tap(56);
		}
		playbackHandler.setupPlaybackUsingInternalClock();
		advance(100);
		send({0x90, kPad, 90});
		MelodicInstrument* first = synth();
		CHECK(first->isAnyAuditioningHappening());
		advance(kSixteenth * 3 / 2);
		changeRootUI(&sessionView);
		advance(kSixteenth);
		CHECK_FALSE(first->isAnyAuditioningHappening());
		Clip* second = currentSong->sessionClips.getClipAtIndex(0) == getCurrentClip()
		                   ? currentSong->sessionClips.getClipAtIndex(1)
		                   : currentSong->sessionClips.getClipAtIndex(0);
		currentSong->setCurrentClip(second);
		changeRootUI(&deluge::gui::keyboardScreen);
		advance(kSixteenth / 2);
		CHECK(note_repeat::surfaceRepeater().inNoteView());
		CHECK(synth() != first);
		advance(2 * kSixteenth);
		CHECK_FALSE(synth()->isAnyAuditioningHappening());
		CHECK_FALSE(first->isAnyAuditioningHappening());
		send({0x80, kPad, 0});
		advance(kSixteenth);
		checkNothingIsHeld();
		CHECK_FALSE(first->isAnyAuditioningHappening());
	}
};

// Recording with no quantizing writes each repeat as a note where it was played: at its step, a tick shorter than the
// time to the next one, at the velocity struck. And with swing on the sixteenths (50 + 16 = 66 %) the steps are swung: of each
// pair's 13230 samples the second sixteenth starts 0.66 * 13230 = 8732 in.
TEST(NoteRepeatInTheFirmware, RepeatsAreRecordedOnTheSongsSwungGrid) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 0;
	currentSong->swingAmount = 16;
	currentSong->swingInterval = 6; // 24 ticks: 1/16, at this song's resolution
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	uint32_t const start = AudioEngine::audioSampleTimer;
	advance(1000);
	send({0x90, kPad, 90});
	CHECK_EQUAL(1u, synth()->notesAuditioned.size());
	int const note = synth()->notesAuditioned.begin()->first;
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(note);
	CHECK(row != nullptr);
	CHECK_EQUAL(1, row->notes.getNumElements());

	std::vector<int> playedAt; // Samples from the song's start
	while (AudioEngine::audioSampleTimer - start < 24000) {
		int const before = row->notes.getNumElements();
		advance(kStep);
		if (row->notes.getNumElements() > before) {
			playedAt.push_back(int(AudioEngine::audioSampleTimer - start));
		}
	}
	send({0x80, kPad, 0});
	advance(20000);

	CHECK_EQUAL(3u, playedAt.size());
	DOUBLES_EQUAL(8732, playedAt[0], 2 * kStep);
	DOUBLES_EQUAL(13230, playedAt[1], 2 * kStep);
	DOUBLES_EQUAL(13230 + 8732, playedAt[2], 2 * kStep);

	CHECK_EQUAL(4, row->notes.getNumElements());
	Note const* notes[4];
	for (int i = 0; i < 4; i++) {
		notes[i] = row->notes.getElement(i);
		CHECK_EQUAL(90, notes[i]->velocity);
	}
	DOUBLES_EQUAL(2, notes[0]->pos, 1); // 1000 samples in, at 1.32 * 275.6 samples a tick
	CHECK_EQUAL(23, notes[0]->pos + notes[0]->length);
	CHECK_EQUAL(24, notes[1]->pos);
	CHECK_EQUAL(23, notes[1]->length);
	CHECK_EQUAL(48, notes[2]->pos);
	CHECK_EQUAL(23, notes[2]->length);
	CHECK_EQUAL(72, notes[3]->pos);
	DOUBLES_EQUAL(11, notes[3]->length, 1); // 24000 - 21962 samples, at 0.68 * 275.6 a tick
	checkNothingIsHeld();
}

// With heavy swing (50 + 40 = 90 %) the ticks before each pair's second step go by in 55 samples, and the repeater's
// runs, at their slowest, are about 2 ms (96 samples here) apart: each repeat is still released ahead of its step, and
// recorded.
TEST(NoteRepeatInTheFirmware, RepeatsAreAllRecordedWithHeavySwing) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 0;
	currentSong->swingAmount = 40;
	currentSong->swingInterval = 6; // 24 ticks: 1/16, at this song's resolution
	pollEvery = 3 * kStep;
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(7 * 2 * kSixteenth + 12500); // Past step 15, at 0.9 * 13230 = 11907 into the eighth pair
	send({0x80, kPad, 0});
	CHECK_EQUAL(16, row->notes.getNumElements());
	for (int i = 0; i < 16; i++) {
		CHECK_EQUAL(24 * i, row->notes.getElement(i)->pos);
	}
	checkNothingIsHeld();
}

// With heavy swing (50 + 47 = 97 %) at 384 a quarter note, the second sixteenth of each pair has 96 ticks of 94 us:
// three 1/32t steps of 3 ms. 3 ms of those ticks is a whole step: each repeat is still released only near the end of
// its step, so it is recorded, and it lasts about half its step or more.
TEST(NoteRepeatInTheFirmware, RepeatsKeepTheirStepsWithHeavySwingAtAFineResolution) {
	if (!ready) {
		return;
	}
	openNoteView();
	fineResolution();
	FlashStorage::recordQuantizeLevel = 0;
	currentSong->swingAmount = 47;
	currentSong->swingInterval = 4; // 96 ticks: 1/16, at 384 a quarter note
	tap(56);
	tap(36); // 1/32t: 32 ticks
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(2 * kSixteenth + 300); // Past step 6, the second pair's start
	send({0x80, kPad, 0});
	tap(39); // 1/16 again
	CHECK_EQUAL(7, row->notes.getNumElements());
	for (int i = 0; i < 7; i++) {
		CHECK_EQUAL(32 * i, row->notes.getElement(i)->pos);
	}
	for (int i = 0; i < 6; i++) { // The last is the one let go of. Half a step, less a tick or two for the runs
		CHECK(row->notes.getElement(i)->length >= 14);
	}
	checkNothingIsHeld();
}

// Held past the loop's end, each repeat falls on the note the last pass recorded there: that note must not be cut short.
TEST(NoteRepeatInTheFirmware, RepeatsRecordedOverASecondPassKeepTheirLengths) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	InstrumentClip* clip = getCurrentInstrumentClip();
	int const steps = clip->loopLength / 24;
	NoteRow* row = clip->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(2 * steps * kSixteenth + kSixteenth / 2);
	send({0x80, kPad, 0});
	CHECK_EQUAL(steps, row->notes.getNumElements());
	for (int i = 1; i < steps; i++) { // The first is the one let go of
		CHECK_EQUAL(24 * i, row->notes.getElement(i)->pos);
		CHECK_EQUAL(23, row->notes.getElement(i)->length);
	}
	CHECK_EQUAL(0, row->notes.getElement(0)->pos);
	checkNothingIsHeld();
}

// A long note in the clip on the pad's own pitch, the song only playing: the pad's repeats sound over it, as the pad
// held would. (The firmware starts no note of the clip's on a row a pad holds, and takes no pad on a row whose note it has
// started.)
TEST(NoteRepeatInTheFirmware, RepeatsSoundOverALongNoteInTheClip) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 0;
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(kSixteenth);
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(4 * kSixteenth);
	send({0x80, kPad, 0});
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	CHECK_EQUAL(1, row->notes.getNumElements());
	DOUBLES_EQUAL(24, row->notes.getElement(0)->pos, 1);
	DOUBLES_EQUAL(96, row->notes.getElement(0)->length, 2);

	tap(56);
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	advance(kSixteenth / 2);
	for (uint8_t velocity = 50; velocity < 53; velocity++) { // Each repeat at the pressure just before it
		send({0xA0, kPad, velocity});
		advance(kSixteenth);
		CHECK_EQUAL(velocity, soundingVelocity());
	}
	send({0x80, kPad, 0});
	checkNothingIsHeld();
}

// With the Deluge's own record quantizing (1/32 here, 12 ticks), a pad pressed a little before a step records on it, and
// only once.
TEST(NoteRepeatInTheFirmware, APressJustAheadOfAStepIsRecordedOnItOnce) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(20 * 276); // Tick 20
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(2 * kSixteenth); // Tick 68
	send({0x80, kPad, 0});
	CHECK_EQUAL(2, row->notes.getNumElements());
	CHECK_EQUAL(24, row->notes.getElement(0)->pos);
	CHECK_EQUAL(48, row->notes.getElement(1)->pos);
}

// The Deluge's default record quantizing is 12 ticks, and 1/16t's steps are 16 apart: quantized, 16 and 32 would be
// recorded at 12 and 36, and a later pass's could land on one another.
TEST(NoteRepeatInTheFirmware, TripletRepeatsAreRecordedOnTheirOwnSteps) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 8;
	tap(56);
	tap(38); // 1/16t
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(100 * 276); // Tick 100: steps 16, 32... 96
	send({0x80, kPad, 0});
	tap(39); // 1/16 again
	CHECK_EQUAL(7, row->notes.getNumElements());
	for (int i = 0; i < 7; i++) {
		DOUBLES_EQUAL(16 * i, row->notes.getElement(i)->pos, 1);
	}
	CHECK_EQUAL(8, FlashStorage::recordQuantizeLevel);
}

// A press itself is quantized as any is, and so are repeats whose steps the quantizing has.
TEST(NoteRepeatInTheFirmware, TheFirstPressOfATripletRepeatIsStillQuantized) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 8;
	tap(56);
	tap(38); // 1/16t
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(3 * 276);
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	send({0x80, kPad, 0});
	tap(39);
	CHECK_EQUAL(1, row->notes.getNumElements());
	CHECK_EQUAL(0, row->notes.getElement(0)->pos);
}

// A pad held with the song stopped, the song then started recording: its first beat is recorded at the song's start,
// even if the repeater first sees the song a tick in.
TEST(NoteRepeatInTheFirmware, APadHeldAsTheSongStartsRecordsTheFirstBeatAtAFineResolution) {
	if (!ready) {
		return;
	}
	openNoteView();
	fineResolution();
	tap(56);
	send({0x90, kPad, 90});
	advance(1000);
	int const note = synth()->notesAuditioned.begin()->first;
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100, false);
	CHECK_EQUAL(1, playbackHandler.getActualSwungTickCount());
	advance(kSixteenth * 3 / 2); // Steps 0 and 96
	send({0x80, kPad, 0});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(note);
	CHECK(row != nullptr);
	CHECK_EQUAL(2, row->notes.getNumElements());
	CHECK_EQUAL(0, row->notes.getElement(0)->pos);
	CHECK_EQUAL(96, row->notes.getElement(1)->pos);
}

// At 384 a quarter note a repeat is pressed up to a tick or two after its step, as the polls fall. Held over the loop's
// end, a 1/16t repeat (no record quantizing) must still land on the note the first pass recorded there, not beside it.
TEST(NoteRepeatInTheFirmware, TripletRepeatsRecordedOverASecondPassAtAFineResolutionAreNotDoubled) {
	if (!ready) {
		return;
	}
	openNoteView();
	fineResolution();
	FlashStorage::recordQuantizeLevel = 8;
	pollEvery = 3 * kStep; // 2.2 ms, about the longest the firmware's scheduler leaves between them: more than a tick
	tap(56);
	tap(38); // 1/16t: 64 ticks, 6 to the clip's 384
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(2 * 4 * kSixteenth + kSixteenth / 2); // Two passes
	send({0x80, kPad, 0});
	tap(39); // 1/16 again
	CHECK_EQUAL(6, row->notes.getNumElements());
	for (int i = 0; i < 6; i++) {
		CHECK_EQUAL(64 * i, row->notes.getElement(i)->pos);
	}
	checkNothingIsHeld();
}

// A pad pressed in a count-in's last moments is recorded at the clip's start. Its repeat there, the repeater first
// seeing the song a tick in, falls on that note, not beside it.
TEST(NoteRepeatInTheFirmware, APadPressedJustBeforeTheCountInEndsIsRecordedOnceAtAFineResolution) {
	if (!ready) {
		return;
	}
	openNoteView();
	fineResolution();
	FlashStorage::recordQuantizeLevel = 8;
	playbackHandler.countInBars = 1;
	tap(56);
	tap(38); // 1/16t: 64 ticks
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	CHECK(playbackHandler.ticksLeftInCountIn > 0);
	while (playbackHandler.getTimeLeftInCountIn() > 2205) { // 50 ms
		advance(kStep);
	}
	send({0x90, kPad, 90});
	int const note = synth()->notesAuditioned.begin()->first;
	while (playbackHandler.getTimeLeftInCountIn() > 4 * kStep) {
		advance(kStep);
	}
	while (playbackHandler.ticksLeftInCountIn > 0 || playbackHandler.getActualSwungTickCount() < 1) {
		advance(kStep, false);
	}
	CHECK_EQUAL(1, playbackHandler.getActualSwungTickCount());
	advance(4410 * 3 / 2); // Steps 0 and 64
	send({0x80, kPad, 0});
	tap(39);
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(note);
	CHECK(row != nullptr);
	CHECK_EQUAL(2, row->notes.getNumElements());
	CHECK_EQUAL(0, row->notes.getElement(0)->pos);
	CHECK_EQUAL(64, row->notes.getElement(1)->pos);
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, TwoPadsRepeatAtTheirOwnVelocities) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(1000);
	send({0x90, kPad, 30});
	int const first = synth()->notesAuditioned.begin()->first;
	send({0x90, kOtherPad, 110});
	CHECK_EQUAL(2u, synth()->notesAuditioned.size());
	advance(kSixteenth);
	CHECK_EQUAL(2u, synth()->notesAuditioned.size());
	for (auto const& [note, sounding] : synth()->notesAuditioned) {
		CHECK_EQUAL(note == first ? 30 : 110, sounding.velocity);
	}
	CHECK_EQUAL(2, padsDown());
	send({0x80, kPad, 0});
	CHECK_EQUAL(1u, synth()->notesAuditioned.size());
	CHECK_EQUAL(110, soundingVelocity());
	send({0x80, kOtherPad, 0});
	checkNothingIsHeld();
}

// With the song stopped, repeats run from the press at its tempo. The pad's pressure, changed after the press, shows
// when the next repeat plays.
TEST(NoteRepeatInTheFirmware, WithTheSongStoppedRepeatsRunFromThePressAtItsTempo) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	advance(500);
	send({0x90, kPad, 90});
	send({0xA0, kPad, 50});
	advance(kSixteenth - 20 * kStep); // Before the release a tick (276 samples) ahead of the repeat
	CHECK_EQUAL(90, soundingVelocity());
	advance(30 * kStep);
	CHECK_EQUAL(50, soundingVelocity());
	send({0x80, kPad, 0});
	checkNothingIsHeld();
}

// With no sound card the firmware's timer goes on by the host's clock (no_card_timer.h), and nothing is rendered: no voice would
// ever end, so a minute of repeats would all sound at once when a card is there. They wait for it.
TEST(NoteRepeatInTheFirmware, WithTheSongStoppedRepeatsWaitForASoundCard) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	SimulatedTime time([] {});
	no_card_timer::tick(false);
	advance(500);
	send({0x90, kPad, 90});
	send({0xA0, kPad, 50});
	uint32_t const from = AudioEngine::audioSampleTimer;
	for (int i = 0; i < 100; i++) {
		time.spend(0.01);
		no_card_timer::tick(false);
		note_repeat::poll();
	}
	CHECK(AudioEngine::audioSampleTimer - from > 2 * kSixteenth);
	CHECK_EQUAL(90, soundingVelocity()); // the press still
	no_card_timer::tick(true);
	advance(kSixteenth + 10 * kStep);
	CHECK_EQUAL(50, soundingVelocity());
	send({0x80, kPad, 0});
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, RepeatTurnedOffHoldsTheNoteUntilThePadIsReleased) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	send({0x90, kPad, 90});
	advance(kSixteenth * 3 / 2);
	tap(56);
	send({0xA0, kPad, 50});
	advance(2 * kSixteenth);
	CHECK_EQUAL(90, soundingVelocity()); // Held, not played again
	send({0x80, kPad, 0});
	checkNothingIsHeld();
}

// The card's synth plays the front panel's pads at its default velocity, 64. With Repeat off a Push 2 pad in Note view
// still plays, and records, at the velocity struck: once, held until it is released.
TEST(NoteRepeatInTheFirmware, WithRepeatOffAPadPlaysAndRecordsAtItsStruckVelocity) {
	if (!ready) {
		return;
	}
	openNoteView();
	CHECK_EQUAL(64, synth()->defaultVelocity);
	FlashStorage::recordQuantizeLevel = 0;
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(kSixteenth / 2);
	send({0x90, kPad, 100});
	CHECK_EQUAL(100, soundingVelocity());
	CHECK_EQUAL(1, padsDown());
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(synth()->notesAuditioned.begin()->first);
	CHECK(row != nullptr);
	advance(3 * kSixteenth);
	CHECK_EQUAL(100, soundingVelocity());
	send({0x80, kPad, 0});
	CHECK_EQUAL(1, row->notes.getNumElements());
	CHECK_EQUAL(100, row->notes.getElement(0)->velocity);
	checkNothingIsHeld();
}

// A pad pressed with Repeat off, repeat then turned on: it repeats, and its release ends it. (A pad pressed before Note
// view went over the PIC link, and is adopted: the surface tests have it.)
TEST(NoteRepeatInTheFirmware, APadHeldBeforeRepeatWentOnRepeatsAndIsReleased) {
	if (!ready) {
		return;
	}
	openNoteView();
	send({0x90, kPad, 90});
	CHECK_EQUAL(1, padsDown());
	tap(56);
	advance(kSixteenth * 3 / 2);
	CHECK_EQUAL(90, soundingVelocity()); // As struck
	send({0x80, kPad, 0});
	checkNothingIsHeld();
	advance(2 * kSixteenth);
	checkNothingIsHeld();
}

// Something else taking the screen while a pad is held.
TEST(NoteRepeatInTheFirmware, NoteViewLeftWithAPadHeldLeavesNoNoteOnceItIsReleased) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	send({0x90, kPad, 90});
	advance(kSixteenth * 3 / 2);
	changeRootUI(&instrumentClipView);
	advance(2 * kSixteenth);
	CHECK_FALSE(synth()->isAnyAuditioningHappening()); // It ended with the view
	send({0x80, kPad, 0});
	advance(kSixteenth);
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, NoteViewLeftAndThePadReleasedBetweenTwoPollsLeavesNoNote) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	send({0x90, kPad, 90});
	advance(kSixteenth / 2);
	changeRootUI(&instrumentClipView);
	send({0x80, kPad, 0});
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, TheEngineStoppingReleasesAHeldPad) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	playbackHandler.setupPlaybackUsingInternalClock();
	send({0x90, kPad, 90});
	advance(kSixteenth * 3 / 2);
	CHECK_EQUAL(1, padsDown());
	note_repeat::uninstall();
	checkNothingIsHeld();
	CHECK_FALSE(note_repeat::surfaceRepeater().inNoteView());
}

TEST(NoteRepeatInTheFirmware, TheSurfaceStoppingReleasesAHeldPad) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	send({0x90, kPad, 90});
	link->goodbye();
	note_repeat::poll();
	checkNothingIsHeld();
}

// The task install() adds to the firmware's scheduler does the polling by itself.
TEST(NoteRepeatInTheFirmware, TheFirmwaresSchedulerPollsTheRepeater) {
	if (!ready) {
		return;
	}
	openNoteView();
	tap(56);
	link->fromPush({0x90, kPad, 90});
	link->pump(); // A pad goes to the repeater in turn with the front panel's verbs, at the pump
	host_main::run(0.1);
	CHECK_EQUAL(90, soundingVelocity());
	link->fromPush({0x80, kPad, 0});
	link->pump();
	host_main::run(0.1);
	checkNothingIsHeld();
}

// A kit's drums layout, with the instrument tests' own kit (instruments.h: one sound drum) in a song of its own.
TEST(NoteRepeatInTheFirmware, AKitsDrumsRepeatInTheDrumsLayout) {
	if (!ready) {
		return;
	}
	Song* const booted = currentSong;
	{
		Instruments world;
		AudioEngine::audioRoutineLocked = false;
		currentSong->setCurrentClip(world.kit_clip);
		setRootUILowLevel(&deluge::gui::keyboardScreen);
		getCurrentUI()->opened();
		world.kit_clip->keyboardState.drums.zoom_level = 0; // A pad a drum, which plays at the velocity pressed
		note_repeat::poll();
		link->pump();
		tap(56);
		advance(100);
		send({0x90, 36, 90});
		CHECK(world.drum->auditioned);
		CHECK_EQUAL(1, padsDown());
		int played = 1;
		uint32_t const sixteenth = uint32_t(currentSong->getSixteenthNoteLength() * 2205);
		for (uint32_t done = 0; done < sixteenth * 3 / 2; done += kStep) {
			world.drum->auditioned = false; // Each press sets it again
			advance(kStep);
			played += world.drum->auditioned;
		}
		CHECK_EQUAL(2, played);
		world.drum->auditioned = true;
		send({0x80, 36, 0});
		CHECK_FALSE(world.drum->auditioned);
		CHECK_EQUAL(0, padsDown());
		note_repeat::uninstall();
		setRootUILowLevel(&instrumentClipView);
	}
	currentSong = booted;
}

// Ticket rp5hi0k7: the same kit, Repeat off, a drum's pad recorded while the song plays, then the card's song loaded,
// as the next test does. Recording also records the instrument tests' audio clip, into a sample in the clusters of the
// firmware's stealable memory; loading the next song detaches it (deleteAnyTempRecordedSamplesFromMemory(),
// SampleRecorder::detachSample()), which queues its clusters to be stolen. With the parameter tests' allocator that
// queue wasn't there, and the load stopped at putStealableInAppropriateQueue(): the host's gap, not the engine's.
TEST(NoteRepeatInTheFirmware, WithRepeatOffAKitsDrumRecordsAndTheCardsSongLoadsAfter) {
	if (!ready) {
		return;
	}
	Song* const booted = currentSong;
	{
		Instruments world;
		AudioEngine::audioRoutineLocked = false;
		currentSong->setCurrentClip(world.kit_clip);
		setRootUILowLevel(&deluge::gui::keyboardScreen);
		getCurrentUI()->opened();
		world.kit_clip->keyboardState.drums.zoom_level = 0; // A pad a drum, which plays at the velocity pressed
		note_repeat::poll();
		link->pump();
		FlashStorage::recordQuantizeLevel = 0;
		playbackHandler.recordButtonPressed();
		playbackHandler.setupPlaybackUsingInternalClock();
		advance(kSixteenth / 2);
		send({0x90, 36, 90});
		CHECK(world.drum->auditioned);
		advance(kSixteenth);
		send({0x80, 36, 0});
		advance(kSixteenth);
		CHECK_EQUAL(1, world.row->notes.getNumElements());
		CHECK_EQUAL(90, world.row->notes.getElement(0)->velocity);
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		AudioEngine::killAllVoices();
		note_repeat::uninstall();
		setRootUILowLevel(&instrumentClipView);
	}
	currentSong = booted;
	loadHeadlessSong();
	CHECK(currentSong != nullptr);
}

// Repeat off, Note view's pads reach the firmware through the repeater's ring, polled every millisecond or so, while
// the firmware reads the PIC link's bytes every 5-10 ms. Shift then a pad, in one pump, the firmware's own scheduler
// running them from each phase of its tasks: the pad never overtakes Shift, so it is the sound editor's shortcut.
TEST(NoteRepeatInTheFirmware, WithRepeatOffAPadRightAfterShiftIsAShortcutAtEveryPhase) {
	if (!ready) {
		return;
	}
	openNoteView();
	host_main::run(0.1);
	int notes = 0;
	for (int i = 0; i < 20; i++) {
		host_main::run(0.0005 * (i + 1));
		link->fromPush({0xB0, 49, 127});
		link->fromPush({0x90, 36 + 6, 100}); // Pad (6, 0): the sound's volume
		link->pump();
		host_main::run(0.05);
		bool const editor = getCurrentUI() == &soundEditor;
		notes += !editor;
		link->fromPush({0x80, 36 + 6, 0});
		link->fromPush({0xB0, 49, 0});
		link->pump();
		host_main::run(0.05);
		if (editor) {
			soundEditor.exitCompletely();
			host_main::run(0.05);
		}
	}
	CHECK_EQUAL(0, notes);
	checkNothingIsHeld();
}

// And the other way: Shift let go then a pad, in one pump, plays the note, never the shortcut.
TEST(NoteRepeatInTheFirmware, WithRepeatOffAPadRightAfterShiftIsLetGoPlaysAtEveryPhase) {
	if (!ready) {
		return;
	}
	openNoteView();
	host_main::run(0.1);
	int shortcuts = 0;
	for (int i = 0; i < 20; i++) {
		link->fromPush({0xB0, 49, 127});
		link->pump();
		host_main::run(0.05);
		host_main::run(0.0005 * (i + 1));
		link->fromPush({0xB0, 49, 0});
		link->fromPush({0x90, 36 + 6, 100});
		link->pump();
		host_main::run(0.05);
		bool const editor = getCurrentUI() == &soundEditor;
		shortcuts += editor;
		if (!editor) {
			CHECK_EQUAL(100, soundingVelocity());
		}
		link->fromPush({0x80, 36 + 6, 0});
		link->pump();
		host_main::run(0.05);
		if (editor) {
			soundEditor.exitCompletely();
			host_main::run(0.05);
		}
	}
	CHECK_EQUAL(0, shortcuts);
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, WithRepeatOffNoteViewLeftWithAPadHeldLeavesNoNoteOnceItIsReleased) {
	if (!ready) {
		return;
	}
	openNoteView();
	send({0x90, kPad, 100});
	advance(kSixteenth);
	changeRootUI(&instrumentClipView);
	advance(kSixteenth);
	CHECK_FALSE(synth()->isAnyAuditioningHappening());
	send({0x80, kPad, 0});
	advance(kSixteenth);
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, WithRepeatOffTheSurfaceStoppingReleasesAHeldPad) {
	if (!ready) {
		return;
	}
	openNoteView();
	send({0x90, kPad, 100});
	CHECK_EQUAL(1, padsDown());
	link->goodbye();
	note_repeat::poll();
	checkNothingIsHeld();
}

// A pad pressed as a count-in starts (the Deluge has no count-in with a pad already held) and held through it, the song
// recording: each step after it is recorded once, the first at the clip's start.
TEST(NoteRepeatInTheFirmware, APadHeldThroughACountInRecordsEachStepOnce) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 0;
	playbackHandler.countInBars = 1;
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.setupPlaybackUsingInternalClock();
	CHECK(playbackHandler.ticksLeftInCountIn > 0);
	advance(1000);
	send({0x90, kPad, 90});
	int const note = synth()->notesAuditioned.begin()->first;
	while (playbackHandler.ticksLeftInCountIn > 0) {
		advance(kStep);
	}
	advance(kSixteenth * 7 / 2); // Steps 0, 24, 48 and 72
	send({0x80, kPad, 0});
	NoteRow* row = getCurrentInstrumentClip()->getNoteRowForYNote(note);
	CHECK(row != nullptr);
	CHECK_EQUAL(4, row->notes.getNumElements());
	for (int i = 0; i < 4; i++) {
		CHECK_EQUAL(24 * i, row->notes.getElement(i)->pos);
		CHECK_EQUAL(90, row->notes.getElement(i)->velocity);
	}
	checkNothingIsHeld();
}

// Following a MIDI clock (24 a quarter note: 4 of the song's ticks each, every 1102.5 samples at 100 BPM) that comes a
// little early or late, the repeats keep to the song's steps, recorded once each.
TEST(NoteRepeatInTheFirmware, RepeatsFollowAnExternalClockThatJitters) {
	if (!ready) {
		return;
	}
	openNoteView();
	FlashStorage::recordQuantizeLevel = 0;
	playbackHandler.midiInClockEnabled = true;
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.startMessageReceived();
	CHECK(playbackHandler.isExternalClockActive());
	int const jitter[] = {0, 60, -50, 25, -70, 40};
	uint32_t const start = AudioEngine::audioSampleTimer;
	int clocks = 0;
	NoteRow* row = nullptr;
	int note = -1;
	auto clockUntil = [&](uint32_t samples) {
		while (AudioEngine::audioSampleTimer - start < samples) {
			if (int64_t(AudioEngine::audioSampleTimer - start) >= int64_t(clocks * 11025 / 10 + jitter[clocks % 6] + 100)) {
				playbackHandler.clockMessageReceived(0);
				clocks++;
			}
			advance(kStep);
		}
	};
	clockUntil(500);
	send({0x90, kPad, 90});
	note = synth()->notesAuditioned.begin()->first;
	clockUntil(500 + 4 * kSixteenth + kSixteenth / 2); // Steps 24... 96 after the press
	send({0x80, kPad, 0});
	row = getCurrentInstrumentClip()->getNoteRowForYNote(note);
	CHECK(row != nullptr);
	CHECK_EQUAL(5, row->notes.getNumElements());
	for (int i = 0; i < row->notes.getNumElements(); i++) {
		DOUBLES_EQUAL(24 * i, row->notes.getElement(i)->pos, i == 0 ? 3 : 0);
	}
	playbackHandler.endPlayback();
	checkNothingIsHeld();
}

// The same at 384 a quarter note (a clock is 16 of its ticks, the clip a quarter note) with the clock up to 300
// samples early or late: the song's tick count can step back more than a tick as the tempo it works out swings, and
// the repeats still keep to their steps, once each, over two passes.
TEST(NoteRepeatInTheFirmware, RepeatsFollowAnExternalClockThatJittersAtAFineResolution) {
	if (!ready) {
		return;
	}
	openNoteView();
	fineResolution();
	FlashStorage::recordQuantizeLevel = 0;
	playbackHandler.midiInClockEnabled = true;
	tap(56);
	playbackHandler.recordButtonPressed();
	playbackHandler.startMessageReceived();
	CHECK(playbackHandler.isExternalClockActive());
	int const jitter[] = {0, 300, -300, 150, -250, 200};
	uint32_t const start = AudioEngine::audioSampleTimer;
	int clocks = 0;
	NoteRow* row = nullptr;
	int note = -1;
	auto clockUntil = [&](uint32_t samples) {
		while (AudioEngine::audioSampleTimer - start < samples) {
			if (int64_t(AudioEngine::audioSampleTimer - start) >= int64_t(clocks * 11025 / 10 + jitter[clocks % 6] + 100)) {
				playbackHandler.clockMessageReceived(0);
				clocks++;
			}
			advance(kStep);
		}
	};
	clockUntil(500);
	send({0x90, kPad, 90});
	note = synth()->notesAuditioned.begin()->first;
	clockUntil(500 + 6 * kSixteenth + kSixteenth / 2); // Steps 96, 192 and 288, then 0... 192 on the second pass
	send({0x80, kPad, 0});
	row = getCurrentInstrumentClip()->getNoteRowForYNote(note);
	CHECK(row != nullptr);
	CHECK_EQUAL(4, row->notes.getNumElements());
	for (int i = 0; i < row->notes.getNumElements(); i++) {
		CHECK_EQUAL(96 * i, row->notes.getElement(i)->pos);
	}
	playbackHandler.endPlayback();
	checkNothingIsHeld();
}

// The synth's arpeggiator on: each repeat is a press the arpeggiator takes, at its velocity (the pressure just before
// it), and once the pad is released the arpeggiator no longer holds its note. (The clip's own notes go through the
// arpeggiator too.)
TEST(NoteRepeatInTheFirmware, RepeatsPlayThroughTheArpeggiatorAndLeaveItsNoteOff) {
	if (!ready) {
		return;
	}
	openNoteView();
	InstrumentClip* clip = getCurrentInstrumentClip();
	clip->arpSettings.mode = ArpMode::ARP;
	clip->arpSettings.updatePresetFromCurrentSettings();
	tap(56);
	playbackHandler.setupPlaybackUsingInternalClock();
	advance(100);
	send({0x90, kPad, 90});
	int const note = synth()->notesAuditioned.begin()->first;
	/// The velocity the arpeggiator holds the pad's note at, or 0 if it doesn't hold it
	auto arpVelocity = [&] {
		auto& notes = synth()->arpeggiator.notes;
		for (int i = 0; i < notes.getNumElements(); i++) {
			auto const* arpNote = static_cast<ArpNote*>(notes.getElementAddress(i));
			if (arpNote->inputCharacteristics[0] == note) {
				return int(arpNote->velocity);
			}
		}
		return 0;
	};
	CHECK_EQUAL(90, arpVelocity());
	advance(kSixteenth / 2);
	for (uint8_t velocity = 50; velocity < 53; velocity++) {
		send({0xA0, kPad, velocity});
		advance(kSixteenth);
		CHECK_EQUAL(velocity, arpVelocity());
	}
	send({0x80, kPad, 0});
	CHECK_EQUAL(0, arpVelocity());
	advance(2 * kSixteenth);
	CHECK_EQUAL(0, arpVelocity());
	checkNothingIsHeld();
}

TEST(NoteRepeatInTheFirmware, AClipChangedWithAPadHeldLeavesNoNoteWithRepeatOn) {
	if (ready) {
		changeClipWithAPadHeld(true);
	}
}

TEST(NoteRepeatInTheFirmware, AClipChangedWithAPadHeldLeavesNoNoteWithRepeatOff) {
	if (ready) {
		changeClipWithAPadHeld(false);
	}
}


// The same kit, at the zoom of one pad a drum, Repeat off: a drum struck at 100 plays at 100 (the drums layout's own
// velocity for it), not the kit's default.
TEST(NoteRepeatInTheFirmware, WithRepeatOffAKitsDrumPlaysAtItsStruckVelocity) {
	if (!ready) {
		return;
	}
	Song* const booted = currentSong;
	{
		Instruments world;
		AudioEngine::audioRoutineLocked = false;
		currentSong->setCurrentClip(world.kit_clip);
		setRootUILowLevel(&deluge::gui::keyboardScreen);
		getCurrentUI()->opened();
		world.kit_clip->keyboardState.drums.zoom_level = 0; // A pad a drum
		note_repeat::poll();
		link->pump();
		send({0x90, 36, 100});
		CHECK(world.drum->auditioned);
		auto const& pressed = deluge::gui::ui::keyboard::keyboard_layout_velocity_drums.getNotesState();
		CHECK_EQUAL(1, pressed.count);
		CHECK(world.kit->defaultVelocity != 100);
		CHECK_EQUAL(100, pressed.notes[0].velocity);
		send({0x80, 36, 0});
		CHECK_FALSE(world.drum->auditioned);
		CHECK_EQUAL(0, padsDown());
		note_repeat::uninstall();
		setRootUILowLevel(&instrumentClipView);
	}
	currentSong = booted;
}
