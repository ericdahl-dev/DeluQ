// The firmware's own reads and writes of the card, a song's or a preset's, beside what plays (../firmware/host_card.cpp):
// as on the Deluge (RZA1/diskio.c), they let the sample clusters asked for be read first and the audio routine run while
// they wait. Unlike there, nothing else runs meanwhile, and they wait for as long as the card takes.
#include "sampled_song.h"
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include "gui/ui/save/save_song_ui.h"
#include "host_card.h"
#include "hid/matrix/matrix_driver.h"
#include "host_main.h"
#include "host_time.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "scheduler_api.h"
#include "serial_test_peer.h"
#include "simulated_time.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/cluster/cluster.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {
std::atomic<uint32_t> audioRoutineCalls{0};
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
/// Counts the audio routine's calls while it lives.
class CountingAudio {
public:
	CountingAudio() : were_(host_main::audioRoutineHooks()) {
		audioRoutineCalls = 0;
		host_main::setAudioRoutineHooks([] { audioRoutineCalls++; }, were_.after);
	}
	~CountingAudio() { host_main::setAudioRoutineHooks(were_.before, were_.after); }

private:
	host_main::AudioRoutineHooks were_;
};
/// A file of this many bytes, each its place in the file (its low 8 bits), put on the card and opened.
struct OpenFile {
	FIL file{};
	OpenFile(char const* path, size_t size) {
		std::vector<uint8_t> bytes(size);
		for (size_t i = 0; i < size; i++) {
			bytes[i] = uint8_t(i);
		}
		sampled_song::writeCardFile(path, bytes.data(), bytes.size());
		CHECK_EQUAL(FR_OK, f_open(&file, path, FA_READ));
	}
	~OpenFile() { f_close(&file); }
	FRESULT read(std::vector<uint8_t>& into) {
		UINT got = 0;
		return f_read(&file, into.data(), into.size(), &got);
	}
};
/// A song's file but for the preview of the pads it is saved with, which is what they show at that moment.
std::string withoutPreview(std::string song) {
	std::string const name = " preview=\"";
	std::replace(song.begin(), song.end(), '\t', ' ');
	size_t const from = song.find(name);
	return from == std::string::npos ? song : song.erase(from, song.find('"', from + name.size()) + 1 - from);
}
/// The scheduler's clock, the host's plus jumps, while it lives.
class JumpingClock {
public:
	JumpingClock() {
		ahead = 0;
		host_os_timers::setClock([]() -> uint64_t { return host_time::now() + ahead; });
	}
	~JumpingClock() { host_os_timers::setClock(nullptr); }
	static void jump(double seconds) { ahead += uint64_t(seconds * DELUGE_CLOCKS_PER); }

private:
	static inline std::atomic<uint64_t> ahead{0};
};
/// The song now loaded saved under this name, over one of the same name, as the save-song screen does.
bool save(char const* name) {
	currentUIMode = UI_MODE_NONE;
	if (!openUI(&saveSongUI)) {
		return false;
	}
	saveSongUI.enteredText.set(name);
	bool const saved = saveSongUI.performSave(true);
	if (!saved) {
		saveSongUI.close();
	}
	return saved;
}
} // namespace

TEST_GROUP(OwnCardReads) {
	void setup() override {
		if (!noCard()) {
			sampled_song::mountTheCard();
		}
	}
	void teardown() override {
		host_card::setBeforeOwnTransfer(nullptr);
	}
};

// Reading a file a sector at a time, as the firmware reads a song: the audio routine is run for each, so a song that
// plays goes on while another loads.
TEST(OwnCardReads, TheAudioRoutineRunsForEachRead) {
	if (noCard()) {
		return;
	}
	OpenFile file("PIECES.BIN", 64 * 512);
	CountingAudio counting;
	std::vector<uint8_t> sector(512);
	for (int i = 0; i < 64; i++) {
		CHECK_EQUAL(FR_OK, file.read(sector));
		CHECK_EQUAL(1, sector[1]);
	}
	CHECK(audioRoutineCalls >= 64);
}

// A card that takes its time: here, until the audio routine has run 20 more times.
TEST(OwnCardReads, TheAudioRoutineRunsWhileAReadWaitsForTheCard) {
	if (noCard()) {
		return;
	}
	OpenFile file("SLOW.BIN", 512);
	CountingAudio counting;
	host_card::setBeforeOwnTransfer([] {
		uint32_t const from = audioRoutineCalls;
		while (audioRoutineCalls < from + 20) {
			std::this_thread::yield();
		}
	});
	std::vector<uint8_t> sector(512);
	CHECK_EQUAL(FR_OK, file.read(sector));
	CHECK_EQUAL(1, sector[1]);
	CHECK(audioRoutineCalls >= 20);
}

// And often enough: the sound card takes 32 frames every 0.73 ms, so while a read waits for 10 ms the routine has to come
// at least that often, 14 times. By the clock, so the best of 20 reads: a busy machine holds the threads off in some.
TEST(OwnCardReads, TheAudioRoutineRunsForEachPeriodWhileAReadWaits) {
	if (noCard()) {
		return;
	}
	OpenFile file("OFTEN.BIN", 20 * 512);
	CountingAudio counting;
	static std::atomic<uint32_t> most;
	most = 0;
	host_card::setBeforeOwnTransfer([] {
		auto const end = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
		uint32_t const from = audioRoutineCalls;
		std::this_thread::sleep_until(end);
		if (std::chrono::steady_clock::now() < end + std::chrono::milliseconds(1)) { // else it had longer than the 10 ms
			most = std::max<uint32_t>(most, audioRoutineCalls - from);
		}
	});
	std::vector<uint8_t> sector(512);
	for (int i = 0; i < 20; i++) {
		CHECK_EQUAL(FR_OK, file.read(sector));
	}
	printf("the audio routine ran %u times in 10 ms\n", unsigned(most));
	CHECK(most >= 14);
}

// The read is done, and the thread that did it is put off its core as it is about to say so: the audio routine still runs,
// here 20 more times. It had held a lock there that the firmware's thread waited for, with no limit.
TEST(OwnCardReads, TheAudioRoutineRunsWhileTheEndOfAReadIsHeld) {
	if (noCard()) {
		return;
	}
	OpenFile file("HELD.BIN", 512);
	CountingAudio counting;
	static std::atomic<bool> ran;
	ran = false;
	host_card::setAsOwnTransferEnds([] {
		uint32_t const from = audioRoutineCalls;
		for (int ms = 0; ms < 20000 && audioRoutineCalls < from + 20; ms++) { // the limit only ends a run that fails
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ran = audioRoutineCalls >= from + 20;
	});
	std::vector<uint8_t> sector(512);
	CHECK_EQUAL(FR_OK, file.read(sector));
	CHECK_EQUAL(1, sector[1]);
	CHECK(ran);
}

// However long the card takes, a read or a write waits for it: the Deluge gives up after 2 s, which here failed saves that
// the disk then finished.
TEST(OwnCardReads, ACardSlowerThanTheDelugesLimitIsWaitedFor) {
	if (noCard()) {
		return;
	}
	OpenFile file("STUCK.BIN", 512);
	host_card::setBeforeOwnTransfer([] { std::this_thread::sleep_for(std::chrono::milliseconds(2300)); });
	std::vector<uint8_t> sector(512);
	CHECK_EQUAL(FR_OK, file.read(sector));
	CHECK_EQUAL(1, sector[1]);
}

// Every access of a save, in turn, takes 10 s by the firmware's clock (which jumps; the test doesn't wait): the save, over a
// song of the same name, is fine each time, and the song is there, whole.
TEST(OwnCardReads, ASaveOutlastsAStallOfAnyOfItsAccesses) {
	if (noCard()) {
		return;
	}
	sampled_song::loadSong(sampled_song::SongFile().audioClip(sampled_song::putWav("STALL", 1, sampled_song::sine(300)), 0, 44100, 192));
	CHECK(save("STALL"));
	CHECK(save("STALL"));
	std::string const whole = withoutPreview(sampled_song::readCardFile("SONGS/STALL.XML"));
	CHECK(whole.ends_with("</song>\n"));
	static std::atomic<int> accesses;
	static std::atomic<int> stalled;
	accesses = 0;
	stalled = -1;
	CountingAudio counting;
	JumpingClock clock;
	host_card::setBeforeOwnTransfer([] {
		if (accesses++ == stalled) {
			JumpingClock::jump(10);
			// So that whoever waits looks at the clock again
			uint32_t const from = audioRoutineCalls;
			for (int i = 0; i < 2000 && audioRoutineCalls < from + 3; i++) {
				std::this_thread::sleep_for(std::chrono::microseconds(100));
			}
		}
	});
	CHECK(save("STALL"));
	int const inASave = accesses;
	CHECK(inASave > 20);
	for (int i = 0; i < inASave; i++) {
		accesses = 0;
		stalled = i;
		bool const saved = save("STALL");
		stalled = -1;
		std::string const what = "the save's access " + std::to_string(i);
		CHECK_TRUE_TEXT(saved, what.c_str());
		CHECK_TRUE_TEXT(withoutPreview(sampled_song::readCardFile("SONGS/STALL.XML")) == whole, what.c_str());
	}
}

// Only the audio routine runs while the card is waited for, not the scheduler's other tasks: a pad pressed as the save
// screen opens, here the backspace of its keyboard, which looks a name up on the card, waits until the screen is open.
// In the middle of the access it read the card inside it, and the firmware froze (E259).
TEST(OwnCardReads, APadPressedDuringAnAccessWaitsForItsEnd) {
	if (noCard()) {
		return;
	}
	host_main::run(0.05);
	serial_ports::Plug pic(serial_ports::Item::pic);
	serial_test_peer::drainAll(pic, UART_ITEM_PIC);
	static std::atomic<int> tasksInside;
	static std::atomic<bool> inside;
	tasksInside = 0;
	inside = false;
	TaskID const task = addRepeatingTask([] { tasksInside += inside ? 1 : 0; }, 5, 0.0001, 0.0005, 0.001, "test", RESOURCE_NONE);
	uint8_t const backspace = Pad(14, kQwertyHomeRow + 2).toChar();
	CountingAudio counting;
	host_card::setBeforeOwnTransfer([] {
		inside = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
		inside = false;
	});
	CHECK_EQUAL(1, serial_test_peer::press(pic, backspace));
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	host_card::setBeforeOwnTransfer(nullptr);
	CHECK_EQUAL(0, tasksInside);
	CHECK(audioRoutineCalls > 0);
	CHECK_EQUAL(0, matrixDriver.isPadPressed(14, kQwertyHomeRow + 2));
	host_main::run(0.05);
	CHECK(matrixDriver.isPadPressed(14, kQwertyHomeRow + 2));
	serial_test_peer::release(pic, backspace);
	host_main::run(0.05);
	saveSongUI.close();
	removeTask(task);
}

// Sample clusters asked for go first: when the firmware's own read is done so are they, but for the finishing off, which
// waits for the read to end.
TEST(OwnCardReads, TheSampleClustersAskedForAreReadFirst) {
	if (noCard()) {
		return;
	}
	auto const path = sampled_song::putWav("FIRST", 1, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	auto* const clip = static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0));
	auto* const sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	OpenFile file("OWN.BIN", 512);
	std::vector<Cluster*> asked;
	for (int i = 2; i < 10 && i < sample->clusters.getNumElements() - 1; i++) {
		asked.push_back(sample->clusters.getElement(i)->getCluster(sample, i, CLUSTER_ENQUEUE));
		CHECK(asked.back() != nullptr);
	}
	std::vector<uint8_t> sector(512);
	FRESULT const result = file.read(sector);
	audioFileManager.loadAnyEnqueuedClusters();
	bool const pending = audioFileManager.hasClusterLoadsPending();
	offline_render::readWhatWasAskedFor();
	for (Cluster* const cluster : asked) {
		audioFileManager.removeReasonFromCluster(*cluster, "test");
	}
	CHECK_EQUAL(FR_OK, result);
	CHECK_FALSE(asked.empty());
	CHECK_FALSE(pending);
}

// A flush of what was written (card_write_order.h) may take the disk a tenth of a second. Unlike a read or a write it
// doesn't take the card: sample clusters asked for are read meanwhile, and the audio routine runs.
TEST(OwnCardReads, SampleClustersAreReadWhileAFlushWaits) {
	if (noCard()) {
		return;
	}
	auto const path = sampled_song::putWav("FLUSH", 6, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 6 * 44100, 192));
	offline_render::readWhatWasAskedFor();
	auto* const clip = static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0));
	auto* const sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	std::vector<uint8_t> const bytes(512, 1);
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, "FLUSH.BIN", FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	host_card::holdFlushes(true);
	FRESULT const result = f_write(&file, bytes.data(), bytes.size(), &written);
	FRESULT const closed = f_close(&file);
	host_card::holdFlushes(false);
	std::vector<Cluster*> asked;
	for (int i = 2; i < 10 && i < sample->clusters.getNumElements() - 1; i++) {
		asked.push_back(sample->clusters.getElement(i)->getCluster(sample, i, CLUSTER_ENQUEUE));
	}
	CountingAudio counting;
	host_card::setBeforeOwnTransfer([] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); });
	bool const flushed = host_card::flush();
	uint32_t const calls = audioRoutineCalls;
	audioFileManager.loadAnyEnqueuedClusters(); // finishes off what was read
	bool const pending = audioFileManager.hasClusterLoadsPending();
	host_card::setBeforeOwnTransfer(nullptr);
	offline_render::readWhatWasAskedFor();
	for (Cluster* const cluster : asked) {
		audioFileManager.removeReasonFromCluster(*cluster, "test");
	}
	f_unlink("FLUSH.BIN");
	CHECK_EQUAL(FR_OK, result);
	CHECK_EQUAL(FR_OK, closed);
	CHECK(flushed);
	CHECK_FALSE(asked.empty());
	CHECK_FALSE(pending);
	CHECK(calls >= 20);
}

// Sample clusters are read one after another, and the card reader's thread is put off its core when it has read the first and
// goes to sleep: the next is handed over, and the audio routine runs, here 20 more times. It had held a lock there that the
// firmware's thread waited for, with no limit.
TEST(OwnCardReads, TheAudioRoutineRunsWhileTheCardReaderIsHeldBetweenTwoClusters) {
	if (noCard()) {
		return;
	}
	auto const path = sampled_song::putWav("BETWEEN", 1, sampled_song::sine(441));
	sampled_song::loadSong(sampled_song::SongFile().audioClip(path, 0, 44100, 192));
	offline_render::readWhatWasAskedFor();
	auto* const clip = static_cast<AudioClip*>(currentSong->sessionClips.getClipAtIndex(0));
	auto* const sample = static_cast<Sample*>(clip->sampleHolder.audioFile);
	OpenFile file("BETWEEN.BIN", 512);
	static std::atomic<int> held;
	static std::atomic<bool> ran;
	static std::atomic<bool> letGo;
	held = 0;
	ran = false;
	letGo = false;
	CountingAudio counting;
	host_card::setAsCardReaderGoesToSleep([] {
		if (held++ != 0) {
			return;
		}
		uint32_t const from = audioRoutineCalls;
		for (int ms = 0; ms < 20000 && audioRoutineCalls < from + 20; ms++) { // the limit only ends a run that fails
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ran = audioRoutineCalls >= from + 20;
		letGo = true;
	});
	std::vector<Cluster*> asked;
	for (int i = 2; i < 10 && i < sample->clusters.getNumElements() - 1; i++) {
		asked.push_back(sample->clusters.getElement(i)->getCluster(sample, i, CLUSTER_ENQUEUE));
	}
	std::vector<uint8_t> sector(512);
	FRESULT const result = file.read(sector); // waits for the clusters first, and runs the audio routine meanwhile
	host_card::setAsCardReaderGoesToSleep(nullptr);
	for (int ms = 0; ms < 25000 && held > 0 && !letGo; ms++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	offline_render::readWhatWasAskedFor();
	bool loaded = true;
	for (Cluster* const cluster : asked) {
		loaded = loaded && cluster->loaded;
		audioFileManager.removeReasonFromCluster(*cluster, "test");
	}
	CHECK_EQUAL(FR_OK, result);
	CHECK(asked.size() > 1);
	CHECK(held > 0);
	CHECK(ran);
	CHECK(loaded);
}
