// A song just loaded into the song view has no current clip until one is opened, and the arranger's automation view is a
// press of Clip away (engine patch 0026). And a track added in the arranger has no active clip until one is made on it,
// while a keyboard may play (engine patch 0032). And a clip made by a pad in the song view may be gone, or scrolled off the
// screen, when the pad is let go (engine patch 0033). And a keyboard may play a track of a song with no current clip (engine
// patch 0034).
#include "sampled_song.h"
#include "gui/views/arranger_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "instruments.h"
#include "model/settings/runtime_feature_settings.h"
#include "serial_test_peer.h"
#include <array>

using namespace sampled_song;

TEST_GROUP(NoCurrentClip){};

TEST(NoCurrentClip, ClipInTheArrangerOpensItsAutomation) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadSong(SongFile().audioClip(putWav("NOCLIP", 0.5, sine(300)), 0, 22050, 192));
	currentSong->setCurrentClip(nullptr);
	changeRootUI(&arrangerView);
	host_main::run(0.1);
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	serial_test_peer::press(pic, static_cast<uint8_t>(deluge::hid::button::CLIP_VIEW));
	serial_test_peer::release(pic, static_cast<uint8_t>(deluge::hid::button::CLIP_VIEW));
	host_main::run(0.2); // its screen drawn
	POINTERS_EQUAL(&automationView, getRootUI());
	automationView.onArrangerView = false;
	changeRootUI(&sessionView);
	host_main::run(0.1);
}

// Every note received is offered to every track, whatever channel it is on.
TEST(NoCurrentClip, ATrackWithNoClipIsOfferedANote) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	mountTheCard();
	Song* const booted = currentSong;
	AudioEngine::audioRoutineLocked = true;
	{
		Instruments world;
		world.synth->setActiveClip(nullptr, PgmChangeSend::NEVER);
		POINTERS_EQUAL(nullptr, world.synth->getActiveClip());
		bool thru = false;
		for (int channel = 0; channel < 16; channel++) {
			playbackHandler.noteMessageReceived(world.cable, true, channel, 60, 100, &thru);
			playbackHandler.noteMessageReceived(world.cable, false, channel, 60, 64, &thru);
		}
		CHECK_FALSE(world.synth->hasActiveVoices());
	}
	currentSong = booted;
	AudioEngine::audioRoutineLocked = false;
}

TEST(NoCurrentClip, TheClipAPadMadeIsGoneWhenThePadIsLetGo) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadSong(SongFile().audioClip(putWav("NOCLIP", 0.5, sine(300)), 0, 22050, 192));
	changeRootUI(&sessionView);
	host_main::run(0.1);
	int const clips = currentSong->sessionClips.getNumElements();
	int const row = clips - currentSong->songViewYScroll; // the first empty one
	sessionView.padAction(3, row, 127);
	LONGS_EQUAL(clips + 1, currentSong->sessionClips.getNumElements());
	LONGS_EQUAL(UI_MODE_CLIP_PRESSED_IN_SONG_VIEW, currentUIMode);
	AudioEngine::audioSampleTimer += kSampleRate; // held for a second: no tap, which would open the clip
	int const scroll = currentSong->songViewYScroll;
	currentSong->songViewYScroll = scroll + 2 * kDisplayHeight;
	sessionView.padAction(3, row, 0);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	currentSong->songViewYScroll = scroll;
	host_main::run(0.1);
}

// With incoming notes highlighted on the keyboard screen, each one is asked whether its track's clip is the current one.
TEST(NoCurrentClip, ANoteIsPlayedOnTheTracksOfASongWithNone) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	mountTheCard();
	Song* const booted = currentSong;
	AudioEngine::audioRoutineLocked = true;
	{
		Instruments world;
		std::array<InstrumentClip*, 3> const clips{world.synth_clip, world.addMidiClip(), world.addCvClip()};
		currentSong->setCurrentClip(nullptr);
		POINTERS_EQUAL(nullptr, getCurrentInstrumentClip());
		POINTERS_EQUAL(nullptr, getCurrentAudioClip());
		auto const highlight = RuntimeFeatureSettingType::HighlightIncomingNotes;
		uint32_t const was = runtimeFeatureSettings.get(highlight);
		runtimeFeatureSettings.set(highlight, RuntimeFeatureStateToggle::On);
		alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
		for (InstrumentClip* const clip : clips) {
			auto* const track = static_cast<MelodicInstrument*>(clip->output);
			for (bool const on : {true, false}) {
				auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip);
				track->receivedNote(stack, world.cable, on, 0, MIDIMatchType::CHANNEL, 60, 100, false, nullptr);
				CHECK_EQUAL(on, track->notesAuditioned.contains(60)); // it was played, and let go
			}
		}
		runtimeFeatureSettings.set(highlight, was);
		world.synth->killAllVoices(); // as before the firmware lets a song go
	}
	currentSong = booted;
	AudioEngine::audioRoutineLocked = false;
}
