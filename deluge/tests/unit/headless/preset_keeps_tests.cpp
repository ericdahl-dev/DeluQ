// What a preset saved and loaded again keeps: a kit's drum its choke group (engine patch 0104), and a synth, or a clip
// that is duplicated, the order its arpeggiator plays the notes in, with PATTERN as its note mode (engine patch 0105). And
// that what is on the card already plays as it did: a song, a kit, and a preset without these.
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/ui/save/save_kit_row_ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/button.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/model_stack.h"
#include "model/note/note_row.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include <algorithm>
#include <array>
#include <regex>
#include <string>
#include <tuple>
#include <vector>

using namespace sampled_song;

namespace {
constexpr char const* kPresetOfADrum = "SYNTHS/ZZHAT.XML";
constexpr char const* kFirstPattern = "00010203040506070001020304050607";
constexpr char const* kOtherPattern = "00000000000000000000000000000000";
constexpr char const* kPresetsPattern = "00000201000000000000000000000000";

std::string patternOf(ArpeggiatorSettings const& settings) {
	std::string text;
	for (int8_t place : settings.notePattern) {
		char hex[3];
		snprintf(hex, sizeof hex, "%02X", static_cast<uint8_t>(place));
		text += hex;
	}
	return text;
}
std::string arpeggiator(char const* pattern) {
	return std::string("<arpeggiator arpMode=\"arp\" mode=\"custom\" noteMode=\"pattern\" octaveMode=\"up\" numOctaves=\"1\" "
	                   "syncLevel=\"5\" gate=\"0\" notePattern=\"")
	       + pattern + "\" />\n";
}
/// Two synths' clips, each playing a chord with a pattern of its own.
std::string twoPatterns() {
	std::string text = SongFile(120)
	                       .synth("type=\"sine\"", "", SongFile::row(60, {{0, 384}}) + SongFile::row(64, {{0, 384}}) + SongFile::row(67, {{0, 384}}))
	                       .synth("type=\"sine\"", "", SongFile::row(72, {{0, 384}}) + SongFile::row(76, {{0, 384}}) + SongFile::row(79, {{0, 384}}))
	                       .text();
	size_t at = 0;
	for (char const* pattern : {kFirstPattern, kOtherPattern}) {
		at = text.find("<noteRows>", at);
		std::string const arp = arpeggiator(pattern);
		text.insert(at, arp);
		at += arp.size() + 1;
	}
	return text;
}
/// The same, both clips of the first synth, the second off.
std::string twoClipsOfOneSynth() {
	std::string text = twoPatterns();
	size_t const second = text.find("instrumentPresetName=\"1\"");
	text.replace(second, std::string("instrumentPresetName=\"1\"").size(), "instrumentPresetName=\"0\"");
	size_t const playing = text.find("isPlaying=\"1\"", second);
	text.replace(playing, std::string("isPlaying=\"1\"").size(), "isPlaying=\"0\"");
	return text;
}
} // namespace

TEST_GROUP(PresetKeeps) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	std::vector<std::string> written;
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};

	void setup() override {
		if (card) {
			mountTheCard();
		}
	}
	void teardown() override {
		if (!card) {
			return;
		}
		while (getCurrentUI() != nullptr && getCurrentUI() != getRootUI()) {
			getCurrentUI()->close();
		}
		changeRootUI(&sessionView);
		for (std::string const& path : written) {
			f_unlink(path.c_str());
		}
	}
	void put(std::string const& path, std::string const& text) {
		writeCardFile(path, text.data(), text.size());
		written.push_back(path);
	}
	static InstrumentClip* clip(int index) {
		return static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(index));
	}
	static void up(InstrumentClip * which) {
		currentSong->setCurrentClip(which);
		changeRootUI(&instrumentClipView);
		host_main::run(0.05);
	}
	static void press(deluge::hid::Button button) {
		getCurrentUI()->buttonAction(button, true, false);
		getCurrentUI()->buttonAction(button, false, false);
		POINTERS_EQUAL(&instrumentClipView, getCurrentUI());
		host_main::run(0.05);
	}
	/// DRUM KIT's song, its clip up. Its hats are the third and fourth rows, in choke group 2.
	static InstrumentClip* drumBeat() {
		loadSong("SONGS/DRUMBEAT.XML");
		CHECK(clip(0)->output->type == OutputType::KIT);
		up(clip(0));
		return clip(0);
	}
	/// See BackLeavesEachClipItsPattern. check: what must be so after each Back.
	template <typename Check>
	void backFromPresets(Check check) {
		std::string const text = twoClipsOfOneSynth();
		size_t const second = text.rfind("<arpeggiator");
		std::string const changed = std::regex_replace(text.substr(second), std::regex("octaveMode=\"up\" numOctaves=\"1\""),
		                                               "octaveMode=\"alt\" numOctaves=\"3\"");
		put("SONGS/ZZPATT.XML", text.substr(0, second) + changed);
		for (char const* name : {"ZZP1", "ZZP2"}) {
			put(std::string("SYNTHS/") + name + ".XML",
			    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" "
			    "earliestCompatibleFirmware=\"4.1.0-alpha\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
			    "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n"
			    "<defaultParams volume=\"0x4CCCCCA8\">\n</defaultParams>\n"
			        + arpeggiator(kPresetsPattern) + "</sound>\n");
		}
		for (bool fromTheArranger : {false, true}) {
			for (std::vector<int> const& turns : {std::vector<int>{1}, {1, 1}, {1, -1}}) {
				loadSong("SONGS/ZZPATT.XML");
				std::string const where = std::string(fromTheArranger ? "arranger" : "clip") + ", " + std::to_string(turns.size())
				                          + " turns, the last by " + std::to_string(turns.back());
				InstrumentClip* const first = clip(0);
				InstrumentClip* const second = clip(1);
				Output* const synth = first->output;
				POINTERS_EQUAL(synth, second->output);
				CHECK(!currentSong->isClipActive(second));
				check(first, second, "loaded");
				synth->name.set("ZZP0");
				static_cast<Instrument*>(synth)->dirPath.set("SYNTHS");
				static_cast<Instrument*>(synth)->editedByUser = true;
				up(second);
				loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, static_cast<Instrument*>(synth),
				                                           fromTheArranger ? nullptr : second);
				CHECK(openUI(&loadInstrumentPresetUI));
				for (int by : turns) {
					getCurrentUI()->selectEncoderAction(by);
				}
				STRCMP_EQUAL_TEXT(turns.back() < 0 ? "ZZP0" : turns.size() == 2 ? "ZZP2" : "ZZP1", second->output->name.get(),
				                  where.c_str());
				press(deluge::hid::button::BACK);
				POINTERS_EQUAL_TEXT(synth, first->output, where.c_str());
				POINTERS_EQUAL_TEXT(synth, second->output, where.c_str());
				check(first, second, where.c_str());
			}
		}
	}
	static SoundDrum* drumOf(InstrumentClip * of, int row) { return static_cast<SoundDrum*>(of->noteRows.getElement(row)->drum); }
	/// The row's drum saved as a preset, as its audition pad held and SAVE does. The file.
	std::string savedAsAPreset(InstrumentClip * of, int row) {
		drumOf(of, row)->path.set("SYNTHS");
		drumOf(of, row)->drumName = "ZZHAT";
		f_unlink(kPresetOfADrum);
		written.emplace_back(kPresetOfADrum);
		saveKitRowUI.setup(drumOf(of, row), &of->noteRows.getElement(row)->paramManager);
		CHECK(openUI(&saveKitRowUI));
		saveKitRowUI.enteredText.set("ZZHAT");
		CHECK(saveKitRowUI.performSave(true));
		host_main::run(0.05);
		up(of);
		return readCardFile(kPresetOfADrum);
	}
	/// The preset loaded onto a row, as its audition pad held, SYNTH and Load do.
	static void loadOnto(InstrumentClip * of, int row) {
		SoundDrum* const drum = drumOf(of, row);
		drum->path.set("SYNTHS");
		drum->drumName = "ZZHAT"; // where the browser opens
		loadInstrumentPresetUI.setupLoadSynthToKit(static_cast<Kit*>(of->output), of, drum, of->noteRows.getElement(row), row);
		CHECK(openUI(&loadInstrumentPresetUI));
		press(deluge::hid::button::SELECT_ENC);
		CHECK(drumOf(of, row) != drum);
	}
};

TEST(PresetKeeps, ADrumsPresetKeepsItsChokeGroup) {
	if (!card) {
		return;
	}
	InstrumentClip* const of = drumBeat();
	LONGS_EQUAL(2, drumOf(of, 3)->chokeGroup);
	savedAsAPreset(of, 3);
	loadOnto(of, 3);
	SoundDrum* const openHat = drumOf(of, 3);
	CHECK(openHat->polyphonic == PolyphonyMode::CHOKE);
	LONGS_EQUAL(2, openHat->chokeGroup);
	openHat->hosted_->noteOn(60, 127);
	static_cast<Kit*>(of->output)->choke(drumOf(of, 2)->chokeGroup); // what the closed hat's hit does first
	std::vector<int32_t> tail(2 * 2048, 0);
	openHat->hosted_.renderAdd(tail.data(), 2048);
	CHECK_FALSE(openHat->hosted_->sounding());
}

// A preset saved without its group before is loaded as it was, into group 1, and one of a drum in group 1 is the same file.
TEST(PresetKeeps, ADrumsPresetWithNoChokeGroupIsInTheFirst) {
	if (!card) {
		return;
	}
	InstrumentClip* const of = drumBeat();
	drumOf(of, 3)->chokeGroup = 1;
	std::string const file = savedAsAPreset(of, 3);
	CHECK(file.find("chokeGroup") == std::string::npos);
	loadOnto(of, 3);
	LONGS_EQUAL(1, drumOf(of, 3)->chokeGroup);
}

// It is a synth's preset too: a track with it has no choke group, and saves none.
TEST(PresetKeeps, ADrumsPresetWithAChokeGroupLoadsAsASynth) {
	if (!card) {
		return;
	}
	std::string text = savedAsAPreset(drumBeat(), 3);
	if (text.find("chokeGroup") == std::string::npos) {
		text.insert(text.find("polyphonic="), "chokeGroup=\"2\" ");
	}
	put(kPresetOfADrum, text);
	loadSong(SongFile(120).synth("type=\"sine\"", "", ""));
	FilePointer pointer{};
	CHECK(StorageManager::fileExists(kPresetOfADrum, &pointer));
	String name;
	String folder;
	name.set("ZZHAT");
	folder.set("SYNTHS");
	Instrument* synth = nullptr;
	CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::SYNTH, false, &synth, &pointer, &name, &folder)
	      == Error::NONE);
	auto* const sound = static_cast<SoundInstrument*>(synth);
	CHECK(sound->hosted_.kind() == hosted::Kind::DRUM);
	CHECK(sound->polyphonic == PolyphonyMode::CHOKE);
	currentSong->deleteOutput(synth);
}

TEST(PresetKeeps, ASynthsPresetPlaysThePatternItWasSavedWith) {
	if (!card) {
		return;
	}
	put("SONGS/ZZPATT.XML", twoPatterns());
	loadSong("SONGS/ZZPATT.XML");
	put("SYNTHS/ZZARP.XML",
	    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\" "
	    "polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
	    "<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n<defaultParams volume=\"0x4CCCCCA8\">\n</defaultParams>\n"
	        + arpeggiator(kPresetsPattern) + "</sound>\n");
	InstrumentClip* const of = clip(0);
	STRCMP_EQUAL(kFirstPattern, patternOf(of->arpSettings).c_str());
	of->backedUpInstrumentDirPath[size_t(OutputType::SYNTH)].set("SYNTHS");
	of->output->name.set("ZZARO"); // the browser opens beside it
	static_cast<Instrument*>(of->output)->dirPath.set("SYNTHS");
	static_cast<Instrument*>(of->output)->editedByUser = true;
	up(of);
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, static_cast<Instrument*>(of->output), of);
	CHECK(openUI(&loadInstrumentPresetUI));
	for (int i = 0; i < 20 && std::string(of->output->name.get()) != "ZZARP"; i++) {
		getCurrentUI()->selectEncoderAction(1);
	}
	STRCMP_EQUAL("ZZARP", of->output->name.get());
	CHECK(of->arpSettings.noteMode == ArpNoteMode::PATTERN);
	STRCMP_EQUAL(kPresetsPattern, patternOf(of->arpSettings).c_str());

	press(deluge::hid::button::BACK); // the track's own sound, and its own order
	STRCMP_EQUAL("ZZARO", of->output->name.get());
	STRCMP_EQUAL(kFirstPattern, patternOf(of->arpSettings).c_str());
	STRCMP_EQUAL(kOtherPattern, patternOf(clip(1)->arpSettings).c_str());
}

// A preset from before there were patterns, or with one cut short, has no order to give: the clip plays on in its own.
TEST(PresetKeeps, APresetWithoutAWholePatternLeavesTheClipItsOwn) {
	if (!card) {
		return;
	}
	std::string const whole = arpeggiator(kPresetsPattern);
	std::string const attribute = std::string(" notePattern=\"") + kPresetsPattern + "\"";
	std::string none = whole;
	none.erase(none.find(attribute), attribute.size());
	int file = 0;
	for (auto const& [name, arp] : {std::pair<char const*, std::string>{"none", none}, {"short", arpeggiator("00000201")},
	                                {"half a byte short", arpeggiator("0000020100000000000000000000000")},
	                                {"empty", arpeggiator("")}, {"no arpeggiator", ""}}) {
		put("SONGS/ZZPATT.XML", twoPatterns());
		loadSong("SONGS/ZZPATT.XML");
		std::string const preset = "ZZAR" + std::to_string(file++);
		put("SYNTHS/" + preset + ".XML",
		    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\" "
		    "polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		    "<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n<defaultParams volume=\"0x4CCCCCA8\">\n</defaultParams>\n"
		        + arp + "</sound>\n");
		InstrumentClip* const of = clip(0);
		of->output->name.set(("ZZAQ" + preset).c_str()); // the browser opens beside it
		static_cast<Instrument*>(of->output)->dirPath.set("SYNTHS");
		static_cast<Instrument*>(of->output)->editedByUser = true;
		up(of);
		loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, static_cast<Instrument*>(of->output), of);
		CHECK(openUI(&loadInstrumentPresetUI));
		for (int i = 0; i < 20 && of->output->name.get() != preset; i++) {
			getCurrentUI()->selectEncoderAction(1);
		}
		STRCMP_EQUAL_TEXT(preset.c_str(), of->output->name.get(), name);
		press(deluge::hid::button::SELECT_ENC);
		CHECK_TEXT((of->arpSettings.noteMode == ArpNoteMode::PATTERN) == !arp.empty(), name);
		STRCMP_EQUAL_TEXT(kFirstPattern, patternOf(of->arpSettings).c_str(), name);
	}
}

// On past a preset that has a pattern to one that has none: the pattern the clip had, not that of the preset passed.
TEST(PresetKeeps, APresetWithoutAPatternAfterOneWithLeavesTheClipItsOwn) {
	if (!card) {
		return;
	}
	put("SONGS/ZZPATT.XML", twoPatterns());
	loadSong("SONGS/ZZPATT.XML");
	std::string none = arpeggiator(kPresetsPattern);
	none.erase(none.find(" notePattern="), std::string(" notePattern=\"\"").size() + 32);
	for (auto const& [name, arp] : {std::pair<char const*, std::string>{"ZZP1", arpeggiator(kPresetsPattern)}, {"ZZP2", none}}) {
		put(std::string("SYNTHS/") + name + ".XML",
		    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\" "
		    "polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		    "<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n<defaultParams volume=\"0x4CCCCCA8\">\n</defaultParams>\n"
		        + arp + "</sound>\n");
	}
	InstrumentClip* const of = clip(0);
	of->output->name.set("ZZP0"); // the browser opens beside it
	static_cast<Instrument*>(of->output)->dirPath.set("SYNTHS");
	static_cast<Instrument*>(of->output)->editedByUser = true;
	up(of);
	loadInstrumentPresetUI.setupLoadInstrument(OutputType::SYNTH, static_cast<Instrument*>(of->output), of);
	CHECK(openUI(&loadInstrumentPresetUI));
	for (auto const& [by, name, pattern] : {std::tuple{1, "ZZP1", kPresetsPattern}, {1, "ZZP2", kFirstPattern},
	                                        {-1, "ZZP1", kPresetsPattern}, {1, "ZZP2", kFirstPattern}}) {
		getCurrentUI()->selectEncoderAction(by);
		STRCMP_EQUAL(name, of->output->name.get());
		STRCMP_EQUAL_TEXT(pattern, patternOf(of->arpSettings).c_str(), name);
	}
	press(deluge::hid::button::SELECT_ENC);
	STRCMP_EQUAL(kFirstPattern, patternOf(of->arpSettings).c_str());
}

TEST(PresetKeeps, ADuplicatedClipPlaysItsPattern) {
	if (!card) {
		return;
	}
	put("SONGS/ZZPATT.XML", twoPatterns());
	loadSong("SONGS/ZZPATT.XML");
	auto* const stack = setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(clip(0));
	CHECK(clip(0)->clone(stack) == Error::NONE);
	auto* const copy = static_cast<InstrumentClip*>(stack->getTimelineCounter());
	CHECK(copy != clip(0));
	CHECK(copy->arpSettings.noteMode == ArpNoteMode::PATTERN);
	STRCMP_EQUAL(kFirstPattern, patternOf(copy->arpSettings).c_str());
	currentSong->sessionClips.insertClipAtIndex(copy, 2); // the song's now, to be deleted with it
}

// Two clips of one synth, the second off, each with an arpeggiator of its own. The browser is left with Back: from the clip that
// is off, after one preset, after two, and with the synth's own come to again; and from the arranger, where a preset goes to
// every clip of the track.
TEST(PresetKeeps, BackLeavesEachClipItsPattern) {
	if (!card) {
		return;
	}
	backFromPresets([](InstrumentClip* first, InstrumentClip* second, char const* where) {
		STRCMP_EQUAL_TEXT(kFirstPattern, patternOf(first->arpSettings).c_str(), where);
		STRCMP_EQUAL_TEXT(kOtherPattern, patternOf(second->arpSettings).c_str(), where);
	});
}
TEST(PresetKeeps, BackLeavesEachClipItsOtherArpeggiatorSettings) {
	if (!card) {
		return;
	}
	backFromPresets([](InstrumentClip* first, InstrumentClip* second, char const* where) {
		LONGS_EQUAL_TEXT(1, first->arpSettings.numOctaves, where);
		CHECK_TEXT(first->arpSettings.octaveMode == ArpOctaveMode::UP, where);
		LONGS_EQUAL_TEXT(3, second->arpSettings.numOctaves, where);
		CHECK_TEXT(second->arpSettings.octaveMode == ArpOctaveMode::ALTERNATE, where);
	});
}

// A song's clips have their patterns in its file, each its own, also two of one synth: loaded and saved again they stay.
TEST(PresetKeeps, ASongsClipsKeepTheirOwnPatterns) {
	if (!card) {
		return;
	}
	put("SONGS/ZZPATT.XML", twoClipsOfOneSynth());
	loadSong("SONGS/ZZPATT.XML");
	POINTERS_EQUAL(clip(0)->output, clip(1)->output);
	for (int times = 0; times < 2; times++) {
		STRCMP_EQUAL(kFirstPattern, patternOf(clip(0)->arpSettings).c_str());
		STRCMP_EQUAL(kOtherPattern, patternOf(clip(1)->arpSettings).c_str());
		std::string const saved = saveAndLoadAgain();
		CHECK(saved.find(kFirstPattern) != std::string::npos);
		CHECK(saved.find(kOtherPattern) != std::string::npos);
	}
	f_unlink("SONGS/DELUQTS2.XML");
}
