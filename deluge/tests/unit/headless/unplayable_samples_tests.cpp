// A song or a preset that uses a sample the engine can't play (missing from the card, or refused: over 96 kHz, more than
// two channels, ...) loads, and is silent there; the player is told once, in a popup after the load, naming the first
// such file and how many more there are (deluge/hosted/unplayable_samples.h, engine patch 0050).
#include "sampled_song.h"
#include "hid/display/display.h"
#include "unplayable_samples.h"
#include "popup_text.h"
#include "preset_from_the_card.h"
#include "storage/audio/audio_file_manager.h"

using namespace sampled_song;
namespace unplayable = hosted::unplayable;

namespace {
constexpr char const* kZone = "<zone startSamplePos=\"0\" endSamplePos=\"4410\" />\n";

/// The text of the popup the firmware shows now, once the host's task has drawn it; empty with none.
std::string popup() {
	host_main::run(0.1);
	popup_text::State const state = popup_text::slot().read();
	return state.kind == popup_text::Kind::popup ? std::string(state.text.data()) : std::string();
}
void clearPopups() {
	display->removeWorkingAnimation();
	display->cancelPopup();
	host_main::run(0.1);
}

std::string card(std::string const& name) {
	return std::string(kSamples) + "/" + name + ".WAV";
}
/// A file of 44.1 kHz, 16 bits, mono, that plays.
std::string playable(std::string const& name) {
	return putWav(name, 0.1, sine(441));
}
/// A file the engine refuses: over 96 kHz.
std::string tooFast(std::string const& name) {
	return putWav(name, 0.1, sine(441), SampleFormat{.rate = 192000, .bits = 24});
}
/// A file the engine refuses: more than two channels.
std::string tooWide(std::string const& name) {
	return putWav(name, 0.1, sine(441), SampleFormat{.rate = 44100, .bits = 16, .channels = 3});
}

/// A song with a synth for each file, in order, each playing its sample.
std::string songOf(std::vector<std::string> const& files) {
	SongFile song(120);
	for (std::string const& file : files) {
		song.synth("type=\"sample\" loopMode=\"0\" fileName=\"" + file + "\"", kZone, SongFile::row(60, {{0, 96}}));
	}
	writeCardFile("SONGS/DELUQTST.XML", song.text().data(), song.text().size());
	return "SONGS/DELUQTST.XML";
}
void loadSongOf(std::vector<std::string> const& files) {
	std::string const path = songOf(files);
	loadSong(path);
}
} // namespace

TEST_GROUP(UnplayableSamples) {
	void setup() override {
		sampled_song::mountTheCard();
		clearPopups();
		unplayable::begin();
	}
	void teardown() override { clearPopups(); }
};

// The text, without a card.

TEST(UnplayableSamples, NothingNotedIsNothingToSay) {
	char text[64] = "untouched";
	CHECK_FALSE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("untouched", text);
}
TEST(UnplayableSamples, AMissingFileIsNamedByItsNameAlone) {
	unplayable::note("SAMPLES/DRUMS/Kick/Kick.wav", unplayable::Why::MISSING);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("MISSING: Kick.wav", text);
}
TEST(UnplayableSamples, TheFirstIsNamedAndTheOthersCounted) {
	unplayable::note("A/Kick.wav", unplayable::Why::MISSING);
	unplayable::note("A/Snare.wav", unplayable::Why::MISSING);
	unplayable::note("B/Hat.wav", unplayable::Why::REFUSED);
	unplayable::note("B/Ride.wav", unplayable::Why::MISSING);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("MISSING: Kick.wav +3", text);
}
TEST(UnplayableSamples, ARefusedFileSaysItCantBePlayed) {
	unplayable::note("A/Wide.wav", unplayable::Why::REFUSED);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("CAN'T PLAY: Wide.wav", text);
}
TEST(UnplayableSamples, AnOverdubThatWasCutOffSaysItIsNotFinished) {
	unplayable::note("A/Over.wav", unplayable::Why::UNFINISHED);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("NOT FINISHED: Over.wav", text);
}
TEST(UnplayableSamples, OneFileTriedAgainCountsOnce) {
	for (int i = 0; i < 4; i++) {
		unplayable::note("A/Kick.wav", unplayable::Why::MISSING);
	}
	LONGS_EQUAL(1, unplayable::count());
}
TEST(UnplayableSamples, NoNameIsNoFile) {
	unplayable::note("", unplayable::Why::MISSING);
	unplayable::note(nullptr, unplayable::Why::MISSING);
	LONGS_EQUAL(0, unplayable::count());
}
TEST(UnplayableSamples, ALongNameIsCutShortAndAShortBufferIsNotOverrun) {
	unplayable::note("A/A really quite long name for a snare drum.wav", unplayable::Why::MISSING);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("MISSING: A really quite long n...", text);
	unplayable::note("A/Kick.wav", unplayable::Why::MISSING);
	char small[8];
	CHECK_TRUE(unplayable::take(small, sizeof small));
	STRCMP_EQUAL("MISSING", small);
}
TEST(UnplayableSamples, WhatWasToldIsForgotten) {
	unplayable::note("A/Kick.wav", unplayable::Why::MISSING);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	CHECK_FALSE(unplayable::take(text, sizeof text));
}

// A song loaded as one chosen in the load-song UI is, through the firmware's loader.

TEST(UnplayableSamples, ASongWithAllItsSamplesSaysNothing) {
	loadSongOf({playable("PRESENT1"), playable("PRESENT2")});
	STRCMP_EQUAL("", popup().c_str());
}
TEST(UnplayableSamples, ASampleSlotNobodyFilledInIsNotMissing) {
	// What the demo song's synths have: a sample oscillator with an empty file name.
	loadSongOf({"", playable("PRESENT3")});
	STRCMP_EQUAL("", popup().c_str());
}
TEST(UnplayableSamples, ASongWithAMissingFileSaysSo) {
	loadSongOf({card("GONE1")});
	STRCMP_EQUAL("MISSING: GONE1.WAV", popup().c_str());
}
TEST(UnplayableSamples, TwoMissingFilesAreOneAndOneMore) {
	loadSongOf({card("GONE2A"), card("GONE2B")});
	STRCMP_EQUAL("MISSING: GONE2A.WAV +1", popup().c_str());
}
TEST(UnplayableSamples, TheOneMissingAmongPlayingFilesIsNamed) {
	loadSongOf({playable("PRESENT4"), card("GONE3"), playable("PRESENT5")});
	STRCMP_EQUAL("MISSING: GONE3.WAV", popup().c_str());
}
TEST(UnplayableSamples, ASongWithARefusedFileSaysItCantBePlayed) {
	loadSongOf({tooFast("FAST1")});
	STRCMP_EQUAL("CAN'T PLAY: FAST1.WAV", popup().c_str());
}
TEST(UnplayableSamples, TwoRefusedFilesAreOneAndOneMore) {
	loadSongOf({tooFast("FAST2"), tooWide("WIDE2")});
	STRCMP_EQUAL("CAN'T PLAY: FAST2.WAV +1", popup().c_str());
}
TEST(UnplayableSamples, ARefusedAndAMissingFileAreCountedTogether) {
	loadSongOf({tooWide("WIDE3"), card("GONE4")});
	STRCMP_EQUAL("CAN'T PLAY: WIDE3.WAV +1", popup().c_str());
}
TEST(UnplayableSamples, TheSameFileInTwoSynthsIsOneFile) {
	loadSongOf({card("GONE5"), card("GONE5")});
	STRCMP_EQUAL("MISSING: GONE5.WAV", popup().c_str());
}
TEST(UnplayableSamples, AnAudioClipWhoseFileIsMissingIsNamed) {
	// The firmware's own "File unreadable" for an audio clip is gone with the loading animation; this stays.
	SongFile song(120);
	song.audioClip(card("GONE6"), 0, 4410, 384);
	writeCardFile("SONGS/DELUQTST.XML", song.text().data(), song.text().size());
	loadSong("SONGS/DELUQTST.XML");
	STRCMP_EQUAL("MISSING: GONE6.WAV", popup().c_str());
}
TEST(UnplayableSamples, WhatTheLastSongLackedIsNotSaidAgainOfTheNext) {
	loadSongOf({card("GONE7")});
	STRCMP_EQUAL("MISSING: GONE7.WAV", popup().c_str());
	clearPopups();
	loadSongOf({playable("PRESENT6")});
	STRCMP_EQUAL("", popup().c_str());
}
TEST(UnplayableSamples, ASongThatFailsToLoadLeavesItsOwnErrorAlone) {
	unplayable::note("A/Stale.wav", unplayable::Why::MISSING);
	currentSong->setSongFullPath("SONGS/NOSUCH.XML");
	openUI(&loadSongUI);
	loadSongUI.performLoad();
	LONGS_EQUAL(0, unplayable::count());
	CHECK(popup().find("Stale") == std::string::npos);
}

// A preset, loaded as the preset browser does: the file read, then its samples.

TEST(UnplayableSamples, ASynthPresetWithAMissingFileNamesIt) {
	unplayable::begin();
	PresetFromTheCard preset("MISSYNTH",
	                         presetXml("type=\"sample\" loopMode=\"0\" fileName=\"" + card("GONE8") + "\"", "0x00000000"));
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("MISSING: GONE8.WAV", text);
}
TEST(UnplayableSamples, AKitWithTwoMissingFilesNamesTheFirstAndCountsTheOther) {
	auto const sound = [](std::string const& file) {
		return "<sound name=\"" + file
		       + "\" polyphonic=\"auto\" mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		         "<osc1 type=\"sample\" loopMode=\"0\" fileName=\""
		       + card(file) + "\">\n" + kZone
		       + "</osc1>\n<osc2 type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />\n"
		         "<unison num=\"1\" detune=\"8\" />\n<defaultParams volume=\"0x4CCCCCA8\" pan=\"0x00000000\">\n"
		         "</defaultParams>\n</sound>\n";
	};
	std::string const xml = "<kit firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\">\n"
	                        "<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n</defaultParams>\n<soundSources>\n"
	                        + sound("GONEKIT1") + sound("GONEKIT2") + "</soundSources>\n</kit>\n";
	sampled_song::mountTheCard();
	writeCardFile("SYNTHS/MISSKIT.XML", xml.data(), xml.size());
	FilePointer pointer{};
	CHECK(StorageManager::fileExists("SYNTHS/MISSKIT.XML", &pointer));
	String name;
	String folder;
	CHECK(name.set("MISSKIT") == Error::NONE);
	CHECK(folder.set("SYNTHS") == Error::NONE);
	Instrument* kit = nullptr;
	CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::KIT, false, &kit, &pointer, &name,
	                                             &folder)
	      == Error::NONE);
	unplayable::begin();
	kit->loadAllAudioFiles(true);
	char text[64];
	CHECK_TRUE(unplayable::take(text, sizeof text));
	STRCMP_EQUAL("MISSING: GONEKIT1.WAV +1", text);
	currentSong->deleteOutput(kit);
	f_unlink("SYNTHS/MISSKIT.XML");
}
