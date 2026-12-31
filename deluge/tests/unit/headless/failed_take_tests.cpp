// Takes that fail, and what the player and the song's file have of them then: a take is refused, or the card or the memory
// fails it, or it can't be moved out of SAMPLES/CLIPS/TEMP as its song is saved. Whatever happens is told, another take goes
// on, and a song that was saved names each take where it is (engine patches 0119 and 0120). Needs a card like a real one's
// (HEADLESS_CARD, 32 KiB clusters).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "host_card.h"
#include "model/action/action_logger.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip_instance.h"
#include "model/output.h"
#include "model/sample/sample.h"
#include "model/sample/sample_recorder.h"
#include "nearly_full.h"
#include "playback/mode/session.h"
#include "popup_text.h"
#include "replace_file.h"
#include "song_file_hooks.h"
#include "storage/audio/audio_file_manager.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

using namespace sampled_song;

namespace {
/// Of a save's accesses to the card, the first with the takes' move among them; PowerCut tries the last.
constexpr int kMove = 60;
int savedCalls = 0; ///< hosted::song_file::saved() came: the song is as its file

std::string told() {
	return popup_text::slot().read().text.data();
}
bool isTold(char const* words) {
	return told().find(words) != std::string::npos;
}
/// While one lives, one of the firmware's reads, writes and flushes of the card fails, counted from 0.
class CardFailsOnce {
public:
	explicit CardFailsOnce(int at) {
		host_card::setFails([this, at] { return asked_++ == at; });
	}
	~CardFailsOnce() { host_card::setFails(nullptr); }
	CardFailsOnce(CardFailsOnce const&) = delete;
	CardFailsOnce& operator=(CardFailsOnce const&) = delete;
	int asked() const { return asked_; }

private:
	int asked_ = 0;
};
/// A synth playing a steady 441 Hz, the song's first track.
SongFile aTone() {
	SongFile song(120);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}));
	return song;
}
/// An empty audio clip on a track of its own, that records from this input, and from the first track if that's a track.
void toRecord(SongFile& song, char const* input) {
	song.audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	               std::string("mode=\"Player\" inputChannel=\"") + input + "\" outputRecordingIndex=\"0\"");
}
AudioClip& audioClip(int index) {
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(index);
	CHECK(clip->type == ClipType::AUDIO);
	return static_cast<AudioClip&>(*clip);
}
void record() {
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
}
void stop(MainLoop& loop) {
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
}
/// The clip's pad: its recording ends with the bar, 2 s.
void endWithTheBar(AudioClip& clip) {
	session.toggleClipStatus(&clip, nullptr, false, 0);
}
bool save(char const* name, bool collecting = false) {
	currentUIMode = UI_MODE_NONE;
	if (!openUI(&saveSongUI)) {
		return false; // the card failed it
	}
	saveSongUI.enteredText.set(name);
	saveSongUI.collectingSamples = collecting;
	bool const saved = saveSongUI.performSave(true);
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
	return saved;
}
uint32_t number(std::string const& wav, size_t at) {
	uint32_t value = 0;
	CHECK(wav.size() >= at + 4);
	std::memcpy(&value, wav.data() + at, 4);
	return value;
}
/// The recording that the song of this name has, by its file.
std::string named(std::string const& song) {
	std::string const text = readCardFile("SONGS/" + song + ".XML");
	std::string const attribute = "filePath=\"";
	size_t const at = text.find(attribute, text.find("<audioClip"));
	CHECK(at != std::string::npos);
	size_t const from = at + attribute.size();
	return text.substr(from, text.find('"', from) - from);
}
bool isThere(std::string const& path) {
	FILINFO info{};
	return !path.empty() && f_stat(path.c_str(), &info) == FR_OK;
}
/// These files taken off the card, and every sample that nothing uses out of memory: the firmware finds a sample by its name, and
/// a take made later can get a name that is free again.
void forget(std::vector<std::string> const& files) {
	for (std::string const& file : files) {
		f_unlink(file.c_str());
	}
	for (int i = audioFileManager.audioFiles.getNumElements() - 1; i >= 0; i--) {
		auto* const file = static_cast<AudioFile*>(audioFileManager.audioFiles.getElement(i));
		if (file->numReasonsToBeLoaded == 0) {
			audioFileManager.deleteUnusedAudioFileFromMemory(*file, i);
		}
	}
}
} // namespace

TEST_GROUP(FailedTake) {
	void setup() override {
		savedCalls = 0;
		hosted::song_file::saved = [] { savedCalls++; };
	}
	void teardown() override {
		hosted::song_file::saved = nullptr;
		host_card::setFails(nullptr);
		playbackHandler.recording = RecordingMode::OFF;
		SampleRecorder::millisecondsBetweenSaves = betweenSaves;
		display->cancelPopup();
	}
	uint32_t const betweenSaves = SampleRecorder::millisecondsBetweenSaves;
};

// Two audio tracks record the same synth. A track has one recorder: the second is refused, and as it went it took the first
// one's place away and gave its take up.
TEST(FailedTake, ASecondTakeOfATrackIsRefusedAndTheFirstGoesOn) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "specificTrack");
	toRecord(song, "specificTrack");
	loadSong(song);
	record();
	loop.run(0.5);
	bool const first = audioClip(1).getCurrentlyRecordingLinearly();
	CHECK(first != audioClip(2).getCurrentlyRecordingLinearly());
	CHECK_TEXT(isTold("already being recorded"), told().c_str());
	AudioClip& clip = audioClip(first ? 1 : 2);
	CHECK(clip.recorder->status == RecorderStatus::CAPTURING_DATA);
	POINTERS_EQUAL(currentSong->sessionClips.getClipAtIndex(0)->output, clip.recorder->outputRecordingFrom);
	endWithTheBar(clip);
	loop.run(2);
	stop(loop);
	CHECK_FALSE(clip.isEmpty());
	CHECK_EQUAL(2 * 44100, static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples);
	std::string const wav = readCardFile(static_cast<Sample*>(clip.sampleHolder.audioFile)->tempFilePathForRecording.get());
	CHECK_EQUAL(2 * 44100 * 6, number(wav, soundAt(wav) - 4));
	CHECK_EQUAL(soundAt(wav) + 2 * 44100 * 6, wav.size());
}

// Memory is too short for the second recorder, however far it gets.
TEST(FailedTake, OneThereIsNoMemoryForLeavesTheOtherAlone) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "specificTrack");
	loadSong(song);
	record();
	loop.run(0.2);
	SampleRecorder* const recorder = audioClip(1).recorder;
	CHECK(recorder != nullptr);
	Output* const track = recorder->outputRecordingFrom;
	// Room for the recorder itself, then for more and more of its sample too
	for (size_t room = sizeof(SampleRecorder); room < 4096; room += 256) {
		void* const hole = GeneralMemoryAllocator::get().allocMaxSpeed(room);
		CHECK(hole != nullptr);
		Blocks taken;
		takeAllMemoryBut(0, taken);
		delugeDealloc(hole);
		SampleRecorder* const other = AudioEngine::getNewRecorder(2, AudioRecordingFolder::CLIPS, AudioInputChannel::SPECIFIC_OUTPUT,
		                                                          true, false, 0, false, track, {});
		std::string const with = std::to_string(room) + " bytes";
		POINTERS_EQUAL_TEXT(nullptr, other, with.c_str());
		CHECK_TEXT(recorder->status == RecorderStatus::CAPTURING_DATA, with.c_str());
		POINTERS_EQUAL_TEXT(track, recorder->outputRecordingFrom, with.c_str());
	}
	stop(loop);
}

// In the arranger the refusal was said by nobody.
TEST(FailedTake, ASecondTakeOfATrackIsRefusedInTheArrangerToo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "specificTrack");
	toRecord(song, "specificTrack");
	loadSong(song);
	Output* const one = audioClip(1).output;
	Output* const other = audioClip(2).output;
	CHECK(one->possiblyBeginArrangementRecording(currentSong, 0) == Error::NONE);
	SampleRecorder* const recorder = static_cast<AudioClip*>(one->getActiveClip())->recorder;
	CHECK(recorder != nullptr);
	Error const error = other->possiblyBeginArrangementRecording(currentSong, 0);
	CHECK(error != Error::NONE);
	CHECK(recorder->status == RecorderStatus::CAPTURING_DATA);
	one->endAnyArrangementRecording(currentSong, 96, 0);
	other->endAnyArrangementRecording(currentSong, 96, 0);
	loop.run(0.2);
}

// The card fails at one access as a take gets its file. A file that couldn't be made was no error to anybody.
TEST(FailedTake, ATakeTheCardGivesNoFileIsToldOfThenAndAtEachSave) {
	if (noRealCard()) {
		return;
	}
	SongFile song = aTone();
	toRecord(song, "mix");
	int failures = 0;
	bool savedOne = false;
	bool load = true;
	MainLoop loop;
	for (int at = -1, all = 0; at < all; at++) {
		std::string const when = "access " + std::to_string(at);
		if (load) {
			loadSong(song);
			loop.run(0.1);
		}
		load = false;
		display->cancelPopup();
		record();
		AudioClip& clip = audioClip(1);
		CHECK_TEXT(clip.recorder != nullptr, when.c_str());
		{
			CardFailsOnce const card(at);
			for (int i = 0; i < 100 && clip.recorder->filePathCreated.isEmpty() && !clip.recorder->hadCardError; i++) {
				loop.run(0.01);
			}
			all = std::max(all, card.asked()); // one that fails it asks for no more
		}
		bool const failed = clip.recorder->hadCardError;
		if (failed) {
			failures++;
			CHECK_TEXT(!told().empty(), when.c_str());
		}
		if (!failed || savedOne) {
			clip.abortRecording();
			stop(loop);
			continue;
		}
		savedOne = load = true;
		display->cancelPopup();
		endWithTheBar(clip);
		loop.run(2.5);
		stop(loop);
		CHECK_FALSE(clip.isEmpty()); // it is in memory
		POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
		for (int times = 0; times < 2; times++) {
			display->cancelPopup();
			CHECK(save("NOFILE"));
			CHECK_TEXT(isTold("error moving temp files"), when.c_str());
			CHECK_EQUAL(0, savedCalls);
		}
	}
	CHECK_COMPARE(failures, >, 3);
}

// The next cluster can't be had: the take is given up, which was said nowhere.
TEST(FailedTake, ATakeMemoryRunsOutForIsToldOf) {
	if (noRealCard()) {
		return;
	}
	for (bool const resample : {false, true}) {
		MainLoop loop;
		SongFile song = aTone();
		toRecord(song, "mix");
		loadSong(song);
		loop.run(0.1);
		display->cancelPopup();
		if (resample) {
			playbackHandler.playButtonPressed(0);
			CHECK(audioRecorder.beginOutputRecording());
		}
		else {
			record();
		}
		loop.run(0.3);
		{
			Blocks taken;
			for (int i = 0; i < 80 && !isTold("RAM") && AudioEngine::firstRecorder != nullptr; i++) {
				takeAllMemory(taken);
				loop.run(0.01);
			}
		}
		loop.run(0.1);
		CHECK_TEXT(isTold("RAM"), resample ? "a resample" : "a clip's");
		stop(loop);
		POINTERS_EQUAL(nullptr, audioRecorder.recorder);
	}
}

// The card fails at one access as a resample is finished: its last sound, its length in the header, the flush after them.
TEST(FailedTake, OneTheCardFailedAtItsEndIsNoGoodOne) {
	if (noRealCard()) {
		return;
	}
	loadSong(aTone());
	MainLoop loop;
	SampleRecorder::millisecondsBetweenSaves = 100;
	playbackHandler.playButtonPressed(0);
	loop.run(0.2);
	int failures = 0;
	for (int at = -1, all = 1; at < all; at++) {
		std::string const when = "access " + std::to_string(at) + " of " + std::to_string(all);
		display->cancelPopup();
		CHECK(audioRecorder.beginOutputRecording());
		SampleRecorder& recorder = *audioRecorder.recorder;
		recorder.allowFileAlterationAfter = false; // what is made mono is a matter of its own
		loop.run(0.35);
		std::string const path = recorder.filePathCreated.get();
		while (recorder.firstUnwrittenClusterIndex < recorder.currentRecordClusterIndex) {
			loop.run(0.01);
		}
		audioRecorder.endRecordingSoon(kInternalButtonPressLatency);
		CHECK(recorder.status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING);
		uint32_t const bytes = recorder.sample->lengthInSamples * 6;
		int asked = 0;
		{
			CardFailsOnce const card(at);
			for (int i = 0; i < 100 && audioRecorder.recorder != nullptr; i++) {
				loop.run(0.01);
			}
			asked = card.asked();
		}
		CHECK(audioRecorder.recorder == nullptr);
		if (at < 0) {
			all = asked;
			CHECK_FALSE(audioRecorder.lastOneFailed);
			std::string const wav = readCardFile(path);
			CHECK_EQUAL(bytes, number(wav, 40));
			CHECK_EQUAL(44 + bytes, wav.size());
		}
		else if (asked > at) {
			// FatFs passes over a failed write of the FAT's second copy, which nothing reads: the file is as good then
			std::string const wav = readCardFile(path);
			bool const right = wav.size() == 44 + bytes && number(wav, 40) == bytes;
			CHECK_TEXT(audioRecorder.lastOneFailed || (right && at < all - 1), when.c_str()); // the last is the flush
			CHECK_TEXT(!audioRecorder.lastOneFailed || !told().empty(), when.c_str());
			failures += audioRecorder.lastOneFailed ? 1 : 0;
		}
		forget({path});
	}
	CHECK_COMPARE(failures, >, 3);
	stop(loop);
}

// Another file has the name a take is to get as its song is saved: the song had that one for its take.
TEST(FailedTake, ATakeWhoseNameIsTakenIsInTheSongWhereItIs) {
	if (noRealCard()) {
		return;
	}
	enum class When { over, amidIt, collected };
	for (When const when : {When::over, When::amidIt, When::collected}) {
		bool const amidIt = when == When::amidIt;
		MainLoop loop;
		SongFile song = aTone();
		toRecord(song, "mix");
		loadSong(song);
		CHECK(save("TAKEN")); // the old one
		record();
		loop.run(1);
		AudioClip& clip = audioClip(1);
		auto const& sample = *clip.recorder->sample;
		std::string const place = sample.filePath.get();
		std::string const temporary = sample.tempFilePathForRecording.get();
		CHECK(temporary.starts_with("SAMPLES/CLIPS/TEMP/"));
		std::vector<uint8_t> const other = wavFile(1, sine(300));
		f_mkdir(place.substr(0, place.rfind('/')).c_str());
		writeCardFile(place, other.data(), other.size());
		savedCalls = 0;
		display->cancelPopup();
		if (!amidIt) {
			endWithTheBar(clip);
			loop.run(2);
			stop(loop);
		}
		CHECK(save("TAKEN", when == When::collected));
		CHECK_TEXT(isTold("error moving temp files"), told().c_str());
		STRCMP_EQUAL(temporary.c_str(), named("TAKEN").c_str());
		CHECK_EQUAL(1, savedCalls); // the song has all of it
		if (amidIt) {
			loop.run(0.2);
			stop(loop);
			std::string const wav = readCardFile(temporary);
			CHECK_COMPARE(number(wav, soundAt(wav) - 4), >, 44100 * 6 / 2);
		}
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		CHECK(isThere(temporary)); // also given up by the other song
		loadSong("SONGS/TAKEN.XML");
		loop.run(0.2);
		CHECK_FALSE(audioClip(1).isEmpty());
		currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = false;
		playbackHandler.playButtonPressed(0);
		Heard const heard = loop.hear(1);
		stop(loop);
		SOUNDS_AS(441, heard, 0.1, 0.8);
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		forget({place, temporary});
	}
}

// The card fails at one access of a save over an old song, the take's move among them. The song on the card is the old one, or
// it has its take, and still has after the next start has put right what a move left.
TEST(FailedTake, ASongSavedAsTheCardFailsNamesItsTakeWhereItIs) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "mix");
	loadSong(song);
	CHECK(save("OLDONE"));
	std::string const old = readCardFile("SONGS/OLDONE.XML");
	record();
	loop.run(1);
	AudioClip& clip = audioClip(1);
	endWithTheBar(clip);
	loop.run(2);
	stop(loop);
	auto& sample = static_cast<Sample&>(*clip.sampleHolder.audioFile);
	std::string const place = sample.filePath.get();
	std::string const temporary = sample.tempFilePathForRecording.get();
	CHECK(!temporary.empty());
	std::string const whole = readCardFile(temporary);
	CHECK_EQUAL(soundAt(whole) + 2 * 44100 * 6, whole.size());
	int saves = 0, inTemp = 0;
	for (int at = -1, all = 0; at < all; at++) {
		std::string const when = "access " + std::to_string(at);
		writeCardFile("SONGS/OLDONE.XML", old.data(), old.size());
		bool saved = false;
		{
			CardFailsOnce const card(at);
			saved = save("OLDONE");
			all = std::min(std::max(all, card.asked()), kMove);
		}
		// the card goes on, and is mounted again, as at the next start
		writeCardFile("SONGS/NEXT.TXT", "x", 1);
		f_unlink("SONGS/NEXT.TXT");
		CHECK(fileSystem.mount(1).has_value());
		hosted::finishMoves("SAMPLES/CLIPS/TEMP", "SAMPLES/CLIPS");
		std::string const now = readCardFile("SONGS/OLDONE.XML");
		CHECK_TEXT(!saved || now != old, when.c_str());
		if (now != old) {
			saves++;
			std::string const has = named("OLDONE");
			CHECK_TEXT(isThere(has), (when + ": the song names " + has).c_str());
			CHECK_TEXT(readCardFile(has) == whole, (when + ": " + has).c_str());
			inTemp += has == temporary ? 1 : 0;
		}
		// The take as it was before the save
		if (!isThere(temporary)) {
			CHECK_EQUAL_TEXT(FR_OK, f_rename(place.c_str(), temporary.c_str()), when.c_str());
		}
		CHECK_FALSE_TEXT(isThere(place), when.c_str());
		sample.filePath.set(place.c_str());
		clip.sampleHolder.filePath.set(place.c_str());
		sample.tempFilePathForRecording.set(temporary.c_str());
		audioFileManager.audioFiles.renameChangedMembers();
		f_unlink("SONGS/TEMP0000.XML");
		display->cancelPopup();
	}
	printf("\na card that fails at one access of a save: %d saves, %d with the take left in TEMP\n", saves, inTemp);
	CHECK_COMPARE(inTemp, >, 0); // or this shows nothing
	loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
	loop.run(0.2);
	forget({temporary});
}

// The same with the take still being recorded: it goes on where its file is, unless the card failed that, which is told.
TEST(FailedTake, ASongSavedAmidATakeAsTheCardFailsNamesItWhereItIs) {
	if (noRealCard()) {
		return;
	}
	SongFile song = aTone();
	toRecord(song, "mix");
	SongFile const other = SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192);
	MainLoop loop;
	int saves = 0;
	std::vector<std::string> takes; // there to the end: the firmware keeps the samples it has read by their names
	for (int at = -1, all = 0; at < all; at++) {
		std::string const when = "access " + std::to_string(at);
		loadSong(song);
		loop.run(0.1);
		f_unlink("SONGS/AMIDFAIL.XML");
		record();
		loop.run(0.5);
		display->cancelPopup();
		savedCalls = 0;
		bool saved = false;
		{
			CardFailsOnce const card(at);
			saved = save("AMIDFAIL");
			all = std::min(std::max(all, card.asked()), kMove);
		}
		if (savedCalls == 0) {
			CHECK_TEXT(!saved || !told().empty(), when.c_str());
		}
		loop.run(0.3);
		stop(loop);
		display->cancelPopup();
		loadSong(other); // which gives the take up
		loop.run(0.2);
		CHECK_TEXT(AudioEngine::firstRecorder == nullptr, when.c_str());
		if (savedCalls != 0) {
			saves++;
			std::string const has = named("AMIDFAIL");
			CHECK_TEXT(isThere(has), (when + ": the song names " + has).c_str());
			std::string const wav = readCardFile(has);
			CHECK_COMPARE_TEXT(number(wav, soundAt(wav) - 4), >, 44100 * 6 / 2, when.c_str());
			CHECK_EQUAL_TEXT(soundAt(wav) + number(wav, soundAt(wav) - 4), wav.size(), when.c_str());
			takes.push_back(has);
		}
	}
	CHECK_COMPARE(saves, >, 3);
	forget(takes);
}

// The card fails a write in the middle of a take, which has its file and its name by then. The clip plays all of it from memory.
// Once the recorder was gone nobody knew that the card lacks its rest: each save after that said all was well.
TEST(FailedTake, ATakeWhoseRestTheCardLacksIsToldOfAtEachSave) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "mix");
	loadSong(song);
	SampleRecorder::millisecondsBetweenSaves = 100;
	record();
	loop.run(0.7);
	AudioClip& clip = audioClip(1);
	CHECK_FALSE(clip.recorder->sample->tempFilePathForRecording.isEmpty());
	{
		CardFailsOnce const card(0);
		for (int i = 0; i < 100 && !clip.recorder->hadCardError; i++) {
			loop.run(0.01);
		}
	}
	CHECK(clip.recorder->hadCardError);
	endWithTheBar(clip);
	loop.run(2.5);
	stop(loop);
	POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
	CHECK_FALSE(clip.isEmpty());
	for (int times = 0; times < 2; times++) {
		display->cancelPopup();
		CHECK(save("NOREST"));
		CHECK_TEXT(isTold("error moving temp files"), told().c_str());
		CHECK_EQUAL(0, savedCalls);
	}
	// Without the take it is a song as any
	char memory[MODEL_STACK_MAX_SIZE];
	clip.clear(nullptr, setupModelStackWithTimelineCounter(memory, currentSong, &clip), true, true);
	display->cancelPopup();
	CHECK(save("NOREST"));
	CHECK_FALSE(isTold("error moving temp files"));
	CHECK_EQUAL(1, savedCalls);
}

// The card fails a take that a saved song has, and the player stops before its end. The clip keeps what there is of it, as it does
// when the card is well: a save after that took the take out of the song without a word. It fails before that first save, or after.
TEST(FailedTake, ATakeStoppedAfterTheCardFailedItIsStillInTheSong) {
	if (noRealCard()) {
		return;
	}
	for (bool const failsBeforeTheSave : {false, true}) {
		std::string const when = failsBeforeTheSave ? "failed before the save" : "failed after the save";
		MainLoop loop;
		SongFile song = aTone();
		toRecord(song, "mix");
		loadSong(song);
		SampleRecorder::millisecondsBetweenSaves = 100;
		record();
		loop.run(0.6);
		AudioClip& clip = audioClip(1);
		auto const theCardFails = [&] {
			CardFailsOnce const card(0);
			for (int i = 0; i < 100 && !clip.recorder->hadCardError; i++) {
				loop.run(0.01);
			}
			CHECK_TEXT(clip.recorder->hadCardError, when.c_str());
		};
		if (failsBeforeTheSave) {
			theCardFails();
		}
		CHECK(save("STOPPED"));
		std::string const take = named("STOPPED");
		CHECK_TEXT(isThere(take), (when + ": " + take).c_str());
		if (!failsBeforeTheSave) {
			theCardFails();
		}
		loop.run(0.2);
		stop(loop);
		POINTERS_EQUAL_TEXT(nullptr, AudioEngine::firstRecorder, when.c_str());
		CHECK_FALSE_TEXT(clip.isEmpty(), when.c_str());
		for (int times = 0; times < 2; times++) {
			display->cancelPopup();
			savedCalls = 0;
			CHECK(save("STOPPED"));
			STRCMP_EQUAL_TEXT(take.c_str(), named("STOPPED").c_str(), when.c_str());
			CHECK_TEXT(isTold("error moving temp files"), (when + ": " + told()).c_str());
			CHECK_EQUAL_TEXT(0, savedCalls, when.c_str());
		}
		// As after a restart: what the card has of it
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		forget({});
		loadSong("SONGS/STOPPED.XML");
		loop.run(0.2);
		CHECK_FALSE_TEXT(audioClip(1).isEmpty(), when.c_str());
		Sample const& sample = static_cast<Sample&>(*audioClip(1).sampleHolder.audioFile);
		CHECK_COMPARE_TEXT((int)sample.lengthInSamples, >, 44100 / 4, when.c_str());
		currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = false;
		playbackHandler.playButtonPressed(0);
		Heard const heard = loop.hear(0.4);
		stop(loop);
		SOUNDS_AS(441, heard, 0.05, 0.25);
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		forget({take});
	}
}

// The card filled up during a take, which got to its end all the same: each save said so until the next start, and after that
// nobody did. The take's file says how long it was to be, so the song says so as it is loaded; and it is as its file then.
TEST(FailedTake, ATakeWhoseRestTheCardLacksIsToldOfAsItsSongIsLoaded) {
	if (noRealCard()) {
		return;
	}
	for (bool const amidIt : {true, false}) { // only saved during the take, or after it too
		std::string const when = amidIt ? "saved during the take" : "saved after it";
		MainLoop loop;
		SongFile song = aTone();
		toRecord(song, "mix");
		loadSong(song);
		SampleRecorder::millisecondsBetweenSaves = 100;
		record();
		loop.run(0.3);
		CHECK(save("CUTSHORT"));
		std::string const take = named("CUTSHORT");
		{
			NearlyFull const full(3);
			endWithTheBar(audioClip(1));
			loop.run(2.5);
			stop(loop);
		}
		CHECK_FALSE_TEXT(audioClip(1).isEmpty(), when.c_str());
		if (!amidIt) {
			CHECK(save("CUTSHORT"));
		}
		std::string const says = "NOT FINISHED: " + take.substr(take.rfind('/') + 1);
		for (char const* const name : {"CUTSHORT", "CUTAGAIN"}) {
			std::string const what = when + ", " + name;
			loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
			loop.run(0.2);
			forget({});
			display->cancelPopup();
			loadSong(std::string("SONGS/") + name + ".XML");
			loop.run(0.2);
			CHECK_COMPARE_TEXT((int)static_cast<Sample*>(audioClip(1).sampleHolder.audioFile)->lengthInSamples, <, 2 * 44100, what.c_str());
			STRCMP_EQUAL_TEXT(says.c_str(), told().c_str(), what.c_str());
			display->cancelPopup();
			savedCalls = 0;
			CHECK(save("CUTAGAIN"));
			CHECK_FALSE_TEXT(isTold("error moving temp files"), what.c_str());
			CHECK_EQUAL_TEXT(1, savedCalls, what.c_str());
		}
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		forget({take});
	}
}

// One that is whole says nothing.
TEST(FailedTake, AWholeTakeIsLoadedWithoutAWord) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "mix");
	loadSong(song);
	record();
	loop.run(0.3);
	CHECK(save("WHOLE"));
	endWithTheBar(audioClip(1));
	loop.run(2.5);
	stop(loop);
	for (bool const again : {false, true}) {
		if (again) {
			CHECK(save("WHOLE"));
		}
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		forget({});
		display->cancelPopup();
		loadSong("SONGS/WHOLE.XML");
		loop.run(0.2);
		CHECK_FALSE(audioClip(1).isEmpty());
		STRCMP_EQUAL("", told().c_str());
	}
}

// Collect Media as soon as a take is over, its rest still on its way to a slow card: the copy lacked it, and nothing said so.
TEST(FailedTake, ATakeThatHasJustEndedIsCollected) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "specificTrack");
	loadSong(song);
	record();
	loop.run(1);
	AudioClip& clip = audioClip(1);
	endWithTheBar(clip);
	loop.run(0.8);
	sdRoutineLock = true; // the card routine isn't let in, as while the card is waited for: the take's end is still to be written
	while (clip.getCurrentlyRecordingLinearly()) {
		loop.run(0.0005);
	}
	sdRoutineLock = false;
	CHECK(AudioEngine::firstRecorder != nullptr); // or this shows nothing
	CHECK(AudioEngine::firstRecorder->status == RecorderStatus::FINISHED_CAPTURING_BUT_STILL_WRITING);
	display->cancelPopup();
	CHECK(save("JUSTENDED", true));
	CHECK_FALSE_TEXT(isTold("collect again"), told().c_str());
	std::string const path = clip.sampleHolder.audioFile->filePath.get();
	std::string name = path.substr(std::strlen("SAMPLES/"));
	std::replace(name.begin(), name.end(), '/', '_');
	std::string const collected = "SONGS/JUSTENDED/" + name;
	CHECK_TEXT(isThere(collected), collected.c_str());
	stop(loop);
	std::string const wav = readCardFile(collected);
	CHECK_EQUAL(2 * 44100 * 6, number(wav, soundAt(wav) - 4));
	CHECK_EQUAL(soundAt(wav) + 2 * 44100 * 6, wav.size());
}

// Collected in the middle of a take the folder can't have it, which is said.
TEST(FailedTake, ATakeThatGoesOnIsNotCollectedAndToldOf) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "mix");
	loadSong(song);
	record();
	loop.run(1);
	display->cancelPopup();
	CHECK(save("GOESON", true));
	CHECK_TEXT(isTold("collect again"), told().c_str());
	CHECK_EQUAL(1, savedCalls); // the song itself has it
	endWithTheBar(audioClip(1));
	loop.run(2);
	stop(loop);
	display->cancelPopup();
	CHECK(save("GOESON", true));
	CHECK_FALSE_TEXT(isTold("collect again"), told().c_str());
}

// The refused take left an empty clip in the arrangement, which the next try there found and played.
TEST(FailedTake, ARefusedTakeLeavesNothingInTheArranger) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "specificTrack");
	toRecord(song, "specificTrack");
	loadSong(song);
	std::vector<Output*> const tracks{audioClip(1).output, audioClip(2).output};
	Clip* const synth = currentSong->sessionClips.getClipAtIndex(0);
	ClipInstance* const tone = synth->output->clipInstances.getElement(synth->output->clipInstances.insertAtKey(0));
	tone->clip = synth;
	tone->length = 4 * 384;
	auto const recordThere = [&](double seconds) {
		display->cancelPopup();
		currentSong->lastClipInstanceEnteredStartPos = 0;
		playbackHandler.recording = RecordingMode::OFF;
		record();
		loop.run(seconds);
	};
	for (Output* const track : tracks) {
		track->armedForRecording = true;
	}
	recordThere(0.5);
	CHECK_TEXT(isTold("already being recorded"), told().c_str());
	int const refused = tracks[0]->recordingInArrangement ? 1 : 0;
	CHECK(tracks[1 - refused]->recordingInArrangement);
	CHECK_FALSE(tracks[refused]->recordingInArrangement);
	CHECK_EQUAL(0, tracks[refused]->clipInstances.getNumElements());
	CHECK_EQUAL(1, currentSong->arrangementOnlyClips.getNumElements());
	POINTERS_EQUAL(&audioClip(1 + refused), tracks[refused]->getActiveClip());
	stop(loop);
	CHECK_EQUAL(0, tracks[refused]->clipInstances.getNumElements());

	// The other one doesn't record any more: now it is this one's
	tracks[1 - refused]->armedForRecording = false;
	recordThere(1);
	CHECK(tracks[refused]->recordingInArrangement);
	stop(loop);
	CHECK_EQUAL(1, tracks[refused]->clipInstances.getNumElements());
	CHECK_FALSE(static_cast<AudioClip*>(tracks[refused]->clipInstances.getElement(0)->clip)->isEmpty());
	// Undone, it is gone again, and the first try's isn't there either
	while (actionLogger.revert(BEFORE)) {}
	CHECK_EQUAL(0, tracks[refused]->clipInstances.getNumElements());
	CHECK_EQUAL(0, currentSong->arrangementOnlyClips.getNumElements());
	currentSong->lastClipInstanceEnteredStartPos = -1;
}

// Refused at the bar, in the audio routine, which drew the popup. It is said by the card routine, whose turn comes later.
TEST(FailedTake, ARefusalIsDrawnOutsideTheAudioRoutine) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song = aTone();
	toRecord(song, "specificTrack");
	song.audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	               "mode=\"Player\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"", false);
	loadSong(song);
	record();
	loop.run(0.5);
	CHECK(audioClip(1).getCurrentlyRecordingLinearly());
	session.toggleClipStatus(&audioClip(2), nullptr, false, 0);
	display->cancelPopup();
	loop.run(1.4);
	CHECK_FALSE(currentSong->isClipActive(&audioClip(2)));
	sdRoutineLock = true; // the card routine isn't let in, as while the card is waited for
	loop.run(0.2);
	bool const launched = currentSong->isClipActive(&audioClip(2));
	bool const toldAtOnce = isTold("already being recorded");
	sdRoutineLock = false;
	CHECK(launched);
	CHECK_FALSE(audioClip(2).getCurrentlyRecordingLinearly());
	CHECK_FALSE(toldAtOnce);
	loop.run(0.1);
	CHECK_TEXT(isTold("already being recorded"), told().c_str());
	stop(loop);
}
