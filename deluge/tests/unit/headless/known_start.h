// What each of HeadlessTests' tests starts from. They share one running firmware, so what one leaves behind the next finds:
// a clip view still open, say, on a song the next puts another in place of. Put right here before each test, so that they
// pass in any order (-s<seed>, -b).
#pragma once
#include "CppUTest/TestPlugin.h"
#include "OSLikeStuff/timers_interrupts/timers_interrupts.h"
#include "definitions.h"
#include "drivers/pic/pic.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "hid/display/display.h"
#include "io/midi/midi_engine.h"
#include "model/action/action_logger.h"
#include "model/instrument/kit.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "serial_ports.h"
#include "storage/storage_manager.h"
#include "util/misc.h"
#include <array>
#include <cstdint>
#include <utility>

extern "C" {
#include "drivers/ssi/ssi.h"
}

extern Song* currentSong;
void readButtonsAndPadsOnce(); // The buttons-and-pads task (deluge.cpp's registerTasks())
namespace AudioEngine {        // audio_engine.cpp's own, which its header doesn't declare
void renderAudio(size_t numSamples);
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> renderingMemory;
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
extern volatile int voices_started_this_render;
extern bool reverbRunning;
} // namespace AudioEngine

class KnownStart final : public TestPlugin {
public:
	KnownStart() : TestPlugin("Known start") {}
	void preTestAction(UtestShell& /*test*/, TestResult& /*result*/) override { begin(); }
	/// What a test starts from, put right.
	static void begin() {
		if (currentSong == nullptr) {
			return; // not started yet (bootOnce())
		}
		letGoOfThePanel();
		// Stopped, with Record off and no launch armed
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		playbackHandler.recording = RecordingMode::OFF;
		currentPlaybackMode = &session;
		session.cancelAllLaunchScheduling();
		letGoOfRecordings();
		actionLogger.deleteAllLogs(); // nothing to undo
		activeDeserializer = &smDeserializer; // for XML, as at start-up: a JSON song loaded leaves its own
		sendWaitingMidi();
		openTheSongView();
		ringOut();
		haveTimeForVoices();
	}

private:
	/// Nothing is held, and no release half read: a plug taken out between a release's two bytes leaves the firmware taking
	/// the next press for a release.
	static void letGoOfThePanel() {
		serial_ports::Plug pic(serial_ports::Item::pic);
		std::array<uint8_t, 3> const letGo{util::to_underlying(PIC::Response::NEXT_PAD_OFF), deluge::hid::button::BACK,
		                                   util::to_underlying(PIC::Response::NO_PRESSES_HAPPENING)};
		pic.exchange(letGo, {});
		for (size_t i = 0; i < letGo.size(); i++) {
			readButtonsAndPadsOnce();
		}
	}
	/// A recording that has ended is written to the card, a cluster a call, and let go of.
	static void letGoOfRecordings() {
		for (int calls = 0; calls < 100000 && AudioEngine::firstRecorder != nullptr; calls++) {
			AudioEngine::slowRoutine();
		}
	}
	/// To nobody. With no port to send it to, MIDI waits in the engine's queue: the first port that a test plugs in would get
	/// it. And over 64 s later, half the system's count of ticks, it would be still to come, and hold up all after it.
	static void sendWaitingMidi() {
		CriticalSectionGuard const guard;
		midiEngine.flushAllQueuedMIDI(guard);
	}
	/// As after a song is loaded: a clip view draws the current clip while the card is read, and a test's own song
	/// (Instruments) has none.
	static void openTheSongView() {
		currentUIMode = UI_MODE_NONE;
		changeRootUI(&sessionView);
		display->cancelPopup(); // with a value already shown, the first turn changes it
		// The gold knobs on nothing, as with no song yet: left on a clip, or on the song that a test puts its own in place
		// of, they would be asked for the track of a clip that is none.
		view.setActiveModControllableTimelineCounter(nullptr);
		PIC::flush(); // to nobody: what is written and not sent counts in the next plug's buffer
	}
	/// No voice sounds, and what the song's and the master's effects still had has rung out.
	static void ringOut() {
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
		emptyTheEchoes();
		bool silent = false;
		for (int block = 0; block < 30 * kSampleRate / 128 && !silent; block++) {
			AudioEngine::renderAudio(128);
			silent = true;
			for (int i = 0; i < 128; i++) {
				silent = silent && AudioEngine::renderingMemory[i].l == 0 && AudioEngine::renderingMemory[i].r == 0;
			}
		}
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd; // to no codec
	}
	/// Nothing is left in the reverb or in any delay. A reverb runs until 12 s of the sample clock after what was last sent to
	/// it, and the renders here don't move that: its tail ends as a small number for ever, so no wait ends it. A delay with
	/// a lot of feedback never ends either, and between two echoes it is silent.
	static void emptyTheEchoes() {
		AudioEngine::reverb.clear();
		AudioEngine::reverbRunning = false;
		AudioEngine::timeThereWasLastSomeReverb = AudioEngine::audioSampleTimer - 12 * kSampleRate;
		currentSong->globalEffectable.delay.discardBuffers();
		for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
			if (output->type == OutputType::KIT) {
				for (Drum* drum = static_cast<Kit*>(output)->firstDrum; drum != nullptr; drum = drum->next) {
					if (drum->type == DrumType::SOUND) {
						static_cast<SoundDrum*>(drum)->delay.discardBuffers();
					}
				}
			}
			if (output->type != OutputType::MIDI_OUT && output->type != OutputType::CV) {
				static_cast<ModControllableAudio*>(output->toModControllable())->delay.discardBuffers();
			}
		}
	}
	/// The engine reckons that it has the time to start a voice, and to render those that sound. It goes by how full the
	/// codec's ring is, which a card that stopped may leave nearly empty, and by what the last renders took, which the
	/// machine may have held up. If it has no time, a note waits for the audio routine's next render, and a test that
	/// renders by itself never hears it; in one with a card playing, held notes are culled. (What starting a voice takes,
	/// which it goes by too, is known_start.cpp's.)
	static void haveTimeForVoices() {
		uint32_t const full = reinterpret_cast<uint32_t>(getTxBufferCurrentPlace());
		uint32_t const start = reinterpret_cast<uint32_t>(getTxBufferStart());
		uint32_t const period = 32 * NUM_MONO_OUTPUT_CHANNELS * sizeof(int32_t);
		uint32_t const aPeriodLacking = full >= start + period ? full - period : full + kRingBytes - period;
		bool const locked = std::exchange(AudioEngine::audioRoutineLocked, false);
		// Asked with room for a period, as a card leaves the ring: with none, the next render is of nothing and costs nothing,
		// whatever the last ones took
		AudioEngine::i2sTXBufferPos = aPeriodLacking;
		if (AudioEngine::wouldRefuseVoiceStart()) {
			// Renders with nothing to play. Each weighs a sixteenth in the average, so of the slow ones nothing is left:
			// a little of them is enough to spoil what the engine makes of renders of other lengths
			for (int renders = 0; renders < 200; renders++) {
				AudioEngine::i2sTXBufferPos = aPeriodLacking;
				AudioEngine::routine();
				AudioEngine::voices_started_this_render = 0;
			}
		}
		AudioEngine::i2sTXBufferPos = full;
		AudioEngine::cpuDireness = 0; // which would fall by itself, 1 in an eighth of a second
		AudioEngine::audioRoutineLocked = locked;
		AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
	}
	static constexpr uint32_t kRingBytes = SSI_TX_BUFFER_NUM_SAMPLES * NUM_MONO_OUTPUT_CHANNELS * sizeof(int32_t);
};
