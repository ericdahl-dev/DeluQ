// The browser that loads a synth preset into a kit's row (its scene button held, and SYNTH), left with Back: the row has the
// drum it had, in every clip of the kit, each clip with its own sound for it and its automation. The browser loads each
// preset as its cursor comes to it, the one it opens on too. And left with a preset chosen, the drum from before is gone.
// Engine patch 0103. While it is open it loads nothing but that row's drum: the buttons of the track's types and a long press
// of Load change no track, and a folder that can't be read leaves the drum there was (engine patch 0117). Needs the card
// image (HEADLESS_CARD).
#include "sampled_song.h"
#include "filled_memory.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "host_audio.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/drum/midi_drum.h"
#include "model/instrument/kit.h"
#include "model/note/note_row.h"
#include "modulation/params/param_set.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include <algorithm>
#include <climits>
#include <string>
#include <string_view>
#include <vector>

using namespace sampled_song;

namespace {
namespace params = deluge::modulation::params;
constexpr char const* kFolder = "SYNTHS/ZZDZ";

/// A synth's preset whose filter is this far open.
std::string synthPreset(char const* cutoff) {
	return std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" "
	                   "earliestCompatibleFirmware=\"4.1.0-alpha\" polyphonic=\"poly\" voicePriority=\"1\" "
	                   "mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"saw\" />\n<osc2 type=\"sine\" />\n"
	                   "<defaultParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\"")
	       + cutoff + "\">\n</defaultParams>\n</sound>\n";
}

/// A kit's clip: two drums, the first with this cutoff, which a clip's automation may follow, and a MIDI drum's row.
std::string kitClip(char const* cutoff, bool playing) {
	auto const row = [](int drum, std::string const& frequency) {
		return "<noteRow drumIndex=\"" + std::to_string(drum)
		       + "\" noteData=\"0x00000000000000306414\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" "
		         "volume=\"0x4CCCCCA8\" lpfFrequency=\""
		       + frequency + "\">\n</soundParams>\n</noteRow>\n";
	};
	return "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"ZZDK\" instrumentPresetFolder=\"KITS\" "
	       "isPlaying=\"" + std::to_string(playing) + "\" isSoloing=\"0\" length=\"192\" section=\"0\" affectEntire=\"0\">\n"
	       "<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	       + row(0, cutoff) + row(1, "0x7FFFFFFF")
	       + "<noteRow drumIndex=\"2\" noteData=\"0x00000000000000306414\">\n</noteRow>\n</noteRows>\n</instrumentClip>\n";
}

/// The kit in two clips, with another sound for the first drum in each: the first plays, and has automation.
std::string kitInTwoClips() {
	std::string text = SongFile(120).synth("type=\"sine\"", "", "").text();
	std::string drums;
	for (char const* name : {"KICK", "SNARE"}) {
		drums += std::string("<sound name=\"") + name
		         + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		           "<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
	}
	drums += "<midiOutput channel=\"3\" note=\"60\" />\n";
	text.insert(text.find("</instruments>"), "<kit presetName=\"ZZDK\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                                             + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n");
	text.insert(text.find("</sessionClips>"),
	            kitClip("0x1000000010000000000000002000000080000060", true) + kitClip("0xE0000000", false));
	return text;
}
} // namespace

TEST_GROUP(DrumPresetBack) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	Kit* kit = nullptr;

	void setup() override {
		if (!card) {
			return;
		}
		mountTheCard();
		FRESULT const made = f_mkdir("SYNTHS");
		CHECK(made == FR_OK || made == FR_EXIST);
		for (auto const& [name, cutoff] : {std::pair{"SYNTHS/ZZDA.XML", "0x20000000"}, {"SYNTHS/ZZDB.XML", "0x30000000"},
		                                   {"SYNTHS/ZZDC.XML", "0x40000000"}}) {
			std::string const text = synthPreset(cutoff);
			writeCardFile(name, text.data(), text.size());
		}
		std::string const song = kitInTwoClips();
		writeCardFile("SONGS/ZZDRUM.XML", song.data(), song.size());
		loadSong("SONGS/ZZDRUM.XML");
		kit = static_cast<Kit*>(clip(1)->output);
		CHECK(kit->type == OutputType::KIT);
		POINTERS_EQUAL(kit, clip(2)->output);
		auto* const kick = static_cast<SoundDrum*>(kit->firstDrum);
		kick->path.set("SYNTHS");
		kick->drumName = "ZZDA";
		kick->hazeShare.percent = 40;
		CHECK(host_audio::start("null"));
		playbackHandler.setupPlaybackUsingInternalClock();
		currentSong->setCurrentClip(clip(1));
		changeRootUI(&instrumentClipView);
		host_main::run(0.1);
	}
	void teardown() override {
		if (!card) {
			return;
		}
		while (getCurrentUI() != nullptr && getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		host_audio::stop();
		changeRootUI(&sessionView);
		for (char const* path : {"SYNTHS/ZZDA.XML", "SYNTHS/ZZDB.XML", "SYNTHS/ZZDC.XML", "SONGS/ZZDRUM.XML", "SONGS/ZZDSAVED.XML",
		                         kFolder}) {
			f_unlink(path);
		}
	}

	static InstrumentClip* clip(int index) {
		return static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(index));
	}
	/// As an audition pad held, and SYNTH, in the clip that is up.
	void browseFor(int row) {
		NoteRow* const noteRow = clip(1)->noteRows.getElement(row);
		Drum* const drum = noteRow->drum;
		loadInstrumentPresetUI.setupLoadSynthToKit(
		    kit, clip(1), drum != nullptr && drum->type == DrumType::SOUND ? static_cast<SoundDrum*>(drum) : nullptr, noteRow, row);
		CHECK(openUI(&loadInstrumentPresetUI));
	}
	static void turn(int by) {
		getCurrentUI()->selectEncoderAction(by);
		host_main::run(0.05);
	}
	/// On from the folders the browser opens among, for a row with no preset yet, to one that loads.
	void toAPreset(int row) {
		Drum* const was = clip(1)->noteRows.getElement(row)->drum;
		for (int i = 0; i < 40 && clip(1)->noteRows.getElement(row)->drum == was; i++) {
			turn(1);
		}
		CHECK(clip(1)->noteRows.getElement(row)->drum != was);
	}
	static void tap(deluge::hid::Button button) {
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
		host_main::run(0.05);
	}
	static void press(deluge::hid::Button button) {
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
		host_main::run(0.05);
	}
	std::vector<Drum*> drums() const {
		std::vector<Drum*> all;
		for (Drum* drum = kit->firstDrum; drum != nullptr; drum = drum->next) {
			all.push_back(drum);
		}
		return all;
	}
	/// Both clips have the kit, and each of their rows a drum that is in it.
	void inTheKit(char const* where) const {
		std::vector<Drum*> const has = drums();
		for (int i : {1, 2}) {
			POINTERS_EQUAL_TEXT(kit, clip(i)->output, where);
			for (int row = 0; row < clip(i)->noteRows.getNumElements(); row++) {
				CHECK_TEXT(std::find(has.begin(), has.end(), clip(i)->noteRows.getElement(row)->drum) != has.end(), where);
			}
		}
	}
	/// The browser's cursor turned to the folder kFolder, and that then gone from the card.
	static void toTheFolderThenGone() {
		for (int i = 0; i < 60 && std::string(loadInstrumentPresetUI.getCurrentFileItem()->filename.get()) != "ZZDZ"; i++) {
			turn(1);
		}
		CHECK(loadInstrumentPresetUI.getCurrentFileItem()->isFolder);
		CHECK(f_unlink(kFolder) == FR_OK);
	}
	/// The file a save of the song writes now.
	static std::string saved() {
		char const* const path = "SONGS/ZZDSAVED.XML";
		f_unlink(path);
		CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
		currentSong->writeToFile();
		CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
		      == Error::NONE);
		return readCardFile(path);
	}
	static int32_t cutoff(InstrumentClip * of, int row = 0) {
		return of->noteRows.getElement(row)->paramManager.getPatchedParamSet()->getClipValue(params::LOCAL_LPF_FREQ);
	}
	/// Whether the first drum's cutoff moves between the two values of its automation, over two loops of a second.
	static bool swings(InstrumentClip * of) {
		int32_t low = INT32_MAX;
		int32_t high = INT32_MIN;
		for (int i = 0; i < 200; i++) {
			host_main::run(0.01);
			int32_t const now =
			    of->noteRows.getElement(0)->paramManager.getPatchedParamSet()->params[params::LOCAL_LPF_FREQ].getCurrentValue();
			low = std::min(low, now);
			high = std::max(high, now);
		}
		return low < 0x14000000 && high > 0x1C000000;
	}
	/// Where two texts part, for a failing test's message.
	static void same(std::string const& expected, std::string const& actual) {
		size_t at = 0;
		while (at < expected.size() && at < actual.size() && expected[at] == actual[at]) {
			at++;
		}
		size_t const from = at < 80 ? 0 : at - 80;
		STRCMP_EQUAL(expected.substr(from, 200).c_str(), actual.substr(from, 200).c_str());
	}
};

TEST(DrumPresetBack, TheDrumIsAsItWasInEveryClip) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback(); // so that no parameter moves with its automation meanwhile
	std::string const before = saved();
	std::vector<Drum*> const had = drums();
	for (int turns = 0; turns < 3; turns++) { // the browser loads the one it opens on
		browseFor(0);
		for (int i = 0; i < turns; i++) {
			turn(1);
			CHECK(clip(2)->noteRows.getElement(0)->drum != had[0]);
		}
		press(deluge::hid::button::BACK);
		CHECK(drums() == had);
		for (int i : {1, 2}) {
			POINTERS_EQUAL(had[0], clip(i)->noteRows.getElement(0)->drum);
		}
		POINTERS_EQUAL(had[0], kit->selectedDrum);
		LONGS_EQUAL(40, static_cast<SoundDrum*>(had[0])->hazeShare.percent);
		CHECK(clip(1)->noteRows.getElement(0)->paramManager.getPatchedParamSet()->params[params::LOCAL_LPF_FREQ].isAutomated());
		same(before, saved());
	}
}

// Memory runs out as a preset is tried, at each piece it asks for in turn: the preset is there in every clip, or none of it
// is, and after Back the drum is as it was. A clip's row whose sound got no memory to be kept in lost it, its automation too, and
// one that got none for the preset's froze (E101; engine patch 0146).
TEST(DrumPresetBack, WithMemoryShortTheDrumIsAsItWasToo) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback();
	std::string const before = saved();
	std::vector<Drum*> const had = drums();
	auto const triedWith = [&](uint32_t given) {
		browseFor(0);
		Drum* const opened = clip(1)->noteRows.getElement(0)->drum;
		uint32_t requests = 0;
		{
			filled_memory::RefusedAfter const refused(given);
			getCurrentUI()->selectEncoderAction(1);
			requests = filled_memory::RefusedAfter::requests();
		}
		std::string const when = std::to_string(given) + " pieces given";
		Drum* const tried = clip(1)->noteRows.getElement(0)->drum;
		POINTERS_EQUAL_TEXT(tried, clip(2)->noteRows.getElement(0)->drum, when.c_str());
		CHECK_TEXT(tried != opened || requests > given, when.c_str());
		inTheKit(when.c_str());
		press(deluge::hid::button::BACK);
		CHECK_TEXT(drums() == had, when.c_str());
		same(before, saved());
		return requests;
	};
	uint32_t const all = triedWith(UINT32_MAX);
	CHECK(all > 5);
	for (uint32_t given = 0; given <= all; given++) {
		triedWith(given);
	}
}

// A track of two clips, whose synth is browsed for in the arranger, with memory running out in the same way: both clips have the
// preset, or both the synth they had, and after Back the song is as it was. The second clip's parameters are a copy; without
// memory for it the engine froze (E050) with the audio routine locked (engine patch 0148).
TEST(DrumPresetBack, WithMemoryShortATracksClipsKeepOneSynth) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback();
	std::string text = SongFile(120).synth("type=\"sine\"", "", "").text();
	size_t const from = text.find("<instrumentClip");
	constexpr std::string_view kEnd = "</instrumentClip>\n";
	size_t const to = text.find(kEnd, from) + kEnd.size();
	CHECK(from != std::string::npos && to > from + kEnd.size());
	text.insert(to, text.substr(from, to - from));
	writeCardFile("SONGS/ZZDRUM.XML", text.data(), text.size());
	loadSong("SONGS/ZZDRUM.XML");
	auto* const synth = static_cast<Instrument*>(clip(0)->output);
	POINTERS_EQUAL(synth, clip(1)->output);
	synth->name.set("ZZD0");
	synth->dirPath.set("SYNTHS");
	synth->editedByUser = true;
	std::string const before = saved();
	auto const triedWith = [&](uint32_t given) {
		std::string const when = std::to_string(given) + " pieces given";
		loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, static_cast<Instrument*>(clip(0)->output), nullptr);
		CHECK(openUI(&loadInstrumentPresetUI));
		Output* const opened = clip(0)->output;
		uint32_t requests = 0;
		{
			filled_memory::RefusedAfter const refused(given);
			getCurrentUI()->selectEncoderAction(1);
			requests = filled_memory::RefusedAfter::requests();
		}
		CHECK_FALSE_TEXT(AudioEngine::audioRoutineLocked, when.c_str());
		POINTERS_EQUAL_TEXT(clip(0)->output, clip(1)->output, when.c_str());
		CHECK_TEXT(currentSong->getOutputIndex(clip(0)->output) >= 0, when.c_str());
		CHECK_TEXT(clip(0)->output != opened || requests > given, when.c_str());
		host_main::run(0.02);
		tap(deluge::hid::button::BACK);
		STRCMP_EQUAL_TEXT("ZZD0", clip(0)->output->name.get(), when.c_str());
		same(before, saved());
		return requests;
	};
	uint32_t const all = triedWith(UINT32_MAX);
	CHECK(all > 5);
	for (uint32_t given = 0; given <= all; given++) {
		triedWith(given);
	}
}

TEST(DrumPresetBack, WhileTheSongPlaysTheAutomationGoesOn) {
	if (!card) {
		return;
	}
	CHECK(swings(clip(1)));
	browseFor(0);
	turn(1);
	host_main::run(0.3);
	press(deluge::hid::button::BACK);
	CHECK(playbackHandler.isEitherClockActive());
	CHECK(swings(clip(1)));
	LONGS_EQUAL(int32_t(0xE0000000), cutoff(clip(2)));
}

TEST(DrumPresetBack, AMidiDrumOrNoneComesBackToo) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback();
	std::vector<Drum*> const had = drums();
	LONGS_EQUAL(int(DrumType::MIDI), int(had[2]->type));
	browseFor(2);
	toAPreset(2);
	press(deluge::hid::button::BACK);
	POINTERS_EQUAL(had[2], clip(1)->noteRows.getElement(2)->drum);
	CHECK(drums() == had);

	clip(1)->noteRows.getElement(2)->drum = nullptr;
	browseFor(2);
	toAPreset(2);
	press(deluge::hid::button::BACK);
	POINTERS_EQUAL(nullptr, clip(1)->noteRows.getElement(2)->drum);
	CHECK(drums() == had);
}

// What choosing did stays: one new drum in every clip, with the preset's sound, and the one from before is gone.
TEST(DrumPresetBack, AChosenPresetReplacesTheDrumInEveryClip) {
	if (!card) {
		return;
	}
	std::vector<Drum*> const had = drums();
	browseFor(0);
	turn(1);
	turn(1);
	press(deluge::hid::button::SELECT_ENC);
	std::vector<Drum*> const has = drums();
	LONGS_EQUAL(had.size(), has.size());
	POINTERS_EQUAL(had[1], has[0]);
	POINTERS_EQUAL(had[2], has[1]);
	STRCMP_EQUAL("ZZDC", static_cast<SoundDrum*>(has[2])->drumName.c_str());
	for (int i : {1, 2}) {
		POINTERS_EQUAL(has[2], clip(i)->noteRows.getElement(0)->drum);
		LONGS_EQUAL(0x40000000, cutoff(clip(i)));
	}
	POINTERS_EQUAL(has[2], kit->selectedDrum);
	// and the next Back goes no further than that
	browseFor(0);
	turn(-1);
	press(deluge::hid::button::BACK);
	CHECK(drums() == has);
	LONGS_EQUAL(0x40000000, cutoff(clip(2)));
}

// The buttons that change a track's type, on the Push too. One press alone, and two, as the second starts from what the first did.
TEST(DrumPresetBack, TheTypeButtonsChangeNothingForARow) {
	if (!card) {
		return;
	}
	using namespace deluge::hid::button;
	struct Press {
		char const* name;
		std::vector<deluge::hid::Button> buttons;
	};
	playbackHandler.endPlayback();
	for (bool notes : {true, false}) { // a kit with no notes may be changed for another
		if (!notes) {
			for (int i : {1, 2}) {
				for (int row = 0; row < 3; row++) {
					clip(i)->noteRows.getElement(row)->notes.empty();
				}
			}
		}
		std::vector<Drum*> const had = drums();
		for (bool arranger : {false, true}) {
			currentSong->lastClipInstanceEnteredStartPos = arranger ? 0 : -1;
			std::string const before = saved();
			for (auto const& [name, buttons] :
			     {Press{"SYNTH", {SYNTH}}, {"KIT", {KIT}}, {"MIDI", {MIDI}}, {"CV", {CV}}, {"MIDI, SYNTH", {MIDI, SYNTH}}}) {
				for (int row : {0, 2}) { // the MIDI drum's row opens among the folders, with no preview
					std::string const where = std::string(name) + " in row " + std::to_string(row) + (arranger ? ", arranger" : "")
					                          + (notes ? "" : ", no notes");
					browseFor(row);
					Drum* const preview = clip(1)->noteRows.getElement(row)->drum;
					for (deluge::hid::Button button : buttons) {
						tap(button);
						POINTERS_EQUAL_TEXT(&loadInstrumentPresetUI, getCurrentUI(), where.c_str());
						inTheKit(where.c_str());
						POINTERS_EQUAL_TEXT(preview, clip(1)->noteRows.getElement(row)->drum, where.c_str());
					}
					press(BACK);
					CHECK_TEXT(drums() == had, where.c_str());
					same(before, saved());
				}
			}
		}
		currentSong->lastClipInstanceEnteredStartPos = -1;
	}
	browseFor(0);
	turn(1);
	tap(MIDI);
	press(SELECT_ENC); // and a sound can still be chosen
	inTheKit("chosen");
	STRCMP_EQUAL("ZZDB", static_cast<SoundDrum*>(clip(2)->noteRows.getElement(0)->drum)->drumName.c_str());
	LONGS_EQUAL(3, drums().size());
}

// Whatever else took the kit from the clip meanwhile, Back takes no drum from what is there now.
TEST(DrumPresetBack, BackWithTheKitGoneFromTheClipLeavesTheKitWhole) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback();
	browseFor(0);
	turn(1);
	Drum* const preview = clip(2)->noteRows.getElement(0)->drum;
	CHECK(loadInstrumentPresetUI.performLoad() == Error::NONE); // the preset for the whole track
	CHECK(clip(1)->output != kit);
	tap(deluge::hid::button::BACK);
	POINTERS_EQUAL(kit, clip(2)->output);
	std::vector<Drum*> const has = drums();
	CHECK(std::find(has.begin(), has.end(), preview) != has.end());
	POINTERS_EQUAL(preview, clip(2)->noteRows.getElement(0)->drum);
	LONGS_EQUAL(0x30000000, cutoff(clip(2)));
	STRCMP_EQUAL("ZZDB", static_cast<SoundDrum*>(preview)->drumName.c_str());
	saved();
}

// For a track a long press of Load offers Clone, a second track's sound from the same file. A row has a drum of its own already.
TEST(DrumPresetBack, ALongPressChoosesAsAShortOneDoes) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback();
	std::vector<Drum*> const had = drums();
	browseFor(0);
	turn(1);
	getCurrentUI()->buttonAction(deluge::hid::button::SELECT_ENC, true, false);
	host_main::run(0.6);
	if (getCurrentUI() != &loadInstrumentPresetUI) { // the menu that offers Clone
		getCurrentUI()->buttonAction(deluge::hid::button::SELECT_ENC, true, false);
	}
	getCurrentUI()->buttonAction(deluge::hid::button::SELECT_ENC, false, false);
	host_main::run(0.05);
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
	inTheKit("chosen");
	LONGS_EQUAL(had.size(), drums().size());
	POINTERS_EQUAL(clip(1)->noteRows.getElement(0)->drum, clip(2)->noteRows.getElement(0)->drum);
	STRCMP_EQUAL("ZZDB", static_cast<SoundDrum*>(clip(2)->noteRows.getElement(0)->drum)->drumName.c_str());
}

TEST(DrumPresetBack, AFolderThatCantBeReadLeavesTheDrumThereWas) {
	if (!card) {
		return;
	}
	playbackHandler.endPlayback();
	std::string const before = saved();
	std::vector<Drum*> const had = drums();
	CHECK(f_mkdir(kFolder) == FR_OK);
	browseFor(0);
	toTheFolderThenGone();
	CHECK(clip(1)->noteRows.getElement(0)->drum != had[0]);
	press(deluge::hid::button::SELECT_ENC);
	CHECK(drums() == had);
	same(before, saved());
}
TEST(DrumPresetBack, AFolderThatCantBeReadLeavesTheTracksSoundThereWas) {
	if (!card) {
		return;
	}
	auto* const synth = static_cast<Instrument*>(clip(0)->output);
	synth->name.set("ZZD0");
	synth->dirPath.set("SYNTHS");
	synth->editedByUser = true;
	currentSong->setCurrentClip(clip(0));
	CHECK(f_mkdir(kFolder) == FR_OK);
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, synth, clip(0));
	CHECK(openUI(&loadInstrumentPresetUI));
	turn(1);
	STRCMP_EQUAL("ZZDA", clip(0)->output->name.get());
	toTheFolderThenGone();
	press(deluge::hid::button::SELECT_ENC);
	STRCMP_EQUAL("ZZD0", clip(0)->output->name.get());
}
