// When the renders take longer than there is time, the firmware ends voices, the least important first
// (AudioEngine::cullVoices()). A sound played by a hosted engine (engine patch 0019: FM1-8P, 303) has no Voice, and the
// culler passes it over: it plays on, whatever else is ended, and with nothing but such sounds there is nothing to end.
// And which preset a new synth starts with on a card that has the hosted engines' folders.
// Needs the card image (HEADLESS_CARD).
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "gui/ui/browser/browser.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "headless_song.h"
#include "preset_from_the_card.h"
#include <memory>
#include <string>

namespace AudioEngine {
// audio_engine.cpp's own, which its header doesn't declare.
void killOneVoice(size_t num_samples);
void terminateOneVoice(size_t numSamples);
void forceReleaseOneVoice(size_t num_samples);
void cullVoices(size_t numSamples, int32_t numAudio, int32_t numVoice);
} // namespace AudioEngine

namespace {
constexpr int kBlocks = 40; // of 128 frames: about a tenth of a second
constexpr size_t kFarTooLate = 1000;

std::string cardText(char const* path) {
	FIL file;
	CHECK_EQUAL(FR_OK, f_open(&file, path, FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	f_close(&file);
	return text;
}

/// The culler as the audio routine calls it when a render is far too late, and each of its ways of ending a voice.
void cullHard() {
	AudioEngine::cullVoices(kFarTooLate, 0, AudioEngine::getNumVoices());
	AudioEngine::killOneVoice(kFarTooLate);
	AudioEngine::terminateOneVoice(kFarTooLate);
	AudioEngine::forceReleaseOneVoice(kFarTooLate);
}

void isPassedOver(char const* preset) {
	PresetFromTheCard hosted("HOSTCULL", cardText(preset));
	hosted.note(true, 48);
	CHECK_TRUE(hosted.loudestOf(kBlocks) > 0);
	CHECK_TRUE(hosted.synth->isSounding());
	CHECK_FALSE(hosted.synth->hasActiveVoices());
	auto const before = AudioEngine::cullCounts;
	for (int i = 0; i < 20; i++) {
		cullHard();
		hosted.loudestOf(1);
	}
	CHECK_TRUE(hosted.synth->isSounding());
	CHECK_TRUE(hosted.loudestOf(kBlocks) > 0);
	LONGS_EQUAL(before.killed, AudioEngine::cullCounts.killed);
	LONGS_EQUAL(before.terminated, AudioEngine::cullCounts.terminated);
	LONGS_EQUAL(before.released, AudioEngine::cullCounts.released);
}
} // namespace

TEST_GROUP(HostedCull){};

TEST(HostedCull, AnFm18pSoundAloneIsPassedOver) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	isPassedOver("SYNTHS/FM1-8P/T17 SOUNDTRACK.XML");
}

TEST(HostedCull, A303SoundAloneIsPassedOver) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	isPassedOver("SYNTHS/303/A01 SAW LINE.XML");
}

TEST(HostedCull, AmongOthersTheirVoicesAreEndedAndTheHostedSoundsPlayOn) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	PresetFromTheCard bass("CULL303", cardText("SYNTHS/303/A01 SAW LINE.XML"));
	bass.note(true, 36);
	PresetFromTheCard keys("CULLFM18", cardText("SYNTHS/FM1-8P/T17 SOUNDTRACK.XML"));
	keys.note(true, 60);
	std::string many = presetXml("type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\"", "0x00000000");
	many.replace(many.find("maxVoices=\"8\""), 13, "maxVoices=\"16\"");
	PresetFromTheCard others("CULLSINE", many);
	for (int i = 0; i < 12; i++) {
		others.note(true, 50 + i);
	}
	CHECK_TRUE(others.loudestOf(4) > 0);
	int const playing = AudioEngine::getNumVoices();
	CHECK_TRUE(playing > 7); // the culler's own minimum: fewer, and it only releases
	auto const before = AudioEngine::cullCounts;
	AudioEngine::cullVoices(kFarTooLate, 0, playing);
	LONGS_EQUAL(before.hard + 1, AudioEngine::cullCounts.hard);
	CHECK_TRUE(AudioEngine::cullCounts.killed > before.killed);
	for (int i = 0; i < 40; i++) { // until no voice is left, and on
		cullHard();
		others.loudestOf(1);
	}
	LONGS_EQUAL(0, AudioEngine::getNumVoices());
	CHECK_TRUE(bass.synth->isSounding());
	CHECK_TRUE(keys.synth->isSounding());
}

// A card's own presets, straight in SYNTHS, come before any in a folder, whatever the folder's name: with the factory's
// there, a new synth is the first of those the song doesn't have yet. Without one there, the first folder's. The song is
// the card's own, loaded here: a test before this one, by a shuffle, may have left tracks in the one that was on that use
// the first presets, or a MIDI track in place of one.
TEST(HostedCull, ANewSynthIsTheFirstPresetOutsideTheFoldersIfThereIsOne) {
	if (noCard()) {
		return;
	}
	mountTheCard();
	host_main::run(0); // the scheduler's tasks, which a song being loaded waits on
	loadHeadlessSong(); // the card's song, whatever the tests before this one made of the one that was on
	auto const first = [] {
		CHECK(Browser::currentDir.set("SYNTHS") == Error::NONE);
		auto const found = loadInstrumentPresetUI.findAnUnlaunchedPresetIncludingWithinSubfolders(
		    currentSong, OutputType::SYNTH, Availability::INSTRUMENT_UNUSED);
		CHECK(found.has_value());
		std::string const name = std::string(Browser::currentDir.get()) + "/" + (*found)->filename.get();
		Browser::emptyFileItems();
		return name;
	};
	STRCMP_CONTAINS("SYNTHS/303/A0", first().c_str()); // the song that is on may have the first ones
	std::string const text = presetXml("type=\"sine\"", "0x00000000");
	auto const path = [](int i) {
		std::string const number = std::to_string(1000 + i).substr(1);
		return "SYNTHS/" + number + " Ours.XML";
	};
	constexpr int kFactorys = 171; // as many as the factory's: more than the firmware lists at a time
	for (int i = 0; i < kFactorys; i++) {
		writeToCard(path(i), text.data(), text.size());
	}
	std::string const name = first();
	for (int i = 0; i < kFactorys; i++) {
		f_unlink(path(i).c_str());
	}
	STRCMP_EQUAL("SYNTHS/000 Ours.XML", name.c_str());
}
