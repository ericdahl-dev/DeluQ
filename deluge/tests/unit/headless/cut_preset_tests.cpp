// A synth or kit preset that was cut off, by a copy that broke off, say: it loaded as far as it went, without a word, a kit
// with half of its drums, and a save then made the loss final. Now it is refused, the player is told, and the track keeps
// the sound it has (deluge/hosted/cut_off.h, engine patch 0085). In the running engine, by each way a preset comes in: the
// browser, opened as the Push's Browse opens it, a kit's row, a clone, the Master encoder over a track's name, a track that
// changes its type, a new track, and the way back out of the browser. Songs are in cut_song_tests.cpp.
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "command_path_engine.h"
#include "cut_off.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "hid/display/display.h"
#include "host_audio.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/model_stack.h"
#include "model/note/note_row.h"
#include "popup_text.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include <array>
#include <chrono>
#include <cstdio>

using namespace sampled_song;

namespace {
constexpr char const* kMessage = "PRESET FILE CUT OFF";
constexpr char const* kNoMemory = "Insufficient RAM";
constexpr char const* kHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
constexpr char const* kVersions = " firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\"";

/// The inside of a sound: from its attributes to the end of its params.
std::string sound(std::string const& attributes) {
	return "<sound" + attributes
	       + " polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
	         "\t<osc1 type=\"sine\" />\n\t<osc2 type=\"sine\" />\n\t<defaultParams oscAVolume=\"0x7FFFFFFF\" "
	         "volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\">\n\t\t<envelope1 attack=\"0x80000000\" "
	         "decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n\t</defaultParams>\n</sound>\n";
}
std::string wholeSynth() {
	return kHeader + sound(kVersions);
}
std::string jsonSynth() {
	return R"({"sound": {"firmwareVersion": "c1.4.0", "transpose": 7, "defaultParams": {"volume": "0x4CCCCCA8"}}})";
}
std::string wholeKit(int drums) {
	std::string text = std::string(kHeader) + "<kit" + kVersions
	                   + ">\n<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n</defaultParams>\n<soundSources>\n";
	for (int i = 0; i < drums; i++) {
		text += sound(" name=\"DRUM" + std::to_string(i) + "\"");
	}
	return text + "</soundSources>\n</kit>\n";
}
/// The file up to its nth `what`, and this many characters more.
std::string upTo(std::string const& text, std::string const& what, int nth, size_t more) {
	size_t at = text.find(what);
	for (int i = 1; i < nth; i++) {
		at = text.find(what, at + 1);
	}
	CHECK(at != std::string::npos);
	return text.substr(0, at + more);
}
struct Cut {
	char const* where;
	std::string text;
};
std::vector<Cut> synthCuts() {
	std::string const whole = wholeSynth();
	return {{"synth, in a tag", upTo(whole, "<osc2 type", 1, 7)},
	        {"synth, before its params", upTo(whole, "<defaultParams", 1, 0)},
	        {"synth, in its params", upTo(whole, "<envelope1", 1, 20)},
	        {"synth, before the last closing tag", upTo(whole, "</sound>", 1, 0)},
	        {"synth, in the last closing tag", upTo(whole, "</sound>", 1, 4)}};
}
std::vector<Cut> kitCuts() {
	std::string const whole = wholeKit(4);
	return {{"kit, in a drum", upTo(whole, "<osc2 type", 3, 7)},
	        {"kit, between two drums", upTo(whole, "</sound>", 2, 9)},
	        {"kit, before the last closing tag", upTo(whole, "</kit>", 1, 0)},
	        {"kit, in the last closing tag", upTo(whole, "</kit>", 1, 4)}};
}
void put(char const* path, std::string const& text) {
	writeCardFile(path, text.data(), text.size());
}
int drumsOf(Output* output) {
	int n = 0;
	for (Drum* drum = static_cast<Kit*>(output)->firstDrum; drum != nullptr; drum = drum->next) {
		n++;
	}
	return n;
}
std::string popup() {
	popup_text::State const state = popup_text::slot().read();
	return state.kind == popup_text::Kind::popup ? std::string(state.text.data()) : std::string();
}
InstrumentClip* clip(int index) {
	return static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(index));
}
} // namespace

TEST_GROUP(CutPreset) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	std::vector<std::string> written;
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};

	/// A song of two synth tracks with no notes yet, playing: ZZPA in the clip that is up, its file on the card, and ZZPZ.
	void setup() override {
		if (!card) {
			return;
		}
		mountTheCard();
		makeFolders();
		loadSong(SongFile(120)
		             .synth("type=\"sine\"", "", "")
		             .synth("type=\"sine\"", "", ""));
		name(clip(0), "ZZPA", "SYNTHS");
		name(clip(1), "ZZPZ", "SYNTHS");
		preset("SYNTHS/ZZPA.XML", wholeSynth());
		CHECK(host_audio::start("null")); // so that the engine's time goes on
		playbackHandler.setupPlaybackUsingInternalClock();
		up(clip(0));
	}
	void teardown() override {
		if (!card) {
			return;
		}
		closeAll();
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		host_audio::stop();
		clearPopup();
		changeRootUI(&sessionView);
		for (std::string const& path : written) {
			f_unlink(path.c_str());
		}
	}
	static void makeFolders() {
		for (char const* folder : {"SYNTHS", "KITS"}) {
			FRESULT const made = f_mkdir(folder);
			CHECK(made == FR_OK || made == FR_EXIST);
		}
	}
	static void name(InstrumentClip * of, char const* preset, char const* folder) {
		of->output->name.set(preset);
		static_cast<Instrument*>(of->output)->dirPath.set(folder);
	}
	void preset(char const* path, std::string const& text) {
		put(path, text);
		written.emplace_back(path);
	}
	void up(InstrumentClip * which) {
		currentSong->setCurrentClip(which);
		changeRootUI(&instrumentClipView);
		host_main::run(0.1);
		clearPopup();
	}
	static void closeAll() {
		while (getCurrentUI() != nullptr && getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
	}
	static void clearPopup() {
		display->removeWorkingAnimation();
		display->cancelPopup();
		host_main::run(0.05);
	}
	/// As a tap of the Push's Browse in a clip.
	static void browse() {
		currentUIMode = UI_MODE_HOLDING_LOAD_BUTTON;
		view.timeSaveButtonPressed = AudioEngine::audioSampleTimer;
		command_path::act(command_path::BrowseTrack{});
		POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
	}
	static void press(deluge::hid::Button button) {
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
	}
	/// The player was told, the clip has the track it had, and the song plays.
	static void refused(char const* where, InstrumentClip* of, Output const* was, char const* wasNamed,
	                    char const* message = kMessage) {
		STRCMP_EQUAL_TEXT(message, popup().c_str(), where);
		POINTERS_EQUAL_TEXT(was, of->output, where);
		STRCMP_EQUAL_TEXT(wasNamed, of->output->name.get(), where);
		CHECK_TEXT(playbackHandler.isEitherClockActive(), where);
		LONGS_EQUAL_TEXT(UI_MODE_NONE, currentUIMode, where);
	}
	ModelStackWithTimelineCounter* stack(InstrumentClip * of) {
		return setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(of);
	}
	/// The first clip's track a kit, ZZKA, of two drums, from its file.
	Kit* aKit() {
		preset("KITS/ZZKA.XML", wholeKit(2));
		FilePointer pointer{};
		CHECK(StorageManager::fileExists("KITS/ZZKA.XML", &pointer));
		String presetName;
		String folder;
		presetName.set("ZZKA");
		folder.set("KITS");
		Instrument* kit = nullptr;
		CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::KIT, false, &kit, &pointer, &presetName,
		                                             &folder)
		      == Error::NONE);
		InstrumentClip* const of = clip(0);
		currentSong->replaceInstrument(static_cast<Instrument*>(of->output), kit);
		POINTERS_EQUAL(kit, of->output);
		up(of);
		return static_cast<Kit*>(kit);
	}
};

// Each preset is tried as the browser's cursor comes to it. Chosen all the same, the browser says it again and stays open;
// the next one, a whole one, loads.
TEST(CutPreset, ASynthInTheBrowserIsRefusedAndTheTrackKeepsItsSound) {
	if (!card) {
		return;
	}
	preset("SYNTHS/ZZPC.XML", wholeSynth());
	for (Cut const& cut : synthCuts()) {
		preset("SYNTHS/ZZPB.XML", cut.text);
		Output const* const was = clip(0)->output;
		browse();
		clearPopup();
		getCurrentUI()->selectEncoderAction(1);
		refused(cut.where, clip(0), was, "ZZPA");
		clearPopup();
		press(deluge::hid::button::SELECT_ENC);
		refused(cut.where, clip(0), was, "ZZPA");
		POINTERS_EQUAL_TEXT(&loadInstrumentPresetUI, getCurrentUI(), cut.where); // to choose another
		CHECK_TEXT(cut.text == readCardFile("SYNTHS/ZZPB.XML"), cut.where);
		clearPopup();
		getCurrentUI()->selectEncoderAction(1);
		STRCMP_EQUAL_TEXT("ZZPC", clip(0)->output->name.get(), cut.where);
		STRCMP_EQUAL_TEXT("", popup().c_str(), cut.where);
		press(deluge::hid::button::BACK);
		STRCMP_EQUAL_TEXT("ZZPA", clip(0)->output->name.get(), cut.where);
		closeAll();
	}
}

TEST(CutPreset, AKitInTheBrowserIsRefusedAndTheTrackKeepsItsDrums) {
	if (!card) {
		return;
	}
	Kit* const kit = aKit();
	preset("KITS/ZZKC.XML", wholeKit(4));
	for (Cut const& cut : kitCuts()) {
		preset("KITS/ZZKB.XML", cut.text);
		browse();
		clearPopup();
		getCurrentUI()->selectEncoderAction(1);
		refused(cut.where, clip(0), kit, "ZZKA");
		LONGS_EQUAL_TEXT(2, drumsOf(kit), cut.where);
		closeAll();
		clearPopup();
	}
	browse();
	getCurrentUI()->selectEncoderAction(2);
	STRCMP_EQUAL("ZZKC", clip(0)->output->name.get());
	LONGS_EQUAL(4, drumsOf(clip(0)->output));
}

// The first preset in the folder is tried as the browser opens, when the track was of the other type, say: it said nothing
// then, and Load closed the browser as if it had loaded.
TEST(CutPreset, TheOneTheBrowserOpensOnIsRefusedTooAndSoWhenChosen) {
	if (!card) {
		return;
	}
	preset("SYNTHS/!CUT.XML", synthCuts()[2].text);
	Kit* const kit = aKit();
	clip(0)->backedUpInstrumentDirPath[size_t(OutputType::SYNTH)].clear();
	clip(0)->backedUpInstrumentName[size_t(OutputType::SYNTH)].clear();
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, kit, clip(0));
	CHECK(openUI(&loadInstrumentPresetUI));
	refused("opened", clip(0), kit, "ZZKA");
	clearPopup();
	press(deluge::hid::button::SELECT_ENC);
	refused("chosen", clip(0), kit, "ZZKA");
	POINTERS_EQUAL(&loadInstrumentPresetUI, getCurrentUI());
}

TEST(CutPreset, ASynthForAKitsRowIsRefusedAndTheRowKeepsItsDrum) {
	if (!card) {
		return;
	}
	Kit* const kit = aKit();
	auto* const drum = static_cast<SoundDrum*>(kit->firstDrum);
	drum->path.set("SYNTHS");
	drum->drumName = "ZZPA";
	int32_t index = 0;
	NoteRow* row = clip(0)->getNoteRowForDrum(drum, &index);
	CHECK(row != nullptr);
	preset("SYNTHS/ZZPC.XML", wholeSynth());
	for (Cut const& cut : synthCuts()) {
		preset("SYNTHS/ZZPB.XML", cut.text);
		auto* const was = static_cast<SoundDrum*>(row->drum);
		loadInstrumentPresetUI.setupLoadSynthToKit(kit, clip(0), was, row, index); // as an audition pad held, and SYNTH
		CHECK(openUI(&loadInstrumentPresetUI));
		clearPopup();
		auto* const before = static_cast<SoundDrum*>(row->drum); // the browser loads the one it opens on again
		getCurrentUI()->selectEncoderAction(1);
		refused(cut.where, clip(0), kit, "ZZKA");
		POINTERS_EQUAL_TEXT(before, static_cast<SoundDrum*>(row->drum), cut.where);
		STRCMP_EQUAL_TEXT("ZZPA", before->drumName.c_str(), cut.where);
		LONGS_EQUAL_TEXT(3, drumsOf(kit), cut.where); // with the row's from before the browser, for Back (engine patch 0103)
		press(deluge::hid::button::BACK);
		POINTERS_EQUAL_TEXT(was, static_cast<SoundDrum*>(row->drum), cut.where);
		LONGS_EQUAL_TEXT(2, drumsOf(kit), cut.where);
		clearPopup();
	}
	loadInstrumentPresetUI.setupLoadSynthToKit(kit, clip(0), static_cast<SoundDrum*>(row->drum), row, index);
	CHECK(openUI(&loadInstrumentPresetUI));
	getCurrentUI()->selectEncoderAction(2);
	STRCMP_EQUAL("ZZPC", static_cast<SoundDrum*>(row->drum)->drumName.c_str());
}

// Load held on the preset the track has, and Clone: that reads the file, which was cut off since.
TEST(CutPreset, ACloneOfOneIsRefused) {
	if (!card) {
		return;
	}
	Output const* const was = clip(0)->output;
	browse();
	preset("SYNTHS/ZZPA.XML", synthCuts()[2].text);
	FilePointer pointer{};
	CHECK(StorageManager::fileExists("SYNTHS/ZZPA.XML", &pointer));
	loadInstrumentPresetUI.getCurrentFileItem()->filePointer = pointer; // as LoadInstrumentPresetUI::timerCallback() does
	CHECK(loadInstrumentPresetUI.performLoad(true) != Error::NONE);
	POINTERS_EQUAL(was, clip(0)->output);
	LONGS_EQUAL(2, currentSong->getNumOutputs());
}

// The Master encoder in a clip, and in song view with a clip or a track held.
TEST(CutPreset, TurnedToWithNoBrowserItIsRefused) {
	if (!card) {
		return;
	}
	for (Cut const& cut : synthCuts()) {
		preset("SYNTHS/ZZPB.XML", cut.text);
		Output* const was = clip(0)->output;
		view.navigateThroughPresetsForInstrumentClip(1, stack(clip(0)));
		refused(cut.where, clip(0), was, "ZZPA");
		clearPopup();
		POINTERS_EQUAL_TEXT(was, currentSong->navigateThroughPresetsForInstrument(was, 1), cut.where);
		refused(cut.where, clip(0), was, "ZZPA");
		clearPopup();
	}
	preset("SYNTHS/ZZPB.XML", wholeSynth());
	view.navigateThroughPresetsForInstrumentClip(1, stack(clip(0)));
	STRCMP_EQUAL("ZZPB", clip(0)->output->name.get());
	STRCMP_EQUAL("", popup().c_str());
}

// Nobody chose the preset of a new track, or of one that changes its type: it is the next free one on the card, and one cut
// off is passed over. Refused there, it would be in the way of every new track until its file was mended.
TEST(CutPreset, ANewTrackPassesOverIt) {
	if (!card) {
		return;
	}
	preset("SYNTHS/!CUT.XML", synthCuts()[2].text);
	preset("SYNTHS/!WHOLE.XML", wholeSynth());
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
	currentSong->songViewYScroll = 0;
	changeRootUI(&sessionView);
	sessionView.padAction(3, 2, 127);
	sessionView.padAction(3, 2, 0);
	LONGS_EQUAL(3, currentSong->sessionClips.getNumElements());
	LONGS_EQUAL(3, currentSong->getNumOutputs());
	int found = 0;
	for (int i = 0; i < 3; i++) {
		found += std::string(clip(i)->output->name.get()) == "!WHOLE";
	}
	LONGS_EQUAL(1, found);
	CHECK(popup() != kMessage);
}

TEST(CutPreset, ATrackThatChangesItsTypePassesOverIt) {
	if (!card) {
		return;
	}
	preset("KITS/!CUT.XML", kitCuts()[1].text);
	preset("KITS/!WHOLE.XML", wholeKit(3));
	InstrumentClip* const of = clip(0);
	CHECK(view.changeOutputType(OutputType::KIT, stack(of))); // as Load and Kit do in the clip
	STRCMP_EQUAL("!WHOLE", of->output->name.get());
	LONGS_EQUAL(3, drumsOf(of->output));
	CHECK(currentSong->changeOutputType(static_cast<Instrument*>(clip(1)->output), OutputType::KIT) != nullptr);
	CHECK(std::string(clip(1)->output->name.get()) != "!CUT");
}

// Back out of the browser reads the first preset's file again, if the track had it from there and nothing was changed.
// That file was cut off meanwhile: the track keeps the one tried last, whole, and the player is told.
TEST(CutPreset, BackToOneCutOffMeanwhileSaysSo) {
	if (!card) {
		return;
	}
	preset("SYNTHS/ZZPB.XML", wholeSynth());
	preset("SYNTHS/ZZPC.XML", wholeSynth());
	static_cast<Instrument*>(clip(0)->output)->editedByUser = false; // so it isn't kept in memory
	browse();
	getCurrentUI()->selectEncoderAction(1);
	getCurrentUI()->selectEncoderAction(1);
	STRCMP_EQUAL("ZZPC", clip(0)->output->name.get());
	Output const* const last = clip(0)->output;
	preset("SYNTHS/ZZPA.XML", synthCuts()[2].text);
	clearPopup();
	press(deluge::hid::button::BACK);
	refused("back", clip(0), last, "ZZPC");
	POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
}

// What a Deluge wrote completely loads, however it ends, and whatever firmware it is from.
TEST(CutPreset, WholePresetsLoad) {
	if (!card) {
		return;
	}
	std::string const versions = "<firmwareVersion>1.2.0</firmwareVersion>\n<earliestCompatibleFirmware>1.2.0"
	                             "</earliestCompatibleFirmware>\n";
	auto const old = [&versions](std::string text) { // its versions as elements before the sound or kit
		text.erase(text.find(kVersions), std::string(kVersions).size());
		return text.insert(text.find('\n') + 1, versions);
	};
	auto const oldest = [](std::string text) { // what a synth's outermost element was called
		text.replace(text.find("<sound"), 6, "<synth");
		return text.replace(text.rfind("</sound"), 7, "</synth");
	};
	auto const load = [this](OutputType type, std::string const& text, char const* what) {
		preset("SYNTHS/ZZPB.XML", text);
		FilePointer pointer{};
		CHECK_TEXT(StorageManager::fileExists("SYNTHS/ZZPB.XML", &pointer), what);
		String presetName;
		String folder;
		presetName.set("ZZPB");
		folder.set("SYNTHS");
		Instrument* loaded = nullptr;
		CHECK_TEXT(StorageManager::loadInstrumentFromFile(currentSong, nullptr, type, false, &loaded, &pointer, &presetName,
		                                                  &folder)
		               == Error::NONE,
		           what);
		if (type == OutputType::KIT) {
			LONGS_EQUAL_TEXT(3, drumsOf(loaded), what);
		}
		currentSong->deleteOutput(loaded);
	};
	for (bool const kit : {false, true}) {
		std::string const whole = kit ? wholeKit(3) : wholeSynth();
		OutputType const type = kit ? OutputType::KIT : OutputType::SYNTH;
		load(type, whole, "as written");
		load(type, whole.substr(0, whole.size() - 1), "no last line end");
		load(type, whole + "  \r\n\r\n\t", "blanks");
		load(type, whole + std::string(3000, '\0'), "zeros");
		load(type, whole + std::string(3000, '\n'), "line ends");
		load(type, whole + "<!-- " + std::string(3000, 'x') + " -->\n", "a long comment after it");
		load(type, old(whole), "old firmware");
	}
	load(OutputType::SYNTH, oldest(old(wholeSynth())), "the oldest firmware");
}

TEST(CutPreset, TheBrowserReadsAJsonSynthByItsExtension) {
	if (!card) {
		return;
	}
	preset("SYNTHS/ZZPB.jSoN", jsonSynth());
	browse();
	clearPopup();
	getCurrentUI()->selectEncoderAction(1);
	STRCMP_EQUAL("ZZPB", clip(0)->output->name.get());
	CHECK_EQUAL(7, static_cast<SoundInstrument*>(clip(0)->output)->transpose);
	STRCMP_EQUAL("", popup().c_str());
	String path;
	CHECK(loadInstrumentPresetUI.getCurrentFilePath(&path) == Error::NONE);
	CHECK(path.equalsCaseIrrespective("SYNTHS/ZZPB.jSoN"));
}

TEST(CutPreset, AJsonSynthLoadsIntoAKitRow) {
	if (!card) {
		return;
	}
	Kit* const kit = aKit();
	auto* const drum = static_cast<SoundDrum*>(kit->firstDrum);
	drum->path.set("SYNTHS");
	drum->drumName = "ZZPA";
	int32_t index = 0;
	NoteRow* row = clip(0)->getNoteRowForDrum(drum, &index);
	CHECK(row != nullptr);
	preset("SYNTHS/ZZPB.json", jsonSynth());
	loadInstrumentPresetUI.setupLoadSynthToKit(kit, clip(0), drum, row, index);
	CHECK(openUI(&loadInstrumentPresetUI));
	getCurrentUI()->selectEncoderAction(1);
	auto* const loaded = static_cast<SoundDrum*>(row->drum);
	STRCMP_EQUAL("ZZPB", loaded->drumName.c_str());
	CHECK_EQUAL(7, loaded->transpose);
}

TEST(CutPreset, AJsonPresetOpenedByPathIsCheckedForACutToo) {
	if (!card) {
		return;
	}
	char const* const path = "SYNTHS/ZZPB.JSON";
	preset(path, R"({"sound": {"transpose": 7, "defaultParams": )");
	FilePointer pointer{};
	CHECK(StorageManager::fileExists(path, &pointer));
	CHECK(StorageManager::openInstrumentFile(OutputType::SYNTH, &pointer) == Error::PRESET_FILE_CUT_OFF);
}

// A sound without parameters is corrupt, even in JSON.
TEST(CutPreset, AJsonPresetIsNotCalledCutOff) {
	if (!card) {
		return;
	}
	preset("SYNTHS/ZZPB.Json", "{\"sound\": {\n\t\"polyphonic\": \"poly\"}}");
	Output const* const was = clip(0)->output;
	browse();
	clearPopup();
	getCurrentUI()->selectEncoderAction(1);
	press(deluge::hid::button::SELECT_ENC);
	STRCMP_EQUAL("File corrupted", popup().c_str());
	POINTERS_EQUAL(was, clip(0)->output);
}

// What the look adds to the loading of a big kit, against the load itself without its samples.
TEST(CutPreset, TheLookAtABigKitIsShort) {
	if (!card) {
		return;
	}
	preset("KITS/ZZKB.XML", wholeKit(128));
	FilePointer pointer{};
	CHECK(StorageManager::fileExists("KITS/ZZKB.XML", &pointer));
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, "KITS/ZZKB.XML", FA_READ));
	double look = 0;
	for (int i = 0; i < 20; i++) {
		auto const before = std::chrono::steady_clock::now();
		CHECK_FALSE(hosted::cutOff(file));
		look = std::max(look, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count());
	}
	unsigned const size = f_size(&file);
	f_close(&file);
	String presetName;
	String folder;
	presetName.set("ZZKB");
	folder.set("KITS");
	Instrument* kit = nullptr;
	auto const before = std::chrono::steady_clock::now();
	CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::KIT, false, &kit, &pointer, &presetName,
	                                             &folder)
	      == Error::NONE);
	double const load = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
	LONGS_EQUAL(128, drumsOf(kit));
	currentSong->deleteOutput(kit);
	printf("a kit of 128 drums, %u bytes: the look %.3f ms at most, the load %.1f ms\n", size, look, load);
	CHECK(look < 20);
}

// A sound of a hosted engine that gets no memory: it came in as a plain FM synth without a word, and the next save kept that. It is
// refused in the words the firmware has for it (engine patch 0112), and with memory again it loads.
TEST(CutPreset, OneWhoseEngineGetsNoMemoryIsRefusedByEachWayAndLoadsLater) {
	if (!card) {
		return;
	}
	auto const hosted = [](std::string text) {
		for (size_t at = 0; (at = text.find("lpfMode=", at)) != std::string::npos; at += 40) {
			text.insert(at, "hostedEngine=\"fm1-8p\" ");
		}
		return text;
	};
	preset("SYNTHS/ZZPB.XML", hosted(wholeSynth()));
	Output* const was = clip(0)->output;
	{
		hosted::Slot::NoMemoryForTest const none(hosted::Slot::Lack::ENGINES);
		browse();
		clearPopup();
		getCurrentUI()->selectEncoderAction(1);
		refused("in the browser", clip(0), was, "ZZPA", kNoMemory);
		closeAll();
		clearPopup();
		view.navigateThroughPresetsForInstrumentClip(1, stack(clip(0)));
		refused("turned to", clip(0), was, "ZZPA", kNoMemory);
		clearPopup();
		// and a song, which leaves the one that plays
		std::string const song = hosted(SongFile(120).synth("type=\"sine\"", "", "").text());
		CHECK(song.find("hostedEngine") != std::string::npos);
		preset("SONGS/ZZPS.XML", song);
		Song const* const played = currentSong;
		loadSong("SONGS/ZZPS.XML");
		STRCMP_EQUAL(kNoMemory, popup().c_str());
		POINTERS_EQUAL(played, currentSong);
		CHECK(playbackHandler.isEitherClockActive());
		closeAll();
		up(clip(0));
	}
	view.navigateThroughPresetsForInstrumentClip(1, stack(clip(0)));
	STRCMP_EQUAL("ZZPB", clip(0)->output->name.get());
	CHECK(static_cast<SoundInstrument*>(clip(0)->output)->hosted_.kind() == hosted::Kind::FM1_8P);

	Kit* const kit = aKit();
	auto* const drum = static_cast<SoundDrum*>(kit->firstDrum);
	drum->path.set("SYNTHS");
	drum->drumName = "ZZPA";
	int32_t index = 0;
	NoteRow* const row = clip(0)->getNoteRowForDrum(drum, &index);
	CHECK(row != nullptr);
	loadInstrumentPresetUI.setupLoadSynthToKit(kit, clip(0), drum, row, index);
	CHECK(openUI(&loadInstrumentPresetUI));
	clearPopup();
	auto* const before = row->drum;
	{
		hosted::Slot::NoMemoryForTest const none(hosted::Slot::Lack::ENGINES);
		getCurrentUI()->selectEncoderAction(1);
	}
	refused("for a kit's row", clip(0), kit, "ZZKA", kNoMemory);
	POINTERS_EQUAL(before, row->drum);
}
