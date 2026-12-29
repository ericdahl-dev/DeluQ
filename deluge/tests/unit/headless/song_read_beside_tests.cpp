// What happens in the song that plays while another is read from the card: a clip launched, the arrangement or the last
// section at its end, a recording finished. What won't sound of the playing song goes only after the read (engine patch
// 0089), where it used to go before, so all this finds the song whole, and what follows finds it changed.
//
// Each test holds the card back in the middle of the file until what it is about has happened. In the running engine, in
// real time. A song that turns out damaged is in damaged_song_tests.cpp.
#include "sampled_song.h"
#include "OSLikeStuff/scheduler_api.h"
#include "gui/views/arranger_view.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "host_audio.h"
#include "host_card.h"
#include "gui/ui/save/save_song_ui.h"
#include "model/action/action_logger.h"
#include "model/clip/audio_clip.h"
#include "model/clip/instrument_clip.h"
#include "model/sample/sample.h"
#include "playback/mode/arrangement.h"
#include "playback/mode/session.h"
#include "processing/engines/audio_engine.h"
#include "room_for_a_song.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

using namespace sampled_song;

namespace {
constexpr char const* kPlays = "SONGS/ZZBESA.XML";
constexpr char const* kNext = "SONGS/ZZBESB.XML";
constexpr char const* kNextJson = "SONGS/ZZBESC.Json";

void put(char const* path, std::string const& text) {
	writeCardFile(path, text.data(), text.size());
}
void replace(std::string& text, std::string const& what, std::string const& by) {
	size_t const at = text.find(what);
	CHECK_TEXT(at != std::string::npos, what.c_str());
	text.replace(at, what.size(), by);
}
/// A song of one synth, in a file of more than one read of the card (32 KiB). Damaged: with a clip on a track it hasn't got.
std::string nextSongsText(bool damaged) {
	std::string text = SongFile(120)
	                       .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
	                       .audioClip("", 0, 0, 384, "", "", false)
	                       .text();
	replace(text, "<instruments>", std::string(80000, '\n') + "<instruments>");
	if (damaged) {
		replace(text, "trackName=\"AUDIO2\"", "trackName=\"NOBODY\"");
	}
	return text;
}
bool beingRead() {
	return preLoadedSong != nullptr && !preLoadedSongIsComplete;
}

/// So much that a song can't be read beside the one that plays, which takes it, say.
void takeTheMemory(Blocks& taken) {
	while (hosted::memoryLeftIn(MEMORY_REGION_EXTERNAL) > 200 << 10) {
		void* const block = GeneralMemoryAllocator::get().allocExternal(16 << 10);
		if (block == nullptr) {
			break;
		}
		taken.push_back(block);
	}
}

/// Holds the reads of the next song until this is so, 20 s at most (an emulator is slow), and looks on at each render.
class HeldRead {
public:
	explicit HeldRead(std::function<bool()> until) {
		until_ = std::move(until);
		happened_ = false;
		deluq::outputRenderedTap = [](int32_t index, Output const&, std::span<StereoSample const>,
		                              std::span<StereoSample const>) {
			if (index == 0) {
				look();
			}
		};
		host_card::setBeforeOwnTransfer([] {
			for (int ms = 0; ms < 20000 && beingRead() && !happened_; ms++) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		});
	}
	~HeldRead() {
		host_card::setBeforeOwnTransfer(nullptr);
		deluq::outputRenderedTap = nullptr;
		onLook = nullptr;
	}
	HeldRead(HeldRead const&) = delete;
	HeldRead& operator=(HeldRead const&) = delete;
	static bool happened() { return happened_; }
	inline static std::function<void()> onLook; ///< At each render, reading or not

private:
	static void look() {
		if (beingRead() && until_()) {
			happened_ = true;
		}
		if (onLook) {
			onLook();
		}
	}
	inline static std::function<bool()> until_;
	inline static std::atomic<bool> happened_{false};
};
} // namespace

TEST_GROUP(SongReadBeside) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void setup() override {
		if (card) {
			mountTheCard();
		}
	}
	void teardown() override {
		if (card) {
			if (playbackHandler.isEitherClockActive()) {
				playbackHandler.endPlayback();
			}
			playbackHandler.recording = RecordingMode::OFF;
			currentSong->setInputTickScaleClip(nullptr);
			host_audio::stop();
			clearPopup();
			for (char const* path : {kPlays, kNext, kNextJson}) {
				f_unlink(path);
			}
		}
	}
	void clearPopup() {
		display->removeWorkingAnimation();
		display->cancelPopup();
	}
	void playFrom(std::string const& text, RootUI& view) {
		put(kPlays, text);
		loadSong(kPlays);
		clearPopup();
		CHECK(host_audio::start("null"));
		changeRootUI(&view);
		playbackHandler.setupPlaybackUsingInternalClock();
		host_main::run(0.05);
		CHECK(playbackHandler.isEitherClockActive());
	}
	void choose() {
		String name;
		name.set(&currentSong->name);
		currentSong->setSongFullPath(kNext); // where the browser opens
		CHECK(openUI(&loadSongUI));
		currentSong->name.set(&name);
		loadSongUI.performLoad();
	}
	/// The next song in the folder, as MIDI asks for it, until it is up or refused.
	void nextSong() {
		static bool over;
		over = false;
		addOnceTask(
		    [] {
			    loadSongUI.queueLoadNextSongIfAvailable(1);
			    over = true;
		    },
		    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		for (int i = 0; i < 1000 && !over; i++) {
			host_main::run(0.01);
		}
		CHECK(over);
	}
	/// One synth with two clips of two seconds, the first on.
	static std::string twoClips() {
		std::string text = SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}})).text();
		size_t const from = text.find("<instrumentClip ");
		size_t const end = text.find("</sessionClips>");
		std::string second = text.substr(from, end - from);
		replace(second, "isPlaying=\"1\"", "isPlaying=\"0\"");
		text.insert(end, second);
		return text;
	}
	static bool scalingClipIsThere() {
		Clip* const scaling = currentSong->getSyncScalingClip();
		return scaling == nullptr || currentSong->sessionClips.getIndexForClip(scaling) >= 0;
	}
	/// An arrangement of two seconds: the first clip, once.
	static std::string shortArrangement() {
		std::string text = twoClips();
		replace(text, "<sound ", "<sound clipInstances=\"0x000000000000018000000000\" ");
		return text;
	}
	/// A song with a take going on its audio track, which its pad ends with the bar.
	AudioClip* recordATake() {
		put(kPlays, SongFile(120)
		                .synth("type=\"sine\"", "", SongFile::row(60, {{0, 384}}))
		                .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
		                           "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"")
		                .text());
		loadSong(kPlays);
		clearPopup();
		CHECK(host_audio::start("null"));
		playbackHandler.recordButtonPressed();
		playbackHandler.playButtonPressed(0);
		host_main::run(0.5);
		auto* const take = static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(1));
		CHECK(take->getCurrentlyRecordingLinearly());
		return take;
	}
	static bool secondsPassed(double seconds, uint32_t since) {
		return AudioEngine::audioSampleTimer - since > static_cast<uint32_t>(seconds * kRate);
	}
};

// The clip that the clock's scale goes by, replaced on its track by a launch in the read, is off as room is made. It was
// deleted, and the scale read from where it had been.
TEST(SongReadBeside, ALaunchReplacesTheClipTheClockScalesTo) {
	if (!card) {
		return;
	}
	put(kNext, nextSongsText(false));
	uint32_t const start = AudioEngine::audioSampleTimer;
	playFrom(twoClips(), sessionView);
	Clip* const first = currentSong->sessionClips.getClipAtIndex(0);
	Clip* const second = currentSong->sessionClips.getClipAtIndex(1);
	currentSong->setInputTickScaleClip(first);
	host_main::run(0.5); // too late to start at once
	session.toggleClipStatus(second, nullptr, false, 0);
	CHECK(second->armState != ArmState::OFF);
	Song const* const was = currentSong;
	static bool there;
	static bool launched;
	there = true;
	launched = false;
	{
		HeldRead held([first, start] {
			launched = !first->isActiveOnOutput();
			return secondsPassed(2.6, start);
		});
		HeldRead::onLook = [was] { there = there && (currentSong != was || scalingClipIsThere()); };
		choose();
		CHECK(HeldRead::happened());
	}
	CHECK(there);
	CHECK(launched);
	STRCMP_EQUAL("ZZBESB", currentSong->name.get());
	CHECK(playbackHandler.isEitherClockActive());
}

// The same clip off already as the load begins.
TEST(SongReadBeside, TheClipTheClockScalesToMayBeOff) {
	if (!card) {
		return;
	}
	put(kNext, nextSongsText(false));
	playFrom(twoClips(), sessionView);
	currentSong->setInputTickScaleClip(currentSong->sessionClips.getClipAtIndex(1));
	Song const* const was = currentSong;
	static bool there;
	there = true;
	{
		HeldRead held([] { return true; });
		HeldRead::onLook = [was] { there = there && (currentSong != was || scalingClipIsThere()); };
		choose();
	}
	CHECK(there);
	STRCMP_EQUAL("ZZBESB", currentSong->name.get());
}

// The arrangement at its end in the read stopped playback, and the new song came up silent.
TEST(SongReadBeside, TheArrangementEndsAndTheNewSongStarts) {
	if (!card) {
		return;
	}
	put(kNext, nextSongsText(false));
	uint32_t const start = AudioEngine::audioSampleTimer;
	playFrom(shortArrangement(), arrangerView);
	CHECK(arrangement.hasPlaybackActive());
	{
		HeldRead held([start] { return secondsPassed(2.6, start); });
		choose();
		CHECK(HeldRead::happened());
	}
	STRCMP_EQUAL("ZZBESB", currentSong->name.get());
	CHECK(playbackHandler.isEitherClockActive());
	CHECK(session.hasPlaybackActive());
}

// And if the new song is refused, the arrangement has ended, as it would have without.
TEST(SongReadBeside, TheArrangementEndsAndADamagedSongChangesNothing) {
	if (!card) {
		return;
	}
	put(kNext, nextSongsText(true));
	uint32_t const start = AudioEngine::audioSampleTimer;
	playFrom(shortArrangement(), arrangerView);
	Song const* const was = currentSong;
	{
		HeldRead held([start] { return secondsPassed(2.6, start); });
		choose();
		CHECK(HeldRead::happened());
	}
	POINTERS_EQUAL(was, currentSong);
	host_main::run(0.2);
	CHECK_FALSE(playbackHandler.isEitherClockActive());
	POINTERS_EQUAL(&arrangement, currentPlaybackMode);
	CHECK_EQUAL(2, currentSong->sessionClips.getNumElements());
	CHECK_EQUAL(1, currentSong->firstOutput->clipInstances.getNumElements());
}

// Play pressed in the read still stops the arrangement: the new song waits for Play.
TEST(SongReadBeside, TheArrangementStoppedByHandStaysStopped) {
	if (!card) {
		return;
	}
	put(kNext, nextSongsText(false));
	uint32_t const start = AudioEngine::audioSampleTimer;
	playFrom(shortArrangement(), arrangerView);
	{
		HeldRead held([start] {
			if (!secondsPassed(1, start)) {
				return false;
			}
			playbackHandler.endPlayback();
			return true;
		});
		choose();
		CHECK(HeldRead::happened());
	}
	STRCMP_EQUAL("ZZBESB", currentSong->name.get());
	CHECK_FALSE(playbackHandler.isEitherClockActive());
}

// The last section at its end in the read stops playback, as ever. Record stayed on into the new song.
TEST(SongReadBeside, TheLastSectionEndsAndRecordGoesOff) {
	if (!card) {
		return;
	}
	for (bool const damaged : {false, true}) {
		put(kNext, nextSongsText(damaged));
		playFrom(twoClips(), sessionView);
		playbackHandler.recording = RecordingMode::NORMAL;
		session.armNextSection(0, 1); // none is next: all stops at the bar
		{
			HeldRead held([] { return !playbackHandler.isEitherClockActive(); });
			choose();
			CHECK(HeldRead::happened());
		}
		STRCMP_EQUAL(damaged ? "ZZBESA" : "ZZBESB", currentSong->name.get());
		CHECK_FALSE(playbackHandler.isEitherClockActive());
		// Refused, the song is as its end leaves it with no load: Record on
		CHECK((playbackHandler.recording == RecordingMode::NORMAL) == damaged);
		playbackHandler.recording = RecordingMode::OFF;
		host_audio::stop();
	}
}

// A take that ends in the read is whole if the new song is refused, and if not, gone with its song and nothing left going.
// Its undo step is there as usual if the song stays, and gone with it if not (engine patch 0096).
TEST(SongReadBeside, ARecordingFinishes) {
	if (noRealCard()) {
		return;
	}
	for (bool const damaged : {true, false}) {
		put(kNext, nextSongsText(damaged));
		AudioClip* const take = recordATake();
		session.toggleClipStatus(take, nullptr, false, 0); // its pad: it ends with the bar
		Song const* const was = currentSong;
		{
			HeldRead held([take] { return !take->getCurrentlyRecordingLinearly(); });
			choose();
			CHECK(HeldRead::happened());
		}
		host_main::run(0.5);
		POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
		CHECK(playbackHandler.isEitherClockActive());
		if (damaged) {
			POINTERS_EQUAL(was, currentSong);
			CHECK_FALSE(take->isEmpty());
			CHECK_EQUAL(2 * 44100, static_cast<Sample*>(take->sampleHolder.audioFile)->lengthInSamples);
			AudioFile const* const recorded = take->sampleHolder.audioFile;
			for (int times = 0; times < 2; times++) {
				actionLogger.undo();
				host_main::run(0.1);
				CHECK(take->isEmpty());
				POINTERS_EQUAL(&sessionView, getRootUI());
				actionLogger.redo();
				host_main::run(0.1);
				POINTERS_EQUAL(recorded, take->sampleHolder.audioFile);
			}
		}
		else {
			STRCMP_EQUAL("ZZBESB", currentSong->name.get());
			POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
			POINTERS_EQUAL(nullptr, actionLogger.firstAction[AFTER]);
		}
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		host_audio::stop();
	}
}

// A take still going as room is made for the new song. If its song goes, nothing of it is left to undo. If it stays after all,
// with clips deleted, the undo steps from before are gone, but the take ends with its bar and has its own.
TEST(SongReadBeside, ARecordingGoesOnAsRoomIsMade) {
	if (noRealCard()) {
		return;
	}
	for (bool const refused : {false, true}) {
		put(kNext, nextSongsText(refused));
		AudioClip* const take = recordATake();
		Song const* const was = currentSong;
		{
			static Blocks* taken;
			Blocks blocks;
			taken = refused ? &blocks : nullptr;
			HeldRead held([] {
				if (taken != nullptr) { // short of memory first, for which room is made, and then refused
					takeTheMemory(*taken);
				}
				return true;
			});
			choose();
			CHECK(HeldRead::happened());
		}
		CHECK_EQUAL(refused, was == currentSong);
		POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
		POINTERS_EQUAL(nullptr, actionLogger.firstAction[AFTER]);
		CHECK(playbackHandler.isEitherClockActive());
		if (refused) {
			for (int i = 0; i < 500 && take->getCurrentlyRecordingLinearly(); i++) {
				host_main::run(0.01);
			}
			CHECK_FALSE(take->isEmpty());
			actionLogger.undo();
			host_main::run(0.1);
			CHECK(take->isEmpty());
		}
		host_main::run(0.5);
		POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		host_audio::stop();
		clearPopup();
	}
}

// The song saved in the middle of a take names the take. Loaded again while that goes on, it finds a recording with no
// length yet: its clip got an end beyond all, for good. It waits until the old song has gone, and the take ended with it
// (engine patch 0101).
TEST(SongReadBeside, ItsOwnTakeUnderWayIsLoadedOnceItHasEnded) {
	if (noRealCard()) {
		return;
	}
	recordATake();
	Song const* const was = currentSong;
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("ZZBESB"); // kNext
	CHECK(saveSongUI.performSave(true));
	clearPopup();
	// What the audio track adds to the mix, in each render since the new song came
	static Song const* old;
	static int64_t loudest;
	static uint32_t heardFrom, since;
	old = was;
	loudest = 0;
	heardFrom = since = 0;
	deluq::outputRenderedTap = [](int32_t, Output const& output, std::span<StereoSample const> before,
	                              std::span<StereoSample const> after) {
		if (currentSong == old || output.type != OutputType::AUDIO) {
			return;
		}
		if (since == 0) {
			since = AudioEngine::audioSampleTimer;
		}
		for (size_t i = 0; i < before.size() && heardFrom == 0; i++) {
			loudest = std::max<int64_t>(loudest, std::abs((int64_t)after[i].l - before[i].l));
			if (loudest > 1 << 20) {
				heardFrom = AudioEngine::audioSampleTimer;
			}
		}
	};
	choose();
	CHECK(was != currentSong);
	host_main::run(0.5);
	deluq::outputRenderedTap = nullptr;
	CHECK_TEXT(heardFrom != 0, "the take is silent for its first loop");
	printf("the take is heard %u ms after its song's start\n", (heardFrom - since) * 10 / 441);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK_FALSE(again.isEmpty());
	auto const& sample = static_cast<Sample const&>(*again.sampleHolder.audioFile);
	CHECK(sample.lengthInSamples > 44100 / 2);
	CHECK(sample.lengthInSamples < 10 * 44100);
	CHECK_EQUAL((uint32_t)sample.lengthInSamples, (uint32_t)again.sampleHolder.endPos);
}

// The take ended as the track it recorded was deleted, and is whole on the card, while its clip still counts on it. The saved
// song loaded then has the take in use before the old song gives it up. That froze the engine (E282).
TEST(SongReadBeside, ItsOwnTakeWhoseSourceIsGoneIsLoaded) {
	if (noRealCard()) {
		return;
	}
	put(kPlays, SongFile(120)
	                .audioClip(putWav("SINE441L", 2, sine(441)), 0, 88200, 384)
	                .audioClip("", 0, 0, 384 * 4, "isArmedForRecording=\"1\"",
	                           "mode=\"Sampler\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"")
	                .synth("type=\"sine\"", "", SongFile::row(60, {{0, 48}}))
	                .text());
	loadSong(kPlays);
	clearPopup();
	CHECK(host_audio::start("null"));
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	host_main::run(0.5);
	auto& take = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK(take.getCurrentlyRecordingLinearly());
	Song const* const was = currentSong;
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("ZZBESB"); // kNext
	CHECK(saveSongUI.performSave(true));
	clearPopup();
	changeRootUI(&sessionView);
	currentSong->setInputTickScaleClip(nullptr);
	sessionView.removeClip(currentSong->sessionClips.getClipAtIndex(0));
	auto const captured = (uint32_t)take.recorder->numSamplesCaptured;
	host_main::run(0.5);
	CHECK(take.recorder->status == RecorderStatus::COMPLETE);
	choose();
	CHECK(was != currentSong);
	host_main::run(0.5);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	auto& again = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	CHECK_FALSE(again.isEmpty());
	CHECK_EQUAL(captured, (uint32_t)static_cast<Sample*>(again.sampleHolder.audioFile)->lengthInSamples);
}

// A song in JSON that memory runs short for as it is read is read once more, by the same reader.
TEST(SongReadBeside, AJsonSongIsReadAgain) {
	if (!card) {
		return;
	}
	f_unlink(kNext); // the JSON one is next
	for (bool const damaged : {false, true}) {
		put(kNextJson, "{\"song\": {\n\t\"firmwareVersion\": \"c1.4.0\",\n\t\"rootNote\": 5,\n" + std::string(80000, ' ')
		                   + (damaged ? "\t\"sessionClips\": [ {\"audioClip\": {\"trackName\": \"NOBODY\"}} ],\n" : "")
		                   + "\t\"swingAmount\": 3}}");
		playFrom(twoClips(), sessionView);
		Song const* const was = currentSong;
		{
			static Blocks* taken;
			Blocks blocks;
			taken = &blocks;
			HeldRead held([] {
				takeTheMemory(*taken);
				return true;
			});
			nextSong();
			CHECK(HeldRead::happened());
			CHECK_FALSE(taken->empty());
		}
		if (damaged) {
			POINTERS_EQUAL(was, currentSong);
			CHECK_EQUAL(1, currentSong->sessionClips.getNumElements()); // room was made
		}
		else {
			STRCMP_EQUAL("ZZBESC", currentSong->name.get());
			CHECK_EQUAL(5, currentSong->key.rootNote);
		}
		CHECK(playbackHandler.isEitherClockActive());
		playbackHandler.endPlayback();
		host_audio::stop();
		clearPopup();
	}
}
