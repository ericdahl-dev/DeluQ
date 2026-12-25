// A pulled plug (../firmware/card_write_order.h): whatever moment it comes at, the card's songs are whole. The card's own
// layer says what it wrote to the image and when that was flushed (host_card::setRecorder()). From that the disk is made as
// a cut could leave it at each moment: everything flushed by then, and of what was written since, none, all, each write
// alone, or all but one, since the kernel puts them on the disk in any order; but never a write without an earlier one to
// the same page of its memory, which is on that page already (card_write_order.h, kTogether). mtools, not the engine, then
// reads the song.
// The C++ library first: the firmware's printf.h, which its screens bring, renames snprintf().
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include "host_card.h"
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/save/save_song_ui.h"
#include "hid/display/display.h"
#include "model/clip/audio_clip.h"
#include "model/sample/sample.h"
#include "model/sample/sample_recorder.h"
#include "playback/mode/session.h"
#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace sampled_song;

namespace {
/// A shell command's output, and whether it ended well.
struct ShellOutput {
	std::string text;
	bool ok = false;
};
ShellOutput run(std::string const& command) {
	ShellOutput out;
	if (FILE* const pipe = popen(command.c_str(), "r")) {
		char buffer[4096];
		for (size_t n; (n = fread(buffer, 1, sizeof(buffer), pipe)) > 0;) {
			out.text.append(buffer, n);
		}
		out.ok = pclose(pipe) == 0;
	}
	return out;
}

/// What the card's layer did to the image while one lives, and the image as it was before.
class Recording {
public:
	Recording() {
		char name[] = "/tmp/power-cut-XXXXXX";
		dir_ = mkdtemp(name);
		fs::copy_file(std::getenv("HEADLESS_CARD"), disk());
		host_card::setRecorder([this](host_card::Done const& done) {
			done_.push_back({.flush = done.flush, .at = (off_t)done.at, .bytes = {done.bytes, done.bytes + done.size}});
		});
	}
	~Recording() {
		host_card::setRecorder(nullptr);
		fs::remove_all(dir_);
	}
	void stop() { host_card::setRecorder(nullptr); }
	size_t steps() const { return done_.size(); }
	size_t writes() const { return done_.size() - flushes(); }
	size_t flushes() const {
		return (size_t)std::count_if(done_.begin(), done_.end(), [](Step const& s) { return s.flush; });
	}
	size_t written() const { return written_; }
	/// The same file on the card now.
	static std::string finished(std::string const& path) { return sampled_song::readCardFile(path); }
	/// A file of the disk's; not ok if it isn't there, or its clusters don't lead to its end.
	ShellOutput read(std::string const& path) const { return run("mtype -i " + disk() + " '::" + path + "' 2> /dev/null"); }

	/// Calls check for each disk a cut could leave from here on: from the moment before the first write to the end.
	/// written() is how much had been written to the image by then.
	void eachCut(std::function<void(std::string const& when)> const& check) {
		int const fd = open(disk().c_str(), O_RDWR | O_CLOEXEC);
		CHECK(fd >= 0);
		std::vector<Step const*> unflushed;
		written_ = 0;
		auto const as = [&](std::vector<Step const*> const& there, std::string const& when) {
			std::vector<Step> were;
			for (Step const* const step : there) {
				Step was{.flush = false, .at = step->at, .bytes = std::vector<std::byte>(step->bytes.size())};
				CHECK_EQUAL((ssize_t)was.bytes.size(), pread(fd, was.bytes.data(), was.bytes.size(), was.at));
				were.push_back(std::move(was));
				put(fd, *step);
			}
			check(when);
			for (auto was = were.rbegin(); was != were.rend(); ++was) {
				put(fd, *was);
			}
		};
		auto const cutHere = [&](size_t step) {
			std::string const when = "after step " + std::to_string(step) + " of " + std::to_string(done_.size()) + ", ";
			if (unflushed.size() > 6 && unflushed.size() % 8 != 0) {
				return; // and every eighth moment, as nothing leads to them yet
			}
			as({}, when + "nothing of what wasn't flushed");
			if (unflushed.empty()) {
				return;
			}
			as(unflushed, when + "all of it");
			for (size_t one = 0; unflushed.size() > 1 && one < unflushed.size(); one++) {
				// Of many (the sound of a recording between two saves), the oldest and the newest will do.
				if (unflushed.size() > 6 && one > 0 && one + 1 < unflushed.size()) {
					continue;
				}
				auto const samePage = [&](Step const* const other) {
					return !other->bytes.empty() && other->at / kPage <= lastOf(*unflushed[one]) / kPage
					       && lastOf(*other) / kPage >= unflushed[one]->at / kPage;
				};
				auto const here = unflushed.begin() + (ptrdiff_t)one;
				if (std::none_of(unflushed.begin(), here, samePage)) {
					as({unflushed[one]}, when + "only write " + std::to_string(one));
				}
				if (std::none_of(here + 1, unflushed.end(), samePage)) {
					auto rest = unflushed;
					rest.erase(rest.begin() + (ptrdiff_t)one);
					as(rest, when + "all but write " + std::to_string(one));
				}
			}
		};
		cutHere(0);
		for (size_t i = 0; i < done_.size(); i++) {
			if (done_[i].flush) {
				for (Step const* const step : unflushed) {
					put(fd, *step);
				}
				unflushed.clear();
			}
			else {
				unflushed.push_back(&done_[i]);
				written_ += done_[i].bytes.size();
			}
			cutHere(i + 1);
		}
		close(fd);
	}

private:
	struct Step {
		bool flush;
		off_t at;
		std::vector<std::byte> bytes;
	};
	/// A page of the kernel's memory, which goes to the disk as it is at that moment.
	static constexpr off_t kPage = 4096;
	static off_t lastOf(Step const& step) { return step.at + (off_t)step.bytes.size() - 1; }
	static void put(int fd, Step const& step) {
		CHECK_EQUAL((ssize_t)step.bytes.size(), pwrite(fd, step.bytes.data(), step.bytes.size(), step.at));
	}
	std::string disk() const { return dir_ / "card.img"; }
	fs::path dir_;
	std::vector<Step> done_;
	size_t written_ = 0;
};

/// The song now loaded saved under this name, over one of the same name, as the save-song screen does.
void save(char const* name) {
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set(name);
	CHECK(saveSongUI.performSave(true));
}
/// Whether the engine can save: not without a card, nor on one mtools isn't there to read.
bool canTest() {
	return std::getenv("HEADLESS_CARD") != nullptr && run("mtype --version 2> /dev/null").ok;
}
} // namespace

TEST_GROUP(PowerCut) {
	void setup() override {
		if (canTest()) {
			sampled_song::mountTheCard();
			f_unlink("SONGS/CUT.XML");
		}
	}
	void teardown() override {
		host_card::setRecorder(nullptr);
		if (canTest()) {
			f_unlink("SONGS/CUT.XML");
		}
	}
};

// Saved over an old one. The engine writes the new song beside it, deletes the old and gives the new its name: between
// those two, here as on the Deluge, the new one is there whole under the name it was written with.
TEST(PowerCut, ASongSavedOverAnOldOneIsTheOldOneOrTheNewOneWhole) {
	if (!canTest()) {
		return;
	}
	save("CUT");
	std::string const old = sampled_song::readCardFile("SONGS/CUT.XML");
	currentSong->setBPM(currentSong->calculateBPM() + 10, false); // so the new one differs
	Recording recording;
	save("CUT");
	recording.stop();
	std::string const now = sampled_song::readCardFile("SONGS/CUT.XML");
	CHECK(old != now);
	CHECK(now.size() > 1000);
	int cuts = 0, olds = 0, news = 0, unnamed = 0;
	std::string last;
	recording.eachCut([&](std::string const& when) {
		ShellOutput const song = recording.read("SONGS/CUT.XML");
		cuts++;
		if (song.ok && song.text == old) {
			olds++;
			last = "old";
		}
		else if (song.ok && song.text == now) {
			news++;
			last = "new";
		}
		else {
			ShellOutput const beside = recording.read("SONGS/TEMP0000.XML");
			CHECK_TEXT(!song.ok && song.text.empty() && beside.ok && beside.text == now,
			           ("the song is lost or broken " + when).c_str());
			unnamed++;
			last = "unnamed";
		}
	});
	printf("\npower cut: a save of %zu writes and %zu flushes, cut %d ways: the old song %d times, the new one %d, the "
	            "new one not yet named %d\n",
	            recording.writes(), recording.flushes(), cuts, olds, news, unnamed);
	STRCMP_EQUAL("new", last.c_str()); // once the screen says it is saved, it is
}

// Saved under a new name: until it is there whole, there is none, or an empty one, as on the Deluge.
TEST(PowerCut, ANewSongIsThereWholeOnceItIsSaved) {
	if (!canTest()) {
		return;
	}
	Recording recording;
	save("CUT");
	recording.stop();
	std::string const now = sampled_song::readCardFile("SONGS/CUT.XML");
	bool whole = false;
	recording.eachCut([&](std::string const& when) {
		ShellOutput const song = recording.read("SONGS/CUT.XML");
		whole = song.ok && song.text == now;
		CHECK_TEXT(whole || song.text.empty(), ("half a song " + when).c_str());
	});
	CHECK(whole);
}

namespace {
uint32_t numberAt(std::string const& bytes, size_t at) {
	uint32_t number = 0;
	std::memcpy(&number, bytes.data() + at, 4);
	return number;
}
/// A recording as it is on a disk: its sound, by its header. It fails if the header says more than there is.
std::string soundOf(std::string const& wav, std::string const& when) {
	CHECK_TEXT(wav.size() > 44 && wav.compare(0, 4, "RIFF") == 0 && wav.compare(8, 4, "WAVE") == 0, when.c_str());
	CHECK_TEXT(numberAt(wav, 4) + 8 <= wav.size(), ("the header's size, " + when).c_str());
	for (size_t at = 12; at + 8 <= wav.size();) {
		uint32_t const size = numberAt(wav, at + 4);
		if (wav.compare(at, 4, "data") == 0) {
			CHECK_TEXT(at + 8 + size <= wav.size(), ("the data's size, " + when).c_str());
			return wav.substr(at + 8, size);
		}
		at += 8 + size + size % 2;
	}
	FAIL(("no data, " + when).c_str());
	return "";
}
constexpr size_t kASecond = 44100 * 2 * 3;
// The recordings these tests make stay on the card. The firmware keeps each in its list of files, and deleted behind its back
// the next would get the same path: it finds its files by their paths, and three of one path it can't tell apart.

/// Fails unless each disk a cut could leave has these recordings, made at once (by their paths as they were written), up to
/// 5 s before, and the bit still on its way to the card; and all of them at the end.
void areThereAtEachCut(Recording& recording, std::vector<std::string> const& paths) {
	std::vector<std::string> wholes;
	for (std::string const& path : paths) {
		wholes.push_back(soundOf(Recording::finished(path), "at the end"));
	}
	std::string const atTheEnd = "after step " + std::to_string(recording.steps()) + " ";
	size_t shortest = SIZE_MAX;
	int cuts = 0;
	recording.eachCut([&](std::string const& when) {
		cuts++;
		// What of each had been written by then, about: a folder's sectors, and a cluster or two of the other's, count too.
		size_t const written = recording.written() / paths.size();
		for (size_t i = 0; i < paths.size(); i++) {
			std::string const what = paths[i] + ", " + when;
			std::string const wav = recording.read(paths[i]).text;
			if (wav.empty()) {
				CHECK_TEXT(written < 5 * kASecond + 4 * Cluster::size, ("nothing of it: " + what).c_str());
				continue;
			}
			std::string const sound = soundOf(wav, what);
			CHECK_TEXT(sound.size() + 5 * kASecond + 4 * Cluster::size >= written, ("more than 5 s lost: " + what).c_str());
			CHECK_TEXT(wholes[i].compare(0, sound.size(), sound) == 0, ("not what was recorded: " + what).c_str());
			CHECK_TEXT(!when.starts_with(atTheEnd) || sound == wholes[i], ("not all of it once it is over: " + what).c_str());
			shortest = std::min(shortest, sound.size());
		}
	});
	printf("\npower cut: %zu recording%s of %.1f s, %zu flushes, cut %d ways: nothing before %.1f s\n", paths.size(),
	       paths.size() > 1 ? "s at once" : "", (double)wholes[0].size() / kASecond, recording.flushes(), cuts,
	       (double)shortest / kASecond);
}
/// A song of a stereo sound, a different pitch on each side, so that neither is dropped from a recording as the other's
/// double.
void loadAStereoSong(SongFile song = SongFile(120)) {
	auto const path = putWav("STEREO", 1, [](double t, int side) { return 0.4 * std::sin(2 * M_PI * (side ? 660 : 441) * t); },
	                         {.channels = 2});
	loadSong(song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + path + "\"",
	                    "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}})));
}
} // namespace

// A recording of the output (resampling), 12 s of it. Before engine patch 0044 its folder entry had no size until it was
// over, and a cut lost it all.
TEST(PowerCut, ARecordingLosesFiveSecondsAtMost) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	loadAStereoSong();
	sampled_song::MainLoop loop;
	playbackHandler.playButtonPressed(0);
	loop.run(0.2);
	Recording recording;
	CHECK(audioRecorder.beginOutputRecording(AudioRecordingFolder::RESAMPLE, AudioInputChannel::OUTPUT, false, false));
	loop.run(12);
	std::string const path = audioRecorder.recorder->filePathCreated.get();
	audioRecorder.endRecordingSoon();
	loop.run(1);
	recording.stop();
	playbackHandler.endPlayback();
	loop.run(0.2);
	CHECK(path.starts_with("SAMPLES/RESAMPLE/"));
	areThereAtEachCut(recording, {path});
}

// Two at once: an audio clip recording the mix, whose file has a loop in its header too, beside a recording of the output.
// An unsaved song's clips are in SAMPLES/CLIPS/TEMP, as on the Deluge.
TEST(PowerCut, TwoRecordingsAtOnceEachLoseFiveSecondsAtMost) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	loadAStereoSong(SongFile(120).audioClip("", 0, 0, 384 * 4, "isArmedForRecording=\"1\"",
	                                        "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
	// The audio clip was added first, so it is the song's first.
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(0));
	CHECK(clip.type == ClipType::AUDIO);
	sampled_song::MainLoop loop;
	Recording recording;
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	CHECK(audioRecorder.beginOutputRecording(AudioRecordingFolder::RESAMPLE, AudioInputChannel::OUTPUT, false, false));
	loop.run(7.5);
	CHECK(clip.getCurrentlyRecordingLinearly());
	std::string const clips = clip.recorder->filePathCreated.get();
	std::string const outputs = audioRecorder.recorder->filePathCreated.get();
	session.toggleClipStatus(&clip, nullptr, false, 0); // its pad: it ends with its 4 bars, 8 s
	loop.run(1);
	CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
	audioRecorder.endRecordingSoon();
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(1);
	recording.stop();
	CHECK(clips.starts_with("SAMPLES/CLIPS/TEMP/"));
	areThereAtEachCut(recording, {clips, outputs});
}

// The card fills up as it records: what was saved until then plays.
TEST(PowerCut, OnAFullCardWhatWasSavedPlays) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	loadAStereoSong();
	sampled_song::MainLoop loop;
	playbackHandler.playButtonPressed(0);
	loop.run(0.2);
	DWORD free = 0;
	FATFS* fs = nullptr;
	CHECK_EQUAL(FR_OK, f_getfree("", &free, &fs));
	DWORD const left = 13 * kASecond / Cluster::size;
	FIL filler{};
	CHECK_EQUAL(FR_OK, f_open(&filler, "FILLER.BIN", FA_WRITE | FA_CREATE_ALWAYS));
	CHECK_EQUAL(FR_OK, f_lseek(&filler, (FSIZE_t)(free - left) * Cluster::size)); // its clusters, whatever is in them
	CHECK_EQUAL(FR_OK, f_close(&filler));
	CHECK(audioRecorder.beginOutputRecording(AudioRecordingFolder::RESAMPLE, AudioInputChannel::OUTPUT, false, false));
	loop.run(1);
	std::string const path = audioRecorder.recorder->filePathCreated.get();
	loop.run(16);
	audioRecorder.endRecordingSoon();
	loop.run(1);
	playbackHandler.endPlayback();
	loop.run(0.2);
	std::string const wav = Recording::finished(path);
	f_unlink("FILLER.BIN");
	display->cancelPopup();
	std::string const sound = soundOf(wav, "on a full card");
	printf("\na full card: %.1f s in the file, %.1f s by its header\n", (double)wav.size() / kASecond,
	       (double)sound.size() / kASecond);
	CHECK(sound.size() >= 10 * kASecond); // without the saves the header says 5 s, whatever is there
}

