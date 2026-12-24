// The song a DeluQ instance (deluq_instance.h) starts with, when it plays samples (sampled_song.h).
#include "sampled_song.h"
#include "deluq_instance.h"

using namespace sampled_song;

namespace {
constexpr char const* kStartSong = "SONGS/HEADLESS.XML";
/// The card's start song, put back however the test ends.
class StartSongAside {
public:
	/// Not mountTheCard(), which gives the scheduler its tasks: that is the instance's to do.
	StartSongAside() {
		bootOnce();
		CHECK(StorageManager::initSD() == Error::NONE);
		was_ = readCardFile(kStartSong);
	}
	~StartSongAside() { writeCardFile(kStartSong, was_.data(), was_.size()); }

private:
	std::string was_;
};
} // namespace

TEST_GROUP(StartSong){};

// The load waits up to 5 s for the starts of the song's samples, which one of the scheduler's tasks reads: so the
// scheduler must run while the song loads. In a process whose main loop has never run, as deluq's when it starts (this
// test by itself: -n), it had no tasks yet, and every start took those 5 s.
TEST(StartSong, TheSchedulerRunsWhileItLoadsSoItsSamplesAreRead) {
	if (std::getenv("HEADLESS_CARD") == nullptr) { // not noRealCard(): that too gives the scheduler its tasks
		return;
	}
	StartSongAside aside;
	f_mkdir("SAMPLES"); // there already, if another test made it
	auto const wav = wavFile(1, sine(441));
	writeCardFile("SAMPLES/STARTING.WAV", wav.data(), wav.size());
	std::string const text = SongFile(120).audioClip("SAMPLES/STARTING.WAV", 0, 44100, 192, "pitchSpeedIndependent=\"1\"").text();
	writeCardFile(kStartSong, text.data(), text.size());
	double const before = host_main::audioRoutineSeconds();
	deluq::Instance instance({.seconds = 0, .soundCard = {.open = [](std::string&) { return true; },
	                                                      .lost = [] { return false; },
	                                                      .close = [] {}},
	                          .log = [](std::string const&) {}});
	CHECK(host_main::audioRoutineSeconds() > before);
	CHECK_FALSE(audioFileManager.loadingQueueHasAnySampleStarts());
	CHECK(instance.stop().songLoaded);
}
