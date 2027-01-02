// The list of synth modes that Shift and SYNTH open (the firmware's SelectSynthType), on the Push 2's path: lower-row button
// 3 with Shift, the Master knob to choose, its push to make the synth and Undo to leave it. In a synth's clip, and with a
// kit row's scene button held. Needs the card's song (HEADLESS_CARD), which opens in clip view on a synth clip.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "gui/context_menu/select_synth_type.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "headless_song.h"
#include "hid/led/pad_leds.h"
#include "host_main.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/note/note_row.h"
#include "model/settings/runtime_feature_settings.h"
#include "modulation/params/param.h"
#include "modulation/params/param_set.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "push_on_link.h"
#include "sampled_song.h"
#include "simulated_time.h"
#include "util/functions.h"
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

using deluge::gui::context_menu::selectSynthType;
namespace params = deluge::modulation::params;

namespace {
constexpr uint8_t kSynth = 22;
constexpr uint8_t kMasterPush = 28;
constexpr uint8_t kMasterTurn = 79;
constexpr uint8_t kFirstScene = 36; ///< The bottom row's scene button: its audition pad
constexpr uint8_t kShift = 49;
constexpr uint8_t kUndo = 119;
constexpr RuntimeFeatureSettingType kEngines[] = {EnableDX7Engine, EnablePhysicalEngine};

/// A kit of two drums, its clip the song's only one.
std::string kitSong() {
	std::string drums;
	std::string rows;
	for (std::string const n : {"0", "1"}) {
		drums += "<sound name=\"DRUM" + n + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
		         "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		rows += "<noteRow drumIndex=\"" + n + "\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" "
		        "volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\" />\n</noteRow>\n";
	}
	return sampled_song::SongFile()
	    .track("<kit presetName=\"TWO\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	               + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n",
	           "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"TWO\" instrumentPresetFolder=\"KITS\" "
	           "isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n"
	           "<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	               + rows + "</noteRows>\n</instrumentClip>\n")
	    .text();
}
int32_t volumeOf(ParamManager& of) {
	return of.getPatchedParamSet()->params[params::GLOBAL_VOLUME_POST_FX].getCurrentValue();
}
int32_t userVolume(int32_t value) {
	return getParamFromUserValue(params::GLOBAL_VOLUME_POST_FX, value);
}
} // namespace

TEST_GROUP(SynthList) {
	std::unique_ptr<PushOnLink> link;
	std::optional<SimulatedTime> time;
	uint32_t engines[2]{};
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0);
		time.emplace([] {});
		for (int i = 0; i < 2; i++) { // the whole list
			engines[i] = runtimeFeatureSettings.get(kEngines[i]);
			runtimeFeatureSettings.set(kEngines[i], RuntimeFeatureStateToggle::On);
		}
		link = std::make_unique<PushOnLink>();
		command_path::install();
		ready = true;
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		for (int i = 0; i < 2; i++) {
			runtimeFeatureSettings.set(kEngines[i], engines[i]);
		}
		command_path::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
	}
	void openASynth() {
		loadHeadlessSong();
		shown();
	}
	void openAKit() {
		sampled_song::mountTheCard();
		std::string const text = kitSong();
		sampled_song::writeCardFile("SONGS/SYNTHLIST.XML", text.data(), text.size());
		sampled_song::loadSong("SONGS/SYNTHLIST.XML");
		f_unlink("SONGS/SYNTHLIST.XML");
		currentSong->setCurrentClip(currentSong->sessionClips.getClipAtIndex(0));
		changeRootUI(&instrumentClipView);
		shown();
		LONGS_EQUAL(2, clip()->noteRows.getNumElements());
	}
	void shown() {
		PadLEDs::skipGreyoutFade();
		run(40);
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	}
	void run(int slices = 10) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441 * 2;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	void button(uint8_t cc, bool on) {
		link->fromPush({0xB0, cc, uint8_t(on ? 127 : 0)});
		run(3);
	}
	void press(uint8_t cc) {
		button(cc, true);
		button(cc, false);
		run();
	}
	void openTheList() {
		button(kShift, true);
		press(kSynth);
		button(kShift, false);
		run();
		POINTERS_EQUAL(&selectSynthType, getCurrentUI());
	}
	/// The Master knob, this many lines on.
	void turn(int lines) {
		for (int i = 0; i < lines; i++) {
			link->fromPush({0xB0, kMasterTurn, 8});
			run(3);
		}
		LONGS_EQUAL(lines, selectSynthType.currentOption);
	}
	void nothingIsHeld() {
		LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
		LONGS_EQUAL(0, instrumentClipView.getNumNoteRowsAuditioning());
		for (Drum* drum = getCurrentKit()->firstDrum; drum != nullptr; drum = drum->next) {
			CHECK_FALSE(drum->auditioned);
		}
	}
	static InstrumentClip* clip() { return getCurrentInstrumentClip(); }
	static Drum* drumOf(int row) { return clip()->noteRows.getElement(row)->drum; }
};

// Nothing is made until one is chosen, and then a synth in that mode, at the volume that mode starts at.
TEST(SynthList, SelectMakesTheSynthChosen) {
	if (!ready) {
		return;
	}
	struct Line {
		int at;
		SynthMode mode;
		int volume;
	};
	for (Line const line : {Line{0, SynthMode::SUBTRACTIVE, 32}, Line{2, SynthMode::FM, 19}, Line{3, SynthMode::VIRTUAL_ANALOG, 26},
	                        Line{4, SynthMode::PHYSICAL, 35}}) {
		openASynth();
		Output* const before = clip()->output;
		openTheList();
		POINTERS_EQUAL(before, clip()->output);
		turn(line.at);
		press(kMasterPush);
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
		CHECK(clip()->output != before);
		LONGS_EQUAL(int(OutputType::SYNTH), int(clip()->output->type));
		LONGS_EQUAL(int(line.mode), int(static_cast<SoundInstrument*>(clip()->output)->synthMode));
		LONGS_EQUAL(userVolume(line.volume), volumeOf(clip()->paramManager));
		changeRootUI(&sessionView);
	}
}

// The DX7's line makes one and opens its menu, to pick a patch.
TEST(SynthList, SelectOnDx7OpensItsMenu) {
	if (!ready) {
		return;
	}
	openASynth();
	openTheList();
	turn(1);
	press(kMasterPush);
	POINTERS_EQUAL(&soundEditor, getCurrentUI());
	auto* const synth = static_cast<SoundInstrument*>(clip()->output);
	LONGS_EQUAL(int(OscType::DX7), int(synth->sources[0].oscType));
	LONGS_EQUAL(userVolume(30), volumeOf(clip()->paramManager));
	soundEditor.exitCompletely();
}

TEST(SynthList, BackLeavesTheSynthThereIs) {
	if (!ready) {
		return;
	}
	openASynth();
	Output* const before = clip()->output;
	int const tracks = currentSong->getNumOutputs();
	openTheList();
	turn(2);
	press(kUndo);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	POINTERS_EQUAL(before, clip()->output);
	LONGS_EQUAL(tracks, currentSong->getNumOutputs());
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
}

// A kit row's scene button held: the synth is that row's drum. The button may be let go while the list is up, or after.
TEST(SynthList, WithAKitRowHeldTheSynthIsThatRowsDrum) {
	if (!ready) {
		return;
	}
	for (bool const early : {true, false}) {
		openAKit();
		Drum* const other = drumOf(0);
		Drum* const before = drumOf(1);
		button(kFirstScene + 1, true);
		CHECK(before->auditioned);
		openTheList();
		CHECK_FALSE(before->auditioned); // it doesn't sound on behind the list
		if (early) {
			button(kFirstScene + 1, false);
		}
		turn(3);
		press(kMasterPush);
		button(kFirstScene + 1, false);
		run();
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
		LONGS_EQUAL(2, clip()->noteRows.getNumElements());
		POINTERS_EQUAL(other, drumOf(0));
		CHECK(drumOf(1) != before);
		CHECK(drumOf(1)->type == DrumType::SOUND);
		auto* const drum = static_cast<SoundDrum*>(drumOf(1));
		LONGS_EQUAL(int(SynthMode::VIRTUAL_ANALOG), int(drum->synthMode));
		LONGS_EQUAL(userVolume(26), volumeOf(clip()->noteRows.getElement(1)->paramManager));
		POINTERS_EQUAL(drumOf(1), getCurrentKit()->selectedDrum);
		nothingIsHeld();
		changeRootUI(&sessionView);
	}
}

TEST(SynthList, BackLeavesTheKitsRowItsDrum) {
	if (!ready) {
		return;
	}
	for (int const row : {1, 2}) { // one with a drum, and the first empty one
		openAKit();
		Drum* const before = drumOf(1);
		button(kFirstScene + row, true);
		openTheList();
		turn(2);
		press(kUndo);
		button(kFirstScene + row, false);
		run();
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
		LONGS_EQUAL(2, clip()->noteRows.getNumElements());
		POINTERS_EQUAL(before, drumOf(1));
		nothingIsHeld();
		changeRootUI(&sessionView);
	}
}

// An empty row's scene button held: the synth gets a row of its own.
TEST(SynthList, WithAnEmptyRowHeldTheSynthGetsARow) {
	if (!ready) {
		return;
	}
	openAKit();
	button(kFirstScene + 2, true);
	openTheList();
	LONGS_EQUAL(2, clip()->noteRows.getNumElements());
	turn(2);
	press(kMasterPush);
	button(kFirstScene + 2, false);
	run();
	LONGS_EQUAL(3, clip()->noteRows.getNumElements());
	LONGS_EQUAL(int(SynthMode::FM), int(static_cast<SoundDrum*>(drumOf(2))->synthMode));
	nothingIsHeld();
	changeRootUI(&sessionView);
}
