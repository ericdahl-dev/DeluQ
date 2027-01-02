// Kits with memory short: it runs out at each piece asked for in turn, and what was begun is then done as a whole, or the song and
// the memory are as they were and the player is told.
//  - A folder of samples made into a kit ("ALL" in the sample browser). Without memory half way it kept its list of the samples and
//    the samples themselves for good, and left the kit with some of the drums (engine patch 0173).
//  - Another kit for a track of several clips, and for one clip alone. Each clip's rows have parameters of their own, copied for all
//    but the first. Without memory for a copy the engine froze (E101; engine patch 0174).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "filled_memory.h"
#include "gui/menu_item/file_selector.h"
#include "gui/ui/browser/sample_browser.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/ui/menus.h"
#include "gui/ui/sound_editor.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "gui/menu_item/patched_param/integer.h"
#include "gui/views/view.h"
#include "hid/display/display.h"
#include "io/midi/midi_device.h"
#include "io/midi/midi_device_manager.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/model_stack.h"
#include "model/note/note_row.h"
#include "model/sample/sample.h"
#include "modulation/params/param_set.h"
#include "modulation/patch/patch_cable_set.h"
#include "popup_text.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_drum.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/multi_range/multisample_range.h"
#include <array>
#include <cstdio>
#include <string>
#include <vector>

using namespace sampled_song;

// menus.cpp's, which menus.h doesn't declare.
namespace deluge::gui {
extern menu_item::patched_param::Integer volumeMenu;
}

namespace {
namespace params = deluge::modulation::params;
constexpr char const* kFolder = "SAMPLES/ZZKITDIR";
constexpr char const* kVelocityCable =
    "<patchCables>\n<patchCable source=\"velocity\" destination=\"volume\" amount=\"0x3FFFFFE8\" />\n</patchCables>\n";
constexpr char const* kLongName = "CYMBAL WITH A LONG NAME";

/// A drum with a cutoff of its own, as in a kit's file, or without params, as most in a song: its rows have them.
std::string drum(std::string const& name, std::string const& osc = "type=\"sine\" />", bool withParams = true) {
	return "<sound name=\"" + name
	       + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 " + osc
	       + "\n<osc2 type=\"sine\" />\n"
	       + (withParams ? "<defaultParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" "
	                       "lpfFrequency=\"0x20000000\">\n" + std::string(kVelocityCable) + "</defaultParams>\n"
	                     : "")
	       + "</sound>\n";
}
std::string songsDrum(std::string const& name) {
	return drum(name, "type=\"sine\" />", false);
}
std::string kitInSong(std::string const& name, std::string const& drums) {
	return "<kit presetName=\"" + name + "\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	       + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n";
}
/// A clip of this kit, with a row for each of its first drums: notes in the first three, this cutoff in all.
std::string clipOf(std::string const& kit, int drums, std::string const& cutoff) {
	std::string rows;
	for (int i = 0; i < drums; i++) {
		rows += "<noteRow drumIndex=\"" + std::to_string(i) + "\"" + (i < 3 ? " noteData=\"0x00000000000000306414\"" : "")
		        + ">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\""
		        + cutoff + "\">\n" + kVelocityCable + "</soundParams>\n</noteRow>\n";
	}
	return "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"" + kit
	       + "\" instrumentPresetFolder=\"KITS\" isPlaying=\"0\" isSoloing=\"0\" length=\"192\" section=\"0\" affectEntire=\"0\">\n"
	         "<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	       + rows + "</noteRows>\n</instrumentClip>\n";
}
/// A song of a synth and these kits and clips.
std::string songOf(std::string const& kits, std::string const& clips) {
	std::string text = SongFile(120).synth("type=\"sine\"", "", "").text();
	text.insert(text.find("</instruments>"), kits);
	text.insert(text.find("</sessionClips>"), clips);
	return text;
}
std::string popup() {
	popup_text::State const state = popup_text::slot().read();
	return state.kind == popup_text::Kind::popup ? std::string(state.text.data()) : std::string();
}
void clearPopup() {
	display->removeWorkingAnimation();
	display->cancelPopup();
}
/// What the engine's own memory holds: every block but the samples' clusters and the like, which can be given up.
uint64_t memoryInUse() {
	uint64_t used = 0;
	for (int r = 0; r < NUM_MEMORY_REGIONS; r++) {
		MemoryRegion& region = GeneralMemoryAllocator::get().regions[r];
		if (r == MEMORY_REGION_STEALABLE || region.start == 0 || region.end <= region.start) {
			continue;
		}
		for (uint32_t at = region.start + 8; at < region.end;) {
			uint32_t const header = *reinterpret_cast<uint32_t*>(at - 4);
			used += (header & SPACE_TYPE_MASK) == SPACE_HEADER_EMPTY ? 0 : (header & SPACE_SIZE_MASK);
			at += (header & SPACE_SIZE_MASK) + 8;
		}
	}
	return used;
}
InstrumentClip* clip(int index) {
	return static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(index));
}
std::vector<SoundDrum*> drumsOf(Output* kit) {
	std::vector<SoundDrum*> all;
	for (Drum* each = static_cast<Kit*>(kit)->firstDrum; each != nullptr; each = each->next) {
		all.push_back(static_cast<SoundDrum*>(each));
	}
	return all;
}
int32_t cutoff(NoteRow* row) {
	return row->paramManager.getPatchedParamSet()->getClipValue(params::LOCAL_LPF_FREQ);
}
/// A row's place in memory, which the sound menu or the gold knobs work on, is that of a row of this clip.
bool isARowOf(InstrumentClip* of, ParamManager const* paramManager) {
	for (int i = 0; i < of->noteRows.getNumElements(); i++) {
		if (&of->noteRows.getElement(i)->paramManager == paramManager) {
			return true;
		}
	}
	return false;
}
/// The clip has one row for each of its kit's drums, with parameters whose cables are patched, and this many have notes.
void wholeClip(InstrumentClip* of, int withNotes, char const* when) {
	int notes = 0;
	for (int i = 0; i < of->noteRows.getNumElements(); i++) {
		NoteRow* const row = of->noteRows.getElement(i);
		CHECK_TEXT(row->drum != nullptr && row->paramManager.containsAnyMainParamCollections(), when);
		notes += row->hasNoNotes() ? 0 : 1;
		// Without the table of what is patched where, velocity has no say in how loud the drum is
		PatchCableSet* const cables = row->paramManager.getPatchCableSet();
		CHECK_TEXT(cables->numPatchCables > 0, when);
		CHECK_TEXT(cables->getDestinationForParam(params::LOCAL_VOLUME) != nullptr, when);
	}
	LONGS_EQUAL_TEXT(withNotes, notes, when);
	for (SoundDrum* const each : drumsOf(of->output)) {
		CHECK_TEXT(of->getNoteRowForDrum(each) != nullptr, when);
	}
	LONGS_EQUAL_TEXT(drumsOf(of->output).size(), of->noteRows.getNumElements(), when);
}
} // namespace

TEST_GROUP(KitMemoryShort) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	std::vector<std::string> written;

	void setup() override {
		if (!card) {
			return;
		}
		mountTheCard();
		for (char const* folder : {"KITS", kFolder}) {
			FRESULT const made = f_mkdir(folder);
			CHECK(made == FR_OK || made == FR_EXIST);
		}
	}
	void teardown() override {
		if (!card) {
			return;
		}
		closeAll();
		clearPopup();
		changeRootUI(&sessionView);
		for (std::string const& path : written) {
			f_unlink(path.c_str());
		}
	}
	static void closeAll() {
		while (getCurrentUI() != nullptr && getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
	}
	void put(std::string const& path, std::string const& text) {
		writeCardFile(path, text.data(), text.size());
		written.push_back(path);
	}
	/// The song loaded, and this clip's view up.
	static void load(int clipUp) {
		closeAll();
		loadSong("SONGS/ZZKMS.XML");
		currentSong->setCurrentClip(clip(clipUp));
		changeRootUI(&instrumentClipView);
		host_main::run(0.02);
		clearPopup();
	}
	static std::string saved() {
		char const* const path = "SONGS/ZZKMSAVE.XML";
		f_unlink(path);
		CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
		currentSong->writeToFile();
		CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
		      == Error::NONE);
		std::string const text = readCardFile(path);
		f_unlink(path);
		return text;
	}
	/// Where two texts part, for a failing test's message.
	static void same(std::string const& expected, std::string const& actual, char const* when) {
		size_t at = 0;
		while (at < expected.size() && at < actual.size() && expected[at] == actual[at]) {
			at++;
		}
		size_t const from = at < 80 ? 0 : at - 80;
		STRCMP_EQUAL_TEXT(expected.substr(from, 200).c_str(), actual.substr(from, 200).c_str(), when);
	}

	/// The sample browser up for the first drum of the kit in clip 1, in the folder.
	static void browse() {
		sampleBrowser.lastFilePathLoaded.set((std::string(kFolder) + "/HAT VEL40.WAV").c_str());
		InstrumentClip* const of = clip(1);
		static_cast<Kit*>(of->output)->selectedDrum = of->noteRows.getElement(0)->drum;
		of->affectEntire = false;
		view.setActiveModControllableTimelineCounter(of);
		CHECK(soundEditor.setup(of, nullptr, 0, SoundEditor::KitTarget::DRUM));
		CHECK(openUI(&soundEditor));
		soundEditor.enterSubmenu(&deluge::gui::menu_item::file0SelectorMenu); // As from the oscillator's menu
		POINTERS_EQUAL(&sampleBrowser, getCurrentUI());
		sampleBrowser.currentDir.set(kFolder); // For a sampled drum it opens where that drum's sample is
		clearPopup();
	}
	/// No sample of the folder is held by anything.
	static void noneHeld(char const* when) {
		for (int e = 0; e < audioFileManager.audioFiles.getNumElements(); e++) {
			auto* const file = static_cast<AudioFile*>(audioFileManager.audioFiles.getElement(e));
			if (std::string(file->filePath.get()).starts_with(kFolder)) {
				LONGS_EQUAL_TEXT(0, file->numReasonsToBeLoaded, (std::string(when) + ", " + file->filePath.get()).c_str());
			}
		}
	}
	void folder() {
		int pitch = 200;
		for (std::string const name : {"KICK RR1", "KICK RR2", "HAT VEL40", "HAT VEL100", "SNARE", kLongName}) {
			std::vector<uint8_t> const wav = wavFile(0.05, sine(pitch += 50), {});
			put(std::string(kFolder) + "/" + name + ".WAV", std::string(wav.begin(), wav.end()));
		}
	}
	void folderIntoAKit(std::string const& osc) {
		put("SONGS/ZZKMS.XML", songOf(kitInSong("ZZK0", drum("FIRST", osc)), clipOf("ZZK0", 1, "0x30000000")));
		withEachPieceMore(false);
		withEachPieceMore(true); // the files are known by now: a try that fails adds nothing to what the engine keeps of them
	}
	/// The folder is made into a kit again and again, with one piece of memory more each time, until all are given.
	void withEachPieceMore(bool filesKnown) {
		load(1);
		browse();
		std::string const before = saved();
		SoundDrum* const first = drumsOf(clip(1)->output)[0];
		int refusals = 0;
		uint32_t asked = 1;
		for (uint32_t given = 0; given <= asked; given++) {
			std::string const when = std::to_string(given) + " pieces given";
			auto const tried = [&] {
				filled_memory::RefusedAfter const refused(given);
				bool const done = sampleBrowser.importFolderAsKit();
				asked = filled_memory::RefusedAfter::requests();
				return done;
			};
			if (!tried()) {
				refusals++;
				STRCMP_EQUAL_TEXT("Insufficient RAM", popup().c_str(), when.c_str());
				clearPopup();
				LONGS_EQUAL_TEXT(1, drumsOf(clip(1)->output).size(), when.c_str());
				POINTERS_EQUAL_TEXT(first, drumsOf(clip(1)->output)[0], when.c_str());
				noneHeld(when.c_str());
				same(before, saved(), when.c_str());
				POINTERS_EQUAL_TEXT(&sampleBrowser, getCurrentUI(), when.c_str());
				if (filesKnown) { // Again: it leaves no more behind
					uint64_t const used = memoryInUse();
					CHECK_FALSE_TEXT(tried(), when.c_str());
					clearPopup();
					UNSIGNED_LONGS_EQUAL_TEXT(used, memoryInUse(), when.c_str());
				}
				continue;
			}
			STRCMP_EQUAL_TEXT("", popup().c_str(), when.c_str());
			wholeKitOfTheFolder(when.c_str());
			load(1);
			browse();
		}
		printf("a folder into a kit: %d pieces, refused %d times\n", int(asked), refusals);
		CHECK(refusals > 15);
	}
	static void wholeKitOfTheFolder(char const* when) {
		std::vector<SoundDrum*> const has = drumsOf(clip(1)->output);
		LONGS_EQUAL_TEXT(4, has.size(), when);
		wholeClip(clip(1), 1, when);
		char const* const names[] = {kLongName, "HAT", "KICK", "SNARE"};
		int const takes[] = {1, 2, 2, 1};
		for (int i = 0; i < 4; i++) {
			STRCMP_EQUAL_TEXT(names[i], has[i]->drumName.c_str(), when);
			Source& source = has[i]->sources[0];
			CHECK_TEXT(source.oscType == OscType::SAMPLE, when);
			LONGS_EQUAL_TEXT(1, source.ranges.getNumElements(), when);
			auto* const range = static_cast<MultisampleRange*>(source.ranges.getElement(0));
			LONGS_EQUAL_TEXT(takes[i] - 1, range->rrCount, when);
			CHECK_TEXT((range->rrMode == MultisampleRange::RRMode::Velocity) == (i == 1), when);
			for (int slot = 0; slot < takes[i]; slot++) {
				SampleHolderForVoice* const holder = range->getVariantHolder(slot);
				CHECK_TEXT(holder != nullptr && holder->audioFile != nullptr, when);
				// The zone's own hold alone: the one for the time of the import is gone
				LONGS_EQUAL_TEXT(1, holder->audioFile->numReasonsToBeLoaded, when);
			}
		}
	}

	static int32_t volume(NoteRow* row) {
		return row->paramManager.getPatchedParamSet()->getClipValue(params::GLOBAL_VOLUME_POST_FX);
	}
	static void tap(deluge::hid::Button button) {
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
		host_main::run(0.02);
	}
};

TEST(KitMemoryShort, AFolderMadeIntoAKitFromASynthDrum) {
	if (!card) {
		return;
	}
	folder();
	folderIntoAKit("type=\"saw\" />");
}

TEST(KitMemoryShort, AFolderMadeIntoAKitFromASampledDrum) {
	if (!card) {
		return;
	}
	folder();
	std::string const has = putWav("ZZKITHAD", 0.05, sine(900));
	folderIntoAKit("type=\"sample\" loopMode=\"1\" reversed=\"0\" timeStretchEnable=\"0\" timeStretchAmount=\"0\" fileName=\"" + has
	               + "\">\n<zone startSamplePos=\"0\" endSamplePos=\"2000\" />\n</osc1>");
}

// The player goes back to the menu that the browser was opened from, and turns the drum's volume there, and a gold knob. Both are the
// drum's whose row is in the clip, though the rows have moved in memory to make room for the new ones.
TEST(KitMemoryShort, TheMenuAndTheKnobsKeepTheirDrumAsAFolderIsMadeIntoAKit) {
	if (!card) {
		return;
	}
	folder();
	put("SONGS/ZZKMS.XML", songOf(kitInSong("ZZK0", drum("FIRST")), clipOf("ZZK0", 1, "0x30000000")));
	load(1);
	browse();
	sampleBrowser.scrollFinished(); // the sample's waveform is in: no PIC is here to say so
	LONGS_EQUAL(UI_MODE_NONE, currentUIMode);
	filled_memory::NoiseInWhatIsFreed const noise;
	CHECK(sampleBrowser.importFolderAsKit());
	POINTERS_EQUAL(&soundEditor, getCurrentUI());
	wholeKitOfTheFolder("imported");
	NoteRow* const row = clip(1)->noteRows.getElement(0);
	POINTERS_EQUAL(&row->paramManager, soundEditor.currentParamManager);
	POINTERS_EQUAL(&row->paramManager, view.activeModControllableModelStack.paramManager);
	POINTERS_EQUAL(row, view.activeModControllableModelStack.getNoteRowAllowNull());
	int32_t const before = volume(row);
	soundEditor.enterSubmenu(&deluge::gui::volumeMenu);
	getCurrentUI()->selectEncoderAction(-5);
	int32_t const turned = volume(row);
	CHECK(turned < before);
	tap(deluge::hid::button::BACK);
	int32_t const filter = cutoff(row);
	for (int i = 0; i < 2; i++) { // both knobs, whichever has the filter
		getCurrentUI()->modEncoderAction(i, -10);
	}
	host_main::run(0.1);
	CHECK(volume(row) != turned || cutoff(row) != filter);
}

// The browser's next kit, for a track of two clips. Whether it was taken or refused, both clips have the same, whole, and after
// Back the song is as it was.
TEST(KitMemoryShort, ATracksClipsChangeTheirKitTogether) {
	if (!card) {
		return;
	}
	put("SONGS/ZZKMS.XML", songOf(kitInSong("ZZK0", songsDrum("KICK") + songsDrum("SNARE") + songsDrum("TOM")),
	                              clipOf("ZZK0", 3, "0x10000000") + clipOf("ZZK0", 3, "0xE0000000")));
	std::string next = drum("SNARE") + drum(kLongName) + drum("KICK") + drum("HAT") + drum("COWBELL");
	put("KITS/ZZKA.XML", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<kit firmwareVersion=\"c1.4.0\" "
	                     "earliestCompatibleFirmware=\"4.1.0-alpha\">\n<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n"
	                     "</defaultParams>\n<soundSources>\n" + next + "</soundSources>\n</kit>\n");
	load(1);
	static_cast<Instrument*>(clip(1)->output)->editedByUser = true;
	filled_memory::NoiseInWhatIsFreed const noise;
	std::string before;
	int refusals = 0;
	auto const triedWith = [&](uint32_t given) {
		std::string const when = std::to_string(given) + " pieces given";
		loadInstrumentPresetUI.setupLoadInstrument(OutputType::KIT, static_cast<Instrument*>(clip(1)->output), nullptr);
		CHECK_TEXT(openUI(&loadInstrumentPresetUI), when.c_str());
		Output* const opened = clip(1)->output;
		clearPopup();
		// The gold knobs on a drum
		clip(1)->affectEntire = false;
		static_cast<Kit*>(opened)->selectedDrum = clip(1)->noteRows.getElement(1)->drum;
		view.setActiveModControllableTimelineCounter(clip(1));
		uint32_t requests = 0;
		{
			filled_memory::RefusedAfter const refused(given);
			getCurrentUI()->selectEncoderAction(1);
			requests = filled_memory::RefusedAfter::requests();
		}
		CHECK_FALSE_TEXT(AudioEngine::audioRoutineLocked, when.c_str());
		POINTERS_EQUAL_TEXT(clip(1)->output, clip(2)->output, when.c_str());
		CHECK_TEXT(currentSong->getOutputIndex(clip(1)->output) >= 0, when.c_str());
		for (int i : {1, 2}) {
			wholeClip(clip(i), 3, when.c_str());
		}
		if (clip(1)->output == opened) {
			refusals++;
			CHECK_TEXT(requests > given, when.c_str());
			STRCMP_EQUAL_TEXT("Insufficient RAM", popup().c_str(), when.c_str());
		}
		else {
			STRCMP_EQUAL_TEXT("ZZKA", clip(1)->output->name.get(), when.c_str());
			LONGS_EQUAL_TEXT(5, drumsOf(clip(1)->output).size(), when.c_str());
			for (int i : {1, 2}) {
				for (int row = 0; row < 5; row++) {
					LONGS_EQUAL_TEXT(0x20000000, cutoff(clip(i)->noteRows.getElement(row)), when.c_str());
				}
				for (char const* name : {"KICK", "SNARE"}) { // the notes went with the names
					Drum* const played = static_cast<Kit*>(clip(i)->output)->getDrumFromName(name);
					CHECK_FALSE_TEXT(clip(i)->getNoteRowForDrum(played)->hasNoNotes(), when.c_str());
				}
				for (SoundDrum* const old : drumsOf(opened)) { // what the old rows had is kept for Back
					CHECK_TEXT(currentSong->getBackedUpParamManagerForExactClip(old, clip(i)) != nullptr, when.c_str());
				}
			}
		}
		clearPopup();
		host_main::run(0.02);
		tap(deluge::hid::button::BACK);
		STRCMP_EQUAL_TEXT("ZZK0", clip(1)->output->name.get(), when.c_str());
		if (!before.empty()) {
			same(before, saved(), when.c_str());
		}
		return requests;
	};
	// Back gives the second clip's rows the first one's sound, with memory to spare too, and may leave a row in another place
	for (int i = 0; i < 3; i++) {
		triedWith(UINT32_MAX);
	}
	before = saved();
	uint32_t const all = triedWith(UINT32_MAX);
	CHECK(all > 20);
	for (uint32_t given = 0; given <= all; given++) {
		triedWith(given);
	}
	printf("another kit for two clips: %d pieces, refused %d times\n", int(all), refusals);
	CHECK(refusals > 15);
}

// With memory to spare: one clip's kick is bent, by a range of its own, and the other clip's isn't. Each keeps to that as the track
// gets another kit, and after Back. The bend went from the first clip's row to every other clip's that had none, as its parameters were
// copied from that row (before engine patch 0174).
TEST(KitMemoryShort, ABentDrumsBendStaysInItsClipAsTheKitChanges) {
	if (!card) {
		return;
	}
	std::string bent = clipOf("ZZK0", 2, "0x10000000");
	std::string const row = "<noteRow drumIndex=\"0\"";
	bent.replace(bent.find(row), row.size(), row + " bendRange=\"24\"");
	bent.insert(bent.find("</soundParams>") + 15, "<expressionData pitchBend=\"0x20000000\" />\n");
	put("SONGS/ZZKMS.XML",
	    songOf(kitInSong("ZZK0", songsDrum("KICK") + songsDrum("SNARE")), bent + clipOf("ZZK0", 2, "0xE0000000")));
	put("KITS/ZZKA.XML", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<kit firmwareVersion=\"c1.4.0\" "
	                     "earliestCompatibleFirmware=\"4.1.0-alpha\">\n<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n"
	                     "</defaultParams>\n<soundSources>\n" + drum("SNARE") + drum("KICK") + "</soundSources>\n</kit>\n");
	load(1);
	static_cast<Instrument*>(clip(1)->output)->editedByUser = true;
	auto const eachKeepsItsOwn = [](char const* when) {
		for (int i : {1, 2}) {
			auto* const kit = static_cast<Kit*>(clip(i)->output);
			for (char const* name : {"KICK", "SNARE"}) {
				std::string const where = std::string(when) + ", clip " + std::to_string(i) + ", " + name;
				NoteRow* const row = clip(i)->getNoteRowForDrum(kit->getDrumFromName(name));
				CHECK_TEXT(row != nullptr, where.c_str());
				ExpressionParamSet* const expression = row->paramManager.getExpressionParamSet();
				if (i == 1 && std::string(name) == "KICK") {
					CHECK_TEXT(expression != nullptr, where.c_str());
					LONGS_EQUAL_TEXT(24, expression->bendRanges[BEND_RANGE_FINGER_LEVEL], where.c_str());
					LONGS_EQUAL_TEXT(0x20000000, expression->params[0].getCurrentValue(), where.c_str());
				}
				else {
					POINTERS_EQUAL_TEXT(nullptr, expression, where.c_str());
				}
			}
		}
	};
	eachKeepsItsOwn("as loaded");
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::KIT, static_cast<Instrument*>(clip(1)->output), nullptr);
	CHECK(openUI(&loadInstrumentPresetUI));
	getCurrentUI()->selectEncoderAction(1);
	STRCMP_EQUAL("ZZKA", clip(2)->output->name.get());
	eachKeepsItsOwn("with the other kit");
	host_main::run(0.02);
	tap(deluge::hid::button::BACK);
	STRCMP_EQUAL("ZZK0", clip(2)->output->name.get());
	eachKeepsItsOwn("after Back");
}

// One clip alone goes to the kit of another track: it has that kit, whole, or it keeps its own.
TEST(KitMemoryShort, AClipGoesToAnotherTracksKitOrStays) {
	if (!card) {
		return;
	}
	put("SONGS/ZZKMS.XML",
	    songOf(kitInSong("ZZK0", songsDrum("KICK") + songsDrum("SNARE"))
	               + kitInSong("ZZK1", songsDrum("SNARE") + songsDrum(kLongName) + songsDrum("KICK") + songsDrum("HAT")),
	           clipOf("ZZK0", 2, "0x10000000") + clipOf("ZZK0", 2, "0xE0000000") + clipOf("ZZK1", 4, "0x30000000")));
	load(2);
	int refusals = 0;
	int withoutBendRange = 0;
	uint32_t asked = 1;
	for (uint32_t given = 0; given <= asked; given++) {
		std::string const when = std::to_string(given) + " pieces given";
		InstrumentClip* const moved = clip(2);
		Output* const from = moved->output;
		auto* const to = static_cast<Instrument*>(clip(3)->output);
		moved->affectEntire = false;
		static_cast<Kit*>(from)->selectedDrum = moved->noteRows.getElement(1)->drum;
		view.setActiveModControllableTimelineCounter(moved);
		CHECK_TEXT(isARowOf(moved, view.activeModControllableModelStack.paramManager), when.c_str());
		// A keyboard's pitch bend range comes along with a drum that is played from it
		MIDIDeviceManager::dinMIDIPorts.inputChannels[2].bendRange = 7;
		for (SoundDrum* const each : drumsOf(to)) {
			each->midiInput.cable = &MIDIDeviceManager::dinMIDIPorts;
			each->midiInput.channelOrZone = 2;
			each->midiInput.noteOrCC = 60;
		}
		std::string const before = saved();
		alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory;
		auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(moved);
		Error error;
		{
			filled_memory::NoiseInWhatIsFreed const noise;
			filled_memory::RefusedAfter const refused(given);
			error = moved->changeInstrument(stack, to, nullptr, InstrumentRemoval::DELETE_OR_HIBERNATE_IF_UNUSED, nullptr, true);
			asked = filled_memory::RefusedAfter::requests();
		}
		CHECK_FALSE_TEXT(AudioEngine::audioRoutineLocked, when.c_str());
		if (error != Error::NONE) {
			refusals++;
			CHECK_TEXT(error == Error::INSUFFICIENT_RAM, when.c_str());
			POINTERS_EQUAL_TEXT(from, moved->output, when.c_str());
			same(before, saved(), when.c_str());
			continue;
		}
		POINTERS_EQUAL_TEXT(to, moved->output, when.c_str());
		// What the gold knobs work on is still one of its rows, before the view is told of the new kit
		CHECK_TEXT(isARowOf(moved, view.activeModControllableModelStack.paramManager), when.c_str());
		wholeClip(moved, 2, when.c_str());
		// The one thing that may be missing is a drum's bend range. It is the keyboard's if there was memory for it
		for (int row = 0; row < 4; row++) {
			ExpressionParamSet* const expression = moved->noteRows.getElement(row)->paramManager.getExpressionParamSet();
			CHECK_TEXT(expression != nullptr || asked > given, when.c_str());
			if (expression != nullptr) {
				LONGS_EQUAL_TEXT(7, expression->bendRanges[BEND_RANGE_FINGER_LEVEL], when.c_str());
			}
			else {
				withoutBendRange++;
			}
		}
		for (int row = 0; row < 4; row++) {
			LONGS_EQUAL_TEXT(0x30000000, cutoff(moved->noteRows.getElement(row)), when.c_str());
		}
		load(2);
	}
	printf("another kit for one clip: %d pieces, refused %d times, %d rows without a bend range\n", int(asked), refusals,
	       withoutBendRange);
	CHECK(withoutBendRange > 0);
	CHECK(refusals > 3);
}

// A synth's clip whose track becomes a kit: its notes' rows, and those on the screen, get the drums.
TEST(KitMemoryShort, ASynthsClipGoesToAKitOrStays) {
	if (!card) {
		return;
	}
	std::string text = songOf(kitInSong("ZZK1", songsDrum("SNARE") + songsDrum(kLongName) + songsDrum("KICK") + songsDrum("HAT")),
	                          clipOf("ZZK1", 4, "0x30000000"));
	put("SONGS/ZZKMS.XML", text);
	load(0);
	int refusals = 0;
	int32_t rows = -1;
	int32_t scroll = 0;
	uint32_t asked = 1;
	filled_memory::NoiseInWhatIsFreed const noise;
	auto const triedWith = [&](uint32_t given) {
		std::string const when = std::to_string(given) + " pieces given";
		InstrumentClip* const moved = clip(0);
		Output* const from = moved->output;
		auto* const to = static_cast<Instrument*>(clip(1)->output);
		std::string const before = saved();
		alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory;
		auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(moved);
		Error error;
		{
			filled_memory::RefusedAfter const refused(given);
			error = moved->changeInstrument(stack, to, nullptr, InstrumentRemoval::DELETE_OR_HIBERNATE_IF_UNUSED, nullptr, true);
			asked = filled_memory::RefusedAfter::requests();
		}
		if (error != Error::NONE) {
			refusals++;
			POINTERS_EQUAL_TEXT(from, moved->output, when.c_str());
			same(before, saved(), when.c_str());
			return;
		}
		wholeClip(moved, 0, when.c_str());
		if (rows == -1) {
			rows = moved->noteRows.getNumElements();
			scroll = moved->yScroll;
		}
		LONGS_EQUAL_TEXT(rows, moved->noteRows.getNumElements(), when.c_str());
		LONGS_EQUAL_TEXT(scroll, moved->yScroll, when.c_str());
		load(0);
	};
	triedWith(UINT32_MAX);
	uint32_t const all = asked;
	for (uint32_t given = 0; given <= all; given++) {
		triedWith(given);
	}
	printf("a kit for a synth's clip: %d pieces, refused %d times\n", int(all), refusals);
	CHECK(refusals > 3);
}
