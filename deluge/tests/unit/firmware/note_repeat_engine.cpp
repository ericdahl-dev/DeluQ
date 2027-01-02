#include "note_repeat_engine.h"
#include "definitions_cxx.hpp"
#include "extern.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "hid/buttons.h"
#include "hid/display/screensaver.h"
#include "hid/matrix/matrix_driver.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/output.h"
#include "model/song/song.h"
#include "no_card_timer.h"
#include "note_repeat.h"
#include "pic_pads.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "scheduler_api.h"
#include "serial_ports.h"
#include "song_loads.h"
#include "storage/flash_storage.h"
#include <algorithm>

namespace note_repeat {
namespace {

void (*pressHook)() = nullptr; // setPressHook()'s

class FirmwarePort : public Port {
public:
	Moment now() override {
		freeTicks_ += double(uint32_t(no_card_timer::rendered() - lastSample_)) / currentSong->getTimePerTimerTickFloat();
		lastSample_ = no_card_timer::rendered();
		bool const playing = playbackHandler.isEitherClockActive();
		bool const noteView = inNoteView();
		if (noteView) {
			clip_ = getCurrentClip();
		}
		int64_t const tick = playing ? playbackHandler.getActualSwungTickCount() : int64_t(freeTicks_);
		return {.noteView = noteView,
		        .mayRepeat = mayRepeat(),
		        .playing = playing,
		        .tick = tick,
		        .ticksPerQuarter = int32_t(currentSong->getQuarterNoteLength()),
		        .recording = playing && playbackHandler.recording != RecordingMode::OFF,
		        .tickMicroseconds = tickMicroseconds(playing, tick)};
	}

	bool isPressed(Pad pad) override { return matrixDriver.isPadPressed(pad.x, pad.y); }

	bool picPending() override { return serial_ports::picBytesWaiting() > 0; }

	bool play(Pad pad, int velocity) override {
		if (sdRoutineLock) {
			return false;
		}
		// As deluge.cpp's readButtonsAndPads() and sendPadOrButton() have it
		deluge::hid::display::Screensaver::noteActivity();
		if (pressHook != nullptr && velocity != 0) {
			pressHook();
		}
		bool const taken =
		    matrixDriver.padAction(pad.x, pad.y, velocity) != ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
		if (velocity != 0) {
			Buttons::ignoreCurrentShiftForSticky();
		}
		return taken;
	}

	bool playRepeat(Pad pad, int velocity, int stepsPerHalfNote) override {
		int64_t const halfNote = 2 * int64_t(currentSong->getQuarterNoteLength());
		if (halfNote % stepsPerHalfNote == 0) {
			// Recorded on its own step, whatever the record quantizing (engine patch 0008). The runs fall a tick or
			// two after it at a fine resolution (384 a quarter note): there, a second pass would miss the note the
			// first one recorded, and add one beside it.
			InstrumentClip::recordQuantizeIntervalOverride = int32_t(halfNote / stepsPerHalfNote);
			bool const taken = play(pad, velocity);
			InstrumentClip::recordQuantizeIntervalOverride = 0;
			return taken;
		}
		// Only for steps that are no whole number of ticks: 1/32t in songs coarser than 96 ticks a quarter note (at
		// 24, under 2 ticks). Record quantizing whose interval the steps are no multiple of would move repeats off
		// their steps, some onto one another: those go without it.
		uint8_t const level = FlashStorage::recordQuantizeLevel;
		if (level != 0 && halfNote % (stepsPerHalfNote * recordQuantizeInterval()) != 0) {
			FlashStorage::recordQuantizeLevel = 0;
		}
		bool const taken = play(pad, velocity);
		FlashStorage::recordQuantizeLevel = level;
		return taken;
	}

	void endNotes() override {
		// Only on the clip whose notes they are: the keyboard screen works on the current one
		if (clip_ != nullptr && getCurrentClip() == clip_ && clip_->output != nullptr
		    && clip_->output->getActiveClip() != nullptr) {
			deluge::gui::keyboardScreen.exitAuditionMode();
		}
	}

private:
	/// The keyboard screen (a kit's drums layout is one of its layouts), also under the sound editor, which passes the
	/// pads on to it.
	static bool inNoteView() {
		return getRootUI() == &deluge::gui::keyboardScreen
		       && (getCurrentUI() == &deluge::gui::keyboardScreen || getCurrentUI() == &soundEditor);
	}
	/// Not while a pad is a shortcut (shift held), nor in any mode but those in which the keyboard screen plays notes:
	/// the scale button held, say, makes a pad the root note.
	static bool mayRepeat() {
		static uint32_t const kModes[] = {UI_MODE_AUDITIONING, UI_MODE_RECORD_COUNT_IN, 0};
		return !Buttons::isShiftButtonPressed() && isUIModeWithinRange(kModes);
	}

	/// How long the song's tick lasts now. Swung, a pair of steps' first half has longer ticks and its second shorter,
	/// as PlaybackHandler::getNumSwungTicksInSinceLastTimerTick() has them.
	static int32_t tickMicroseconds(bool playing, int64_t tick) {
		double samples =
		    playing ? playbackHandler.getTimePerInternalTickFloat() : currentSong->getTimePerTimerTickFloat();
		if (playing && currentSong->hasAnySwing()) {
			int64_t const half = int64_t(3) << std::max(9 - int(currentSong->swingInterval), 0);
			bool const firstHalf = (tick % (2 * half) + 2 * half) % (2 * half) < half;
			samples *= double(50 + (firstHalf ? currentSong->swingAmount : -currentSong->swingAmount)) / 50;
		}
		return int32_t(samples * 1e6 / kSampleRate);
	}

	/// In ticks, as InstrumentClip::recordNoteOn() has it.
	static int64_t recordQuantizeInterval() {
		return int64_t(currentSong->tripletsOn ? 4 : 3)
		       << (8 + currentSong->insideWorldTickMagnitude + currentSong->insideWorldTickMagnitudeOffsetFromBPM
		           - FlashStorage::recordQuantizeLevel);
	}

	Clip* clip_ = nullptr; ///< The clip Note view was last on, only compared until it is the current one again
	/// Ticks at the song's tempo as it was at each, unswung: the clock while none runs. Of what is rendered: with no sound
	/// card no voice ends, and repeats would pile up until there is one.
	double freeTicks_ = 0;
	uint32_t lastSample_ = no_card_timer::rendered();
};

FirmwarePort& port() {
	static FirmwarePort thePort;
	return thePort;
}

int8_t task = -1;

/// The task: the pads that wait on the PIC link first, since a press here waits for what is there.
void takePadsThenPoll() {
	pic_pads::poll();
	poll();
}

} // namespace

void poll() {
	static bool polling = false; // A pad played can reach the scheduler again (yield()), and so this
	// While the card routine runs the firmware takes no pads, and may have no song
	if (polling || sdRoutineLock || currentSong == nullptr) {
		return;
	}
	polling = true;
	surfaceRepeater().run(port());
	polling = false;
}

void install() {
	song_loads::forgetTooWith([] { surfaceRepeater().forgetPresses(); });
	if (task < 0) {
		// Just after the pads' own task (registerTasks(), deluge.cpp), and often enough for a repeat to fall within a tick
		// or so of its step.
		task = addRepeatingTask(&takePadsThenPoll, 10, 0.0005, 0.001, 0.002, "note repeat", RESOURCE_NONE);
	}
}

void setPressHook(void (*hook)()) {
	pressHook = hook;
}

void uninstall() {
	song_loads::forgetTooWith(nullptr);
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	surfaceRepeater().stop(port());
}

} // namespace note_repeat
