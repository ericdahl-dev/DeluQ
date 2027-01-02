// Drums of a kit that are let go, or deleted, while they are still in use: as a song is loaded while another plays (engine
// patch 0057), and as one is saved (engine patch 0058). And kits changed by their browsers and buttons (0060, 0061
// and 0064), what keeps a kit's rows as others are deleted (0065), loads that fail (0063 and 0066), and hits that wait as
// their rows are moved by hand, and the note editors open as a song loads (0081).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "deluq_instance.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/menus.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/views/arranger_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "hid/matrix/pad.h"
#include "extern.h"
#include "host_audio.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_engine.h"
#include "model/action/action_logger.h"
#include "model/clip/deferred_note_ons.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/drum/midi_drum.h"
#include "model/instrument/kit.h"
#include "model/note/note_row.h"
#include "model/settings/runtime_feature_settings.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "serial_test_peer.h"
#include "timers_interrupts/timers_interrupts.h"
#include <algorithm>
#include <array>
#include <cstring>

using namespace sampled_song;

namespace {
/// A synth that plays, and a kit of drums, usually with its clip off. The hats play two sustained notes in choke mode.
std::string withAKit(bool lasting, int howMany, bool hats = false) {
	std::string text = SongFile(200).synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}, {96, 90}})).text();
	std::string drums;
	std::string rows;
	for (int i = 0; i < howMany; i++) {
		std::string const n = std::to_string(i);
		drums += "<sound name=\"DRUM" + n + "\" polyphonic=\"" + (hats ? "choke" : "poly")
		         + "\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
		           "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		// The closed hat starts at tick 0, the open hat at tick 24. Both are held for 192 ticks.
		char const* const notes =
		    !hats ? "" : (i == 0 ? " noteData=\"0x00000000000000C06414\"" : " noteData=\"0x00000018000000C06414\"");
		rows += "<noteRow drumIndex=\"" + n + "\"" + notes
		        + ">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" "
		          "lpfFrequency=\"0x7FFFFFFF\">\n<envelope1 attack=\"0x80000000\" decay=\"0x90000000\" sustain=\""
		        + (lasting ? "0x7FFFFFFF" : "0x80000000") + "\" release=\"0x80000000\" />\n</soundParams>\n</noteRow>\n";
	}
	std::string const kit = "<kit presetName=\"TWO\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                        + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n";
	std::string const clip =
	    "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"TWO\" instrumentPresetFolder=\"KITS\" "
	    "isPlaying=\"" + std::to_string(hats) + "\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n"
	    "<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	    + rows + "</noteRows>\n</instrumentClip>\n";
	text.insert(text.find("</instruments>"), kit);
	text.insert(text.find("</sessionClips>"), clip);
	return text;
}

Kit* loadHats() {
	mountTheCard();
	std::string const text = withAKit(true, 2, true);
	writeCardFile("SONGS/CHOKEHATS.XML", text.data(), text.size());
	loadSong("SONGS/CHOKEHATS.XML");
	f_unlink("SONGS/CHOKEHATS.XML");
	auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(1));
	CHECK(clip->output->type == OutputType::KIT);
	clip->arpSettings.mode = ArpMode::OFF;
	return static_cast<Kit*>(clip->output);
}

/// That song, playing, with the kit's clip up.
class KitUp {
public:
	explicit KitUp(bool lasting, int howMany = 2, char const* path = "SONGS/KITSWAP.XML") {
		mountTheCard();
		std::string const text = withAKit(lasting, howMany);
		writeCardFile(path, text.data(), text.size());
		loadSong(path);
		clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(1));
		CHECK(clip->output->type == OutputType::KIT);
		kit = static_cast<Kit*>(clip->output);
		currentSong->setCurrentClip(clip);
		changeRootUI(&instrumentClipView);
		CHECK(host_audio::start("null"));
		playbackHandler.setupPlaybackUsingInternalClock();
		run(20);
	}
	void run(int hundredths) {
		for (int i = 0; i < hundredths; i++) {
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC);
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	}
	/// The audition pad of a row on the screen, pressed or let go by hand: it waits in the port to be read
	void auditionPad(int y, bool on) {
		uint8_t const byte = Pad(kDisplayWidth + 1, y).toChar();
		on ? serial_test_peer::press(pic_, byte) : serial_test_peer::release(pic_, byte);
	}
	void button(deluge::hid::Button which, bool on) {
		on ? serial_test_peer::press(pic_, which) : serial_test_peer::release(pic_, which);
	}
	void midiNote(Output* output, bool on, int channel, int note) {
		bool thru = false;
		auto* stack = setupModelStackWithSong(memory_.data(), currentSong)->addTimelineCounter(output->getActiveClip());
		output->offerReceivedNote(stack, MIDIDeviceManager::dinMIDIPorts, on, channel, note, on ? 100 : 64, false, &thru);
	}
	void letGoOfAll() {
		std::memset(instrumentClipView.auditionPadIsPressed, 0, sizeof(instrumentClipView.auditionPadIsPressed));
		kit->stopAnyAuditioning(setupModelStackWithSong(memory_.data(), currentSong));
	}
	Kit* kit = nullptr;
	InstrumentClip* clip = nullptr;

private:
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory_{};
	serial_ports::Plug pic_{serial_ports::Item::pic};
};

/// A hit of this row, due in a render that has started all the voices it may: it waits for the next.
void aHitWaits(InstrumentClip* clip, int index) {
	POINTERS_EQUAL(clip, clip->output->getActiveClip());
	for (int i = 0; i < 100 && !AudioEngine::wouldRefuseVoiceStart(); i++) {
		AudioEngine::voiceStarted(0);
	}
	CHECK(AudioEngine::wouldRefuseVoiceStart());
	PendingNoteOn hit{};
	hit.noteRow = clip->noteRows.getElement(index);
	hit.noteRowId = clip->getNoteRowId(hit.noteRow, index);
	hit.velocity = 100;
	CHECK(DeferredNoteOns::tryDefer(clip, hit));
}
bool isHeard(KitUp& up, Sound* sound) {
	bool heard = sound->hasActiveVoices();
	for (int i = 0; i < 20 && !heard; i++) {
		up.run(1);
		heard = sound->hasActiveVoices();
	}
	sound->killAllVoices();
	return heard;
}
/// The kit's drum of this number, from the first.
SoundDrum* drumOf(Kit* kit, int number) {
	Drum* drum = kit->firstDrum;
	for (int i = 0; i < number; i++) {
		drum = drum->next;
	}
	return static_cast<SoundDrum*>(drum);
}
} // namespace

TEST_GROUP(KitSongSwap) {
	void teardown() override {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		instrumentClipView.forgetAuditionPads(); // one left held keeps the next tests' views auditioning
		host_audio::stop();
	}
};

TEST(KitSongSwap, ARowArpPulseChokesTheOtherHat) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	Kit* const kit = loadHats();
	auto* const closed = static_cast<SoundDrum*>(kit->firstDrum);
	auto* const open = static_cast<SoundDrum*>(closed->next);
	closed->arpSettings.mode = ArpMode::ARP;
	closed->arpSettings.preset = ArpPreset::UP;
	closed->arpSettings.numOctaves = 1;
	closed->arpSettings.syncLevel = SYNC_LEVEL_16TH; // every 48 ticks at this song's resolution
	Playing song;
	song.render(0.10); // the open hat starts between pulses, at 0.075 s
	CHECK(open->hasActiveVoices());
	song.render(0.08); // the closed hat's pulse at 0.15 s, not a new input note
	CHECK(closed->hasActiveVoices());
	CHECK_FALSE(open->hasActiveVoices());
}

TEST(KitSongSwap, AChokeInArrangerAutomationNeedsNoCurrentClip) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	Kit* const kit = loadHats();
	auto* const closed = static_cast<SoundDrum*>(kit->firstDrum);
	auto* const open = static_cast<SoundDrum*>(closed->next);
	Playing song; // start in Session, then leave its clips playing underneath
	song.render(0.04);
	CHECK(closed->hasActiveVoices());
	currentSong->setCurrentClip(nullptr);
	changeRootUI(&arrangerView);
	arrangerView.buttonAction(deluge::hid::button::CLIP_VIEW, true, false);
	arrangerView.buttonAction(deluge::hid::button::CLIP_VIEW, false, false);
	POINTERS_EQUAL(&automationView, getRootUI());
	CHECK(automationView.onArrangerView);
	POINTERS_EQUAL(nullptr, getCurrentClip());
	song.render(0.06); // the open hat strikes and chokes the closed one while this view is open
	automationView.onArrangerView = false;
	changeRootUI(&sessionView);
	CHECK(open->hasActiveVoices());
	CHECK_FALSE(closed->hasActiveVoices());
}

// Two strikes of the group that both wait for a voice, as with the engine short of time: the later one is heard, the first
// choked, whichever way they came.
TEST(KitSongSwap, OfTwoStrikesThatWaitTheLaterOneIsHeard) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	Kit* const kit = loadHats();
	auto* const closed = static_cast<SoundDrum*>(kit->firstDrum);
	auto* const open = static_cast<SoundDrum*>(closed->next);
	Playing song;
	song.render(0.005);
	closed->killAllVoices();
	open->killAllVoices();
	for (int i = 0; i < 100 && !AudioEngine::wouldRefuseVoiceStart(); i++) {
		AudioEngine::voiceStarted(0);
	}
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* const clip = static_cast<InstrumentClip*>(kit->getActiveClip());
	for (SoundDrum* const drum : {closed, open}) {
		AudioEngine::voiceStarted(0);
		CHECK(AudioEngine::wouldRefuseVoiceStart());
		auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip);
		NoteRow* const row = clip->getNoteRowForDrum(drum);
		drum->noteOn(stack->addNoteRow(0, row)->addOtherTwoThings(drum, &row->paramManager), 100, zeroMPEValues);
	}
	song.render(0.01);
	CHECK(open->hasActiveVoices());
	CHECK_FALSE(closed->hasActiveVoices());
}

// To make room for the song that loads, what won't sound any more of the one that plays is deleted, a kit's rows among it,
// but not its drums; which are let go as the songs swap. Two pads held: the second's drum is the one the gold knobs turn, which is kept with its row; the first's isn't.
TEST(KitSongSwap, ADrumHeldThatHasDiedAwayIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false);
	auto* const drum = static_cast<SoundDrum*>(up.kit->firstDrum);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127); // their audition pads, held to the end
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 127);
	CHECK(drum->auditioned);
	POINTERS_EQUAL(drum->next, up.kit->selectedDrum);
	for (int i = 0; i < 1500 && !drum->skippingRendering; i++) {
		up.run(1);
	}
	CHECK(drum->skippingRendering); // it has died away
	CHECK(drum->auditioned);
	CHECK(playbackHandler.isEitherClockActive());
	std::string const next = SongFile(200).synth("type=\"sine\"", "", SongFile::row(62, {{0, 90}})).text();
	writeCardFile("SONGS/NEXT.XML", next.data(), next.size());
	loadSong("SONGS/NEXT.XML"); // and returns once it plays
	STRCMP_EQUAL("NEXT", currentSong->name.get());
	up.run(5);
	changeRootUI(&sessionView);
}

// A drum that sounds, and its row deleted: it is no more heard, but stayed on the kit's list of drums to render. The song
// saved deletes it, as no clip has it (engine patch 0058).
TEST(KitSongSwap, ASaveDeletesADrumWhoseRowWentWhileItSounded) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	Drum* const drum = up.kit->firstDrum;
	Drum* const other = drum->next;
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	up.run(5);
	CHECK(up.kit->drumsWithRenderingActive.searchExact((int32_t)drum) != -1);
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	up.clip->deleteNoteRow(setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(up.clip), 0);
	up.run(5);
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("ROWGONE");
	CHECK(saveSongUI.performSave(true));
	POINTERS_EQUAL(other, up.kit->firstDrum);
	POINTERS_EQUAL(nullptr, other->next);
	up.run(5);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
	changeRootUI(&sessionView);
}

// Deleting an empty MIDI drum row while its learned key is held sends note-off before the row goes. Saving also stops
// a drum that's still sounding with no row (engine patch 0058).
TEST(KitSongSwap, ADeletedMidiDrumSendsNoteOff) {
	if (noRealCard()) {
		return;
	}
	using namespace deluge::hid::button;
	KitUp up(true);
	playbackHandler.endPlayback();
	instrumentClipView.padAction(0, 0, 127); // this row has a note and will stay
	instrumentClipView.padAction(0, 0, 0);
	up.auditionPad(1, true);
	up.run(5);
	up.button(MIDI, true); // change the empty row to a MIDI drum
	up.button(MIDI, false);
	up.auditionPad(1, false);
	up.run(5);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	CHECK(up.clip->containsAnyNotes());
	CHECK(up.clip->isActiveOnOutput());
	Drum* const assigned = up.clip->noteRows.getElement(1)->drum;
	CHECK(assigned && assigned->type == DrumType::MIDI);
	auto* const drum = static_cast<MIDIDrum*>(assigned);
	drum->channel = 4;
	drum->note = 63;
	drum->midiInput.cable = &MIDIDeviceManager::dinMIDIPorts; // as learning it does: with none, no note is the drum's
	drum->midiInput.channelOrZone = 3;
	drum->midiInput.noteOrCC = 60;
	serial_ports::Plug midi(serial_ports::Item::midi);
	auto const drainMidi = [&midi](std::array<uint8_t, 3> const& message) {
		{
			CriticalSectionGuard guard;
			midiEngine.flushAllQueuedMIDI(guard);
		}
		std::array<uint8_t, 256> sent{};
		auto const end = sent.begin() + midi.exchange({}, sent).drained;
		return std::search(sent.begin(), end, message.begin(), message.end()) != end;
	};
	{ // What the tests before sent, with nothing plugged in to take it, is still in the port, and first
		CriticalSectionGuard guard;
		midiEngine.flushAllQueuedMIDI(guard);
	}
	for (std::array<uint8_t, 256> old{}; midi.exchange({}, old).drained != 0;) {}
	std::array<uint8_t, 3> const noteOn{0x94, 63, 100};
	std::array<uint8_t, 3> const noteOff{0x84, 63, kDefaultNoteOffVelocity};
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(up.clip);
	up.kit->offerReceivedNote(stack, MIDIDeviceManager::dinMIDIPorts, true, 3, 60, 100, false, nullptr);
	CHECK(drum->auditioned && drum->hasActiveVoices());
	CHECK(drainMidi(noteOn));

	auto const setting = RuntimeFeatureSettingType::DeleteUnusedKitRows;
	auto const was = runtimeFeatureSettings.get(setting);
	runtimeFeatureSettings.set(setting, RuntimeFeatureStateToggle::On);
	for (auto const button : {KIT, SHIFT, SAVE}) { // Kit first; Shift + Kit would create a new kit
		up.button(button, true);
	}
	up.run(5);
	for (auto const button : {SAVE, SHIFT, KIT}) {
		up.button(button, false);
	}
	up.run(5);
	runtimeFeatureSettings.set(setting, was);
	LONGS_EQUAL(1, up.clip->noteRows.getNumElements());
	CHECK_FALSE(drum->auditioned || drum->hasActiveVoices());
	CHECK(drainMidi(noteOff));
	up.kit->offerReceivedNote(stack, MIDIDeviceManager::dinMIDIPorts, false, 3, 60, 64, false, nullptr);
	CHECK_FALSE(drainMidi(noteOff));

	// Exercise the save fallback separately: start the now-unassigned drum without a row.
	drum->noteOn(nullptr, 100, zeroMPEValues);
	CHECK(drainMidi(noteOn));
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("ROWMIDIGONE");
	CHECK(saveSongUI.performSave(true));
	CHECK(drainMidi(noteOff));
	POINTERS_EQUAL(up.clip->noteRows.getElement(0)->drum, up.kit->firstDrum);
	POINTERS_EQUAL(nullptr, up.kit->firstDrum->next);
	changeRootUI(&sessionView);
}

// The presets opened for a kit whose clip is off, the next one tried, then its own again, and Back: it went to put the
// preset it had come from into the song, which was there already, and the firmware froze, i009 (engine patch 0060).
TEST(KitSongSwap, BackOutOfThePresetsOnTheOneTheyWereOpenedOn) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false);
	std::string const preset =
	    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<kit firmwareVersion=\"c1.4.0\" "
	    "earliestCompatibleFirmware=\"4.1.0-alpha\">\n<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n"
	    "</defaultParams>\n<soundSources>\n<sound name=\"DRUM0\" polyphonic=\"poly\" "
	    "voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n"
	    "<osc2 type=\"sine\" />\n<defaultParams oscAVolume=\"0x7FFFFFFF\" volume=\"0x4CCCCCA8\" "
	    "lpfFrequency=\"0x7FFFFFFF\">\n<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" "
	    "release=\"0x80000000\" />\n</defaultParams>\n</sound>\n</soundSources>\n</kit>\n";
	f_mkdir("KITS");
	for (char const* path : {"KITS/TWO.XML", "KITS/TWOB.XML"}) {
		writeCardFile(path, preset.data(), preset.size());
	}
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::KIT, up.kit, up.clip); // as Load and Kit do
	CHECK(openUI(&loadInstrumentPresetUI));
	up.run(20);
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
	STRCMP_EQUAL("TWO", up.clip->output->name.get());
	auto const turnUntil = [&up](int direction, char const* name) {
		for (int i = 0; i < 6 && std::strcmp(name, up.clip->output->name.get()) != 0; i++) {
			getCurrentUI()->selectEncoderAction(direction);
			up.run(20);
		}
		STRCMP_EQUAL(name, up.clip->output->name.get());
	};
	turnUntil(1, "TWOB");
	turnUntil(-1, "TWO");
	getCurrentUI()->buttonAction(deluge::hid::button::BACK, true, false);
	getCurrentUI()->buttonAction(deluge::hid::button::BACK, false, false);
	up.run(5);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	STRCMP_EQUAL("TWO", up.clip->output->name.get());
	LONGS_EQUAL(2, currentSong->getNumOutputs());
	changeRootUI(&sessionView);
}

// A copy shares the original preset. The first preview moves only the copy; the second replaces the copy's output.
// Back must put the copy back on the original output and remove the preview track (engine patch 0060).
TEST(KitSongSwap, BackAfterTwoPreviewsRestoresTheSharedPreset) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
	Clip* const original = currentSong->sessionClips.getClipAtIndex(0);
	Output* const shared = original->output;
	CHECK(shared->name.set("REVERTA") == Error::NONE);
	std::string const preset =
	    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" "
	    "earliestCompatibleFirmware=\"4.1.0-alpha\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
	    "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n"
	    "<defaultParams oscAVolume=\"0x7FFFFFFF\" volume=\"0x4CCCCCA8\" />\n</sound>\n";
	f_mkdir("SYNTHS");
	char const* const paths[] = {"SYNTHS/REVERTA.XML", "SYNTHS/REVERTB.XML", "SYNTHS/REVERTC.XML"};
	for (char const* path : paths) {
		writeCardFile(path, preset.data(), preset.size());
	}
	CHECK(host_audio::start("null"));
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	sessionView.padAction(3, 0, 127);
	sessionView.padAction(3, 1, 127);
	sessionView.padAction(3, 1, 0);
	sessionView.padAction(3, 0, 0);
	LONGS_EQUAL(2, currentSong->sessionClips.getNumElements());
	Clip* const copy = currentSong->sessionClips.getClipAtIndex(1);
	POINTERS_EQUAL(shared, copy->output);
	sessionView.padAction(3, 1, 127);
	sessionView.padAction(3, 1, 0);
	serial_ports::Plug pic{serial_ports::Item::pic};
	for (int i = 0; i < 1500 && currentUIMode != UI_MODE_NONE; i++) {
		serial_test_peer::drainAll(pic, UART_ITEM_PIC);
		serial_test_peer::drainAll(pic, UART_ITEM_PIC_PADS);
		host_main::run(0.01);
	}
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	POINTERS_EQUAL(copy, getCurrentClip());

	using namespace deluge::hid::button;
	instrumentClipView.buttonAction(LOAD, true, false);
	instrumentClipView.buttonAction(SYNTH, true, false);
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
	getCurrentUI()->buttonAction(SYNTH, false, false);
	getCurrentUI()->buttonAction(LOAD, false, false);
	POINTERS_EQUAL(shared, copy->output);
	for (char const* name : {"REVERTB", "REVERTC"}) {
		loadInstrumentPresetUI.selectEncoderAction(1);
		STRCMP_EQUAL(name, copy->output->name.get());
		POINTERS_EQUAL(shared, original->output);
		LONGS_EQUAL(2, currentSong->getNumOutputs());
	}
	getCurrentUI()->buttonAction(BACK, true, false);
	getCurrentUI()->buttonAction(BACK, false, false);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	POINTERS_EQUAL(shared, original->output);
	POINTERS_EQUAL(shared, copy->output);
	LONGS_EQUAL(1, currentSong->getNumOutputs());
	changeRootUI(&sessionView);
	for (char const* path : paths) {
		f_unlink(path);
	}
}

// A row's audition pad held, the row gone from under it, and a new sound asked for: E379, or a crash (engine patch 0061).
TEST(KitSongSwap, ANewSoundForARowThatIsGoneIsForNone) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	using namespace deluge::hid::button;
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(up.clip);
	for (auto const button : {RECORD, LOAD, SYNTH, MIDI}) {
		up.clip->yScroll = 0;
		instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
		LONGS_EQUAL(UI_MODE_AUDITIONING, currentUIMode);
		up.clip->yScroll = 5; // past both rows
		if (button == RECORD) {
			// Record uses the model-stack lookup before checking whether the row exists.
			auto const* const missing = up.clip->getNoteRowOnScreen(0, stack);
			POINTERS_EQUAL(nullptr, missing->getNoteRowAllowNull());
			LONGS_EQUAL(0, missing->noteRowId);
		}
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
		up.clip->yScroll = 0;
		instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
		up.run(5);
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	}
	// Shift and SYNTH too, which ask for a new synth from a list.
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	up.clip->yScroll = 5;
	up.button(SHIFT, true);
	up.button(SYNTH, true);
	up.button(SYNTH, false);
	up.button(SHIFT, false);
	up.run(5);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	up.clip->yScroll = 0;
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
	up.run(5);
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	LONGS_EQUAL(2, up.clip->noteRows.getNumElements());
	changeRootUI(&sessionView);
}

// A drum held on a row that is deleted, with its parameters, while its kit plays another clip, without one for it: let go,
// there was nothing to let it go with, E312 (engine patch 0057).
TEST(KitSongSwap, ADrumHeldWithNoRowLeftIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	auto* const drum = static_cast<SoundDrum*>(up.kit->firstDrum);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	up.run(5);
	CHECK(drum->auditioned);
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	ModelStack* const song = setupModelStackWithSong(memory.data(), currentSong);
	up.clip->deleteNoteRow(song->addTimelineCounter(up.clip), 0);
	currentSong->deleteBackedUpParamManagersForModControllable(drum); // as Song::deleteSoundsWhichWontSound() does, with clips
	drum->auditioned = true;
	currentSong->stopAllAuditioning(); // as when the songs swap
	CHECK_FALSE(drum->auditioned);
	CHECK(drum->skippingRendering);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
	up.run(5);
	changeRootUI(&sessionView);
}

// A row's audition pad held, the row gone from under it, and the pad let go: the panel stayed in audition mode with
// nothing held, and the drum sounded on (engine patch 0064).
TEST(KitSongSwap, APadLetGoAfterItsRowIsGoneIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	Drum* const drum = up.kit->firstDrum;
	for (RootUI* const view : {static_cast<RootUI*>(&instrumentClipView), static_cast<RootUI*>(&automationView)}) {
		automationView.onArrangerView = false;
		up.clip->yScroll = 0;
		changeRootUI(view);
		up.run(5);
		getCurrentUI()->padAction(kDisplayWidth + 1, 0, 127);
		up.run(5);
		LONGS_EQUAL(UI_MODE_AUDITIONING, currentUIMode);
		CHECK(drum->auditioned);
		up.clip->yScroll = 5; // past both rows, as an undo or another clip would have it
		getCurrentUI()->padAction(kDisplayWidth + 1, 0, 0);
		up.run(5);
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		LONGS_EQUAL(0, instrumentClipView.getNumNoteRowsAuditioning());
		CHECK_FALSE(drum->auditioned);
	}
	up.clip->yScroll = 0;
	changeRootUI(&sessionView);
}

// A pad held where there is no row yet, SYNTH pressed to give it one, and the pad let go while the browser of the presets
// opens: it was pressed again after that, with nobody to let it go (engine patch 0064).
TEST(KitSongSwap, APadLetGoAsThePresetsOpenIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	f_mkdir("SYNTHS");
	std::string const preset =
	    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" "
	    "earliestCompatibleFirmware=\"4.1.0-alpha\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
	    "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
	writeCardFile("SYNTHS/HELD.XML", preset.data(), preset.size());
	up.auditionPad(2, true);
	up.run(5);
	LONGS_EQUAL(UI_MODE_ADDING_DRUM_NOTEROW, currentUIMode);
	up.button(deluge::hid::button::SYNTH, true);
	up.auditionPad(2, false); // read after the button: while what it began goes on
	up.button(deluge::hid::button::SYNTH, false);
	up.run(50);
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
	LONGS_EQUAL(3, up.clip->noteRows.getNumElements());
	LONGS_EQUAL(0, instrumentClipView.getNumNoteRowsAuditioning());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	for (Drum* drum = up.kit->firstDrum; drum != nullptr; drum = drum->next) {
		CHECK_FALSE(drum->auditioned);
	}
	changeRootUI(&sessionView);
}

// The same, with a preset that can't be loaded, and the pad let go after: the browser kept that from the view.
TEST(KitSongSwap, APadLetGoAfterAPresetFailedToLoadIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	f_mkdir("SYNTHS");
	std::string const broken = "not a preset";
	writeCardFile("SYNTHS/000.XML", broken.data(), broken.size()); // the first in the folder, so tried as it opens
	up.auditionPad(2, true);
	up.run(5);
	up.button(deluge::hid::button::SYNTH, true);
	up.button(deluge::hid::button::SYNTH, false);
	up.run(50);
	f_unlink("SYNTHS/000.XML");
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
	POINTERS_EQUAL(nullptr, up.clip->noteRows.getElement(2)->drum); // it did fail
	LONGS_EQUAL(1, instrumentClipView.getNumNoteRowsAuditioning());
	up.auditionPad(2, false);
	up.run(5);
	LONGS_EQUAL(0, instrumentClipView.getNumNoteRowsAuditioning());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	changeRootUI(&sessionView);
}

// As another song loads, the rows that won't sound are deleted, but for the one the gold knobs turn, which moves in memory
// as those above it go. The knobs, and the menus, turned what was left where it had been (engine patch 0065).
TEST(KitSongSwap, TheGoldKnobsKeepTheirRowAsTheOthersGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false, 6);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 127); // the second one's audition pad selects its drum
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 0);
	up.run(2);
	Drum* const drum = up.kit->firstDrum->next;
	POINTERS_EQUAL(drum, up.kit->selectedDrum);
	auto& knobs = view.activeModControllableModelStack;
	POINTERS_EQUAL(static_cast<SoundDrum*>(drum), knobs.modControllable);
	LONGS_EQUAL(6, up.clip->noteRows.getNumElements());
	CHECK(soundEditor.setup(up.clip)); // and the menus are open on it, as a load begun by MIDI doesn't mind
	CHECK(openUI(&soundEditor));
	POINTERS_EQUAL(&up.clip->noteRows.getElement(1)->paramManager, soundEditor.currentParamManager);
	NoteRow const* const before = up.clip->noteRows.getElement(1);
	currentSong->deleteSoundsWhichWontSound(); // what a load begins with, while a song plays
	LONGS_EQUAL(1, up.clip->noteRows.getNumElements());
	NoteRow* const row = up.clip->noteRows.getElement(0);
	POINTERS_EQUAL(drum, row->drum);
	CHECK(row != before); // it did move
	view.modEncoderAction(1, 1);
	POINTERS_EQUAL(row, knobs.getNoteRowAllowNull());
	POINTERS_EQUAL(&row->paramManager, knobs.paramManager);
	LONGS_EQUAL(0, knobs.noteRowId);
	POINTERS_EQUAL(&row->paramManager, soundEditor.currentParamManager);
	changeRootUI(&sessionView);
}

// A song that can't be loaded while another plays, as one with a clip on a track it hasn't got: no UI was open any more, and
// the next Back crashed (engine patch 0063). Files cut off don't come this far (engine patch 0080; cut_song_tests.cpp).
TEST(KitSongSwap, ASongThatCannotBeLoadedLeavesTheOtherItsView) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false);
	std::string astray = SongFile().audioClip("", 0, 0, 384).text();
	std::string const track = "trackName=\"AUDIO1\"";
	astray.replace(astray.find(track), track.size(), "trackName=\"NOBODY\"");
	writeCardFile("SONGS/BROKEN.XML", astray.data(), astray.size());
	Song const* const playing = currentSong;
	loadSong("SONGS/BROKEN.XML");
	up.run(5);
	POINTERS_EQUAL(playing, currentSong);
	CHECK(getRootUI() != nullptr);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	CHECK(playbackHandler.isEitherClockActive());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	for (auto const button : {deluge::hid::button::BACK, deluge::hid::button::LOAD}) { // Load opens the songs again
		getCurrentUI()->buttonAction(button, true, false);
		up.run(1);
		getCurrentUI()->buttonAction(button, false, false);
		up.run(5);
	}
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	getCurrentUI()->close();
	up.run(5);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
}

// A file that is no song, chosen while one plays: what wouldn't sound of that one was deleted, and its undo steps, before
// the file was looked at (engine patch 0063).
TEST(KitSongSwap, AFileThatIsNoSongCostsNothingOfTheOneThatPlays) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false, 6);
	Song const* const playing = currentSong;
	std::string const none = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound>\n</sound>\n";
	writeCardFile("SONGS/BROKEN.XML", none.data(), none.size());
	CHECK(actionLogger.getNewAction(ActionType::NOTE_EDIT) != nullptr);
	loadSong("SONGS/BROKEN.XML");
	up.run(5);
	POINTERS_EQUAL(playing, currentSong);
	CHECK(playbackHandler.isEitherClockActive());
	LONGS_EQUAL(6, up.clip->noteRows.getNumElements());
	CHECK(actionLogger.firstAction[BEFORE] != nullptr);
	POINTERS_EQUAL(&loadSongUI, getCurrentUI());
	loadSongUI.close();
	up.run(5);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
}

// DeluQ's own start with such a file: the blank song there was stays up, not under the file's name, nor in the browser.
TEST(KitSongSwap, AStartSongThatIsNoSongLeavesTheBlankOne) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	changeRootUI(&sessionView);
	Song const* const blank = currentSong;
	std::string const none = "not a song";
	writeCardFile("SONGS/BROKEN.XML", none.data(), none.size());
	CHECK(deluq::loadCardSong("SONGS/BROKEN.XML")); // so that DeluQ starts
	POINTERS_EQUAL(blank, currentSong);
	CHECK(currentSong->name.isEmpty());
	POINTERS_EQUAL(&sessionView, getCurrentUI());
}

static std::string songWithMissingTrack() {
	std::string text = SongFile().audioClip("", 0, 0, 384).text();
	std::string const track = "trackName=\"AUDIO1\"";
	text.replace(text.find(track), track.size(), "trackName=\"NOBODY\"");
	return text;
}

// A pad held as a song that can't be loaded takes the view from under it: the song view knew nothing of it (0063).
TEST(KitSongSwap, APadHeldIntoALoadThatFailsIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	std::string const astray = songWithMissingTrack();
	writeCardFile("SONGS/BROKEN.XML", astray.data(), astray.size());
	Drum* const drum = up.kit->firstDrum;
	up.auditionPad(0, true);
	up.run(5);
	CHECK(drum->auditioned);
	loadSong("SONGS/BROKEN.XML");
	up.run(5);
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	up.auditionPad(0, false);
	up.run(5);
	CHECK_FALSE(drum->auditioned);
	LONGS_EQUAL(0, instrumentClipView.getNumNoteRowsAuditioning());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}

// A same-view undo restores the scroll, but the held pad still belongs to the drum it started (0064).
TEST(KitSongSwap, APadReleasedAfterUndoLetsGoOfItsOwnDrum) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	Drum* const byMidi = up.kit->firstDrum;
	Drum* const byPad = byMidi->next;
	LONGS_EQUAL(0, up.clip->yScroll);
	instrumentClipView.padAction(2, 0, 127);
	instrumentClipView.padAction(2, 0, 0);
	LONGS_EQUAL(1, up.clip->noteRows.getElement(0)->notes.getNumElements());
	instrumentClipView.verticalEncoderAction(1, false);
	LONGS_EQUAL(1, up.clip->yScroll);
	byMidi->midiInput.cable = &MIDIDeviceManager::dinMIDIPorts;
	byMidi->midiInput.channelOrZone = 3;
	byMidi->midiInput.noteOrCC = 73;
	up.midiNote(up.kit, true, 3, 73);
	up.auditionPad(0, true);
	up.run(5);
	CHECK(byMidi->auditioned);
	CHECK(byPad->auditioned);
	up.button(deluge::hid::button::BACK, true);
	up.button(deluge::hid::button::BACK, false);
	up.run(5);
	LONGS_EQUAL(0, up.clip->yScroll);
	LONGS_EQUAL(0, up.clip->noteRows.getElement(0)->notes.getNumElements());
	CHECK(byPad->auditioned);
	up.auditionPad(0, false);
	up.run(5);
	CHECK_FALSE(byPad->auditioned);
	CHECK(byMidi->auditioned);
	up.midiNote(up.kit, false, 3, 73);
	CHECK_FALSE(byMidi->auditioned);
	changeRootUI(&sessionView);
}

// A pad pressed well above the last row makes a row just above that one, and lets go of that one (engine patch 0064).
TEST(KitSongSwap, APadHighAboveTheRowsLetsGoOfTheRowItMade) {
	if (noRealCard()) {
		return;
	}
	f_mkdir("SYNTHS");
	std::string const preset =
	    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" "
	    "earliestCompatibleFirmware=\"4.1.0-alpha\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
	    "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
	struct How {
		uint8_t button;
		bool atOnce; // let go as the browser opens, or once it is up
	};
	for (How const how : {How{deluge::hid::button::SYNTH, true}, How{deluge::hid::button::SYNTH, false},
	                      How{deluge::hid::button::MIDI, false}}) {
		KitUp up(true);
		writeCardFile("SYNTHS/HELD.XML", preset.data(), preset.size());
		up.auditionPad(5, true);
		up.run(5);
		LONGS_EQUAL(UI_MODE_ADDING_DRUM_NOTEROW, currentUIMode);
		up.button(how.button, true);
		if (!how.atOnce) {
			up.run(50);
			LONGS_EQUAL(1, instrumentClipView.getNumNoteRowsAuditioning());
		}
		up.auditionPad(5, false);
		up.button(how.button, false);
		up.run(50);
		LONGS_EQUAL(3, up.clip->noteRows.getNumElements());
		LONGS_EQUAL(0, instrumentClipView.getNumNoteRowsAuditioning());
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		for (Drum* drum = up.kit->firstDrum; drum != nullptr; drum = drum->next) {
			CHECK_FALSE(drum->auditioned);
		}
		changeRootUI(&sessionView);
		playbackHandler.endPlayback();
		host_audio::stop();
	}
}

// A drum held by a MIDI key sounds on as a pad whose row has gone is let go (engine patch 0064).
TEST(KitSongSwap, APadLetGoLeavesADrumThatMidiHolds) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	Drum* const byMidi = up.kit->firstDrum;
	Drum* const byPad = byMidi->next;
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(up.clip);
	up.kit->beginAuditioningforDrum(up.clip->getNoteRowForDrum(stack, byMidi), byMidi, 100, zeroMPEValues, 3);
	up.auditionPad(1, true);
	up.run(5);
	CHECK(byMidi->auditioned);
	CHECK(byPad->auditioned);
	up.clip->yScroll = 5;
	up.auditionPad(1, false);
	up.run(5);
	bool const midiHeld = byMidi->auditioned;
	bool const padHeld = byPad->auditioned;
	up.letGoOfAll();
	changeRootUI(&sessionView);
	CHECK(midiHeld);
	CHECK_FALSE(padHeld);
}

// The menus open on a drum with Affect Entire on, so the gold knobs turn the whole kit: the drum's row, without notes,
// was deleted under them (engine patch 0065).
TEST(KitSongSwap, TheMenusKeepTheirRowWhenTheGoldKnobsTurnTheKit) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false, 6);
	Drum* const drum = up.kit->firstDrum->next;
	up.kit->selectedDrum = drum;
	up.clip->affectEntire = true;
	view.setActiveModControllableTimelineCounter(up.clip);
	CHECK(soundEditor.setup(up.clip, nullptr, 0, SoundEditor::KitTarget::DRUM));
	CHECK(openUI(&soundEditor));
	POINTERS_EQUAL(&up.clip->noteRows.getElement(1)->paramManager, soundEditor.currentParamManager);
	POINTERS_EQUAL(nullptr, view.activeModControllableModelStack.getNoteRowAllowNull());
	currentSong->deleteSoundsWhichWontSound();
	LONGS_EQUAL(1, up.clip->noteRows.getNumElements());
	POINTERS_EQUAL(drum, up.clip->noteRows.getElement(0)->drum);
	POINTERS_EQUAL(&up.clip->noteRows.getElement(0)->paramManager, soundEditor.currentParamManager);
	changeRootUI(&sessionView);
}

// The kit's arpeggiator holds rows by their numbers, which change as rows below them are deleted (engine patch 0065).
TEST(KitSongSwap, TheKitsArpeggiatorFollowsItsRowsDown) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 127); // the gold knobs keep the second row
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 0);
	up.run(2);
	POINTERS_EQUAL(up.clip, up.kit->getActiveClip());
	up.clip->arpSettings.mode = ArpMode::ARP;
	ArpReturnInstruction said;
	up.kit->arpeggiator.noteOn(&up.clip->arpSettings, 1, 100, &said, MIDI_CHANNEL_NONE, zeroMPEValues);
	LONGS_EQUAL(1, up.kit->arpeggiator.notes.getNumElements());
	currentSong->deleteSoundsWhichWontSound();
	LONGS_EQUAL(1, up.clip->noteRows.getNumElements());
	LONGS_EQUAL(1, up.kit->arpeggiator.notes.getNumElements());
	auto const* const held = static_cast<ArpNote*>(up.kit->arpeggiator.notes.getElementAddress(0));
	LONGS_EQUAL(0, held->inputCharacteristics[util::to_underlying(MIDICharacteristic::NOTE)]);
	up.clip->arpSettings.mode = ArpMode::OFF;
	up.kit->arpeggiator.reset();
	changeRootUI(&sessionView);
}

// A sequenced hit that waits for room to start, as its row moves: it was dropped (engine patch 0065).
TEST(KitSongSwap, AHitThatWaitsFollowsItsRow) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 127);
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 0);
	up.run(30);
	auto* const drum = static_cast<SoundDrum*>(up.kit->firstDrum->next);
	for (int i = 0; i < 1500 && drum->hasActiveVoices(); i++) {
		up.run(1);
	}
	CHECK_FALSE(drum->hasActiveVoices());
	for (int i = 0; i < 100 && !AudioEngine::wouldRefuseVoiceStart(); i++) {
		AudioEngine::voiceStarted(0);
	}
	CHECK(AudioEngine::wouldRefuseVoiceStart()); // as in a render that has started all it may
	PendingNoteOn hit{};
	hit.noteRow = up.clip->noteRows.getElement(1);
	hit.noteRowId = 1;
	hit.velocity = 100;
	CHECK(DeferredNoteOns::tryDefer(up.clip, hit));
	currentSong->deleteSoundsWhichWontSound();
	LONGS_EQUAL(1, up.clip->noteRows.getNumElements());
	bool heard = drum->hasActiveVoices();
	for (int i = 0; i < 20 && !heard; i++) {
		up.run(1);
		heard = drum->hasActiveVoices();
	}
	CHECK(heard);
	drum->killAllVoices();
	changeRootUI(&sessionView);
}

// The vertical encoder turned in a menu while a song loads that MIDI chose: no view is open under the menu (0066).
TEST(KitSongSwap, TheMenusVerticalEncoderFindsNoViewWhileASongLoads) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false);
	CHECK(soundEditor.setup(up.clip));
	CHECK(openUI(&soundEditor));
	nullifyUIs(); // as a load does
	POINTERS_EQUAL(&soundEditor, getCurrentUI());
	getCurrentUI()->verticalEncoderAction(1, false);
	changeRootUI(&sessionView);
}

// The rows of a kit that plays, changed by hand while a hit of another waits for a voice: each time the hit's row is moved
// in memory, or gets another number, and the hit was dropped (engine patch 0081). A row deleted: its pad held, and Delete.
TEST(KitSongSwap, AHitThatWaitsIsHeardAsAnotherRowIsDeleted) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true, 4);
	Drum* const drum = drumOf(up.kit, 3);
	instrumentClipView.padAction(0, 2, 127);
	LONGS_EQUAL(UI_MODE_NOTES_PRESSED, currentUIMode);
	aHitWaits(up.clip, 3);
	instrumentClipView.buttonAction(deluge::hid::button::SAVE, true, false);
	LONGS_EQUAL(3, up.clip->noteRows.getNumElements());
	POINTERS_EQUAL(drum, up.clip->noteRows.getElement(2)->drum);
	CHECK(isHeard(up, static_cast<SoundDrum*>(drum)));
	instrumentClipView.buttonAction(deluge::hid::button::SAVE, false, false);
	instrumentClipView.padAction(0, 2, 0);
	changeRootUI(&sessionView);
}

// The hit of the row deleted isn't heard, nor another's in its place.
TEST(KitSongSwap, AHitThatWaitsGoesWithItsRow) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true, 4);
	Drum* const drum = drumOf(up.kit, 2);
	instrumentClipView.padAction(0, 2, 127);
	aHitWaits(up.clip, 2);
	instrumentClipView.buttonAction(deluge::hid::button::SAVE, true, false);
	LONGS_EQUAL(3, up.clip->noteRows.getNumElements());
	CHECK_FALSE(isHeard(up, static_cast<SoundDrum*>(drum)));
	CHECK_FALSE(isHeard(up, drumOf(up.kit, 3)));
	instrumentClipView.buttonAction(deluge::hid::button::SAVE, false, false);
	instrumentClipView.padAction(0, 2, 0);
	changeRootUI(&sessionView);
}

// A row dragged past the hit's: its audition pad and its mute pad held, and the vertical encoder turned.
TEST(KitSongSwap, AHitThatWaitsIsHeardAsAnotherRowIsDraggedPast) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true, 4);
	Drum* const drum = drumOf(up.kit, 1);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth, 0, 127);
	CHECK(isUIModeActive(UI_MODE_DRAGGING_KIT_NOTEROW));
	aHitWaits(up.clip, 1);
	instrumentClipView.verticalEncoderAction(1, false);
	POINTERS_EQUAL(drum, up.clip->noteRows.getElement(0)->drum);
	CHECK(isHeard(up, static_cast<SoundDrum*>(drum)));
	instrumentClipView.padAction(kDisplayWidth, 0, 0);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
	up.letGoOfAll();
	changeRootUI(&sessionView);
}

// A row put in another's place: both audition pads held, and the vertical encoder pressed.
TEST(KitSongSwap, AHitThatWaitsIsHeardAsAnotherRowIsPutElsewhere) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true, 4);
	Drum* const drum = drumOf(up.kit, 1);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth + 1, 2, 127);
	up.run(2);
	LONGS_EQUAL(UI_MODE_AUDITIONING, currentUIMode);
	aHitWaits(up.clip, 1);
	instrumentClipView.buttonAction(deluge::hid::button::Y_ENC, true, false);
	POINTERS_EQUAL(drum, up.clip->noteRows.getElement(0)->drum);
	CHECK(isHeard(up, static_cast<SoundDrum*>(drum)));
	instrumentClipView.buttonAction(deluge::hid::button::Y_ENC, false, false);
	up.letGoOfAll();
	changeRootUI(&sessionView);
}

// A row added below the first, for a new MIDI drum: the audition pad under it held, and MIDI pressed.
TEST(KitSongSwap, AHitThatWaitsIsHeardAsARowIsAddedBelow) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true, 4);
	Drum* const drum = drumOf(up.kit, 1);
	up.clip->yScroll = -1;
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	aHitWaits(up.clip, 1);
	instrumentClipView.buttonAction(deluge::hid::button::MIDI, true, false);
	LONGS_EQUAL(5, up.clip->noteRows.getNumElements());
	POINTERS_EQUAL(drum, up.clip->noteRows.getElement(2)->drum);
	CHECK(isHeard(up, static_cast<SoundDrum*>(drum)));
	instrumentClipView.buttonAction(deluge::hid::button::MIDI, false, false);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
	up.letGoOfAll();
	changeRootUI(&sessionView);
}

// The same for a synth: its rows are known by their notes, and moved in memory as others are added for new notes.
TEST(KitSongSwap, ASynthsNoteThatWaitsIsHeardAsRowsAreAdded) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
	auto* const synth = static_cast<SoundInstrument*>(clip->output);
	currentSong->setCurrentClip(clip);
	changeRootUI(&instrumentClipView);
	int index = 0;
	NoteRow* const was = clip->getNoteRowForYNote(60, &index);
	CHECK(was != nullptr);
	clip->yScroll = clip->getYVisualFromYNote(60, currentSong) - 4; // in the middle of the pads
	// Its own notes are in the first half of the loop
	for (int i = 0; i < 500 && (synth->hasActiveVoices() || clip->lastProcessedPos < 186); i++) {
		up.run(1);
	}
	CHECK_FALSE(synth->hasActiveVoices());
	aHitWaits(clip, index);
	for (int y : {0, 1, 2, 3, 5, 6, 7}) {
		instrumentClipView.padAction(kDisplayWidth, y, 127);
		instrumentClipView.padAction(kDisplayWidth, y, 0);
	}
	CHECK(clip->noteRows.getNumElements() >= 8);
	CHECK(clip->getNoteRowForYNote(60) != was); // or this tests nothing
	CHECK(isHeard(up, synth));
	changeRootUI(&sessionView);
}

// The song MIDI chose is the current one a while before its view is open, and has no current clip yet. The vertical encoder
// turned then, with a note editor open in the menus, went past the check of patch 0066: a crash (engine patch 0081).
TEST(KitSongSwap, TheNoteEditorsVerticalEncoderFindsNoViewWhileASongLoads) {
	if (noRealCard()) {
		return;
	}
	using namespace deluge::hid::button;
	enum class Open { rowEditor, rowsProbability, noteEditor };
	for (Open const open : {Open::rowEditor, Open::rowsProbability, Open::noteEditor}) {
		KitUp up(true, 4);
		instrumentClipView.padAction(open == Open::noteEditor ? 0 : kDisplayWidth + 1, 1, 127);
		up.run(2);
		CHECK(open == Open::noteEditor ? instrumentClipView.enterNoteEditor() : instrumentClipView.enterNoteRowEditor());
		if (open == Open::rowsProbability) {
			soundEditor.enterSubmenu(&noteRowProbabilityMenu);
			POINTERS_EQUAL(&noteRowProbabilityMenu, soundEditor.getCurrentMenuItem());
		}
		up.button(X_ENC, true); // held since before the load: turned with it, the vertical encoder transposes the notes
		up.run(3);
		CHECK(Buttons::isButtonPressed(X_ENC));
		nullifyUIs(); // as a load does
		currentUIMode = UI_MODE_LOADING_SONG_NEW_SONG_PLAYING;
		currentSong->setCurrentClip(nullptr);
		POINTERS_EQUAL(&soundEditor, getCurrentUI());
		getCurrentUI()->verticalEncoderAction(1, false);
		getCurrentUI()->verticalEncoderAction(1, true); // from the card's routine, as a Deluge's mostly is then
		currentSong->setCurrentClip(up.clip);
		currentUIMode = UI_MODE_NONE;
		changeRootUI(&sessionView);
		up.button(X_ENC, false);
		up.run(3);
		up.letGoOfAll();
		instrumentClipView.exitNoteEditor(); // lets go of the pad of its note
		playbackHandler.endPlayback();
		instrumentClipView.forgetAuditionPads();
		host_audio::stop();
	}
}
