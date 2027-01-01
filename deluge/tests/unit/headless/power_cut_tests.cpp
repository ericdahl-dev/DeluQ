// A pulled plug (../firmware/card_write_order.h): whatever moment it comes at, the card's songs are whole. The card's own
// layer says what it wrote to the image and when that was flushed (host_card::setRecorder()). From that the disk is made as
// a cut could leave it at each moment: everything flushed by then, and of what was written since, none, all, each write
// alone, or all but one, since the kernel puts them on the disk in any order; but never a write without an earlier one to
// the same page of its memory, which is on that page already (card_write_order.h, kTogether). mtools, not the engine, then
// reads the song.
// The C++ library first: the firmware's printf.h, which its screens bring, renames snprintf().
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <cmath>
#include <optional>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>
#include "host_card.h"
#include "deluq_instance.h"
#include "nearly_full.h"
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/save/save_instrument_preset_ui.h"
#include "gui/ui/save/save_kit_row_ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/display/display.h"
#include "model/clip/audio_clip.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/kit.h"
#include "model/note/note_row.h"
#include "model/sample/sample.h"
#include "model/sample/sample_cluster.h"
#include "model/sample/sample_recorder.h"
#include "playback/mode/session.h"
#include "popup_text.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "replace_file.h"
#include "share_sync_engine.h"
#include "share_sync_request.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/storage_manager.h"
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
	/// The clusters a file of the disk's says it is in, as mtools lists them: "<12-14>"; empty if it isn't there or empty.
	std::string clustersOf(std::string const& path) const {
		std::string const shown = run("mshowfat -i " + disk() + " '::" + path + "' 2> /dev/null").text;
		size_t const at = shown.find('<');
		size_t const end = shown.find('>', at);
		return at == std::string::npos || end == std::string::npos ? "" : shown.substr(at, end + 1 - at);
	}

	/// What fsck.fat finds that a file could be lost by: two that share clusters, or one that leads to free ones or too few.
	/// Not clusters that no file has: they are only room lost. Nor that this file, if one is named, leads to free ones.
	std::string harm(std::string const& unfinished) const { return harm(disk(), unfinished); }
	static std::string harm(std::string const& image, std::string const& unfinished) {
		std::istringstream lines(run("fsck.fat -n " + image + " 2>&1").text);
		std::string found, about;
		for (std::string line; std::getline(lines, line);) {
			about = line.starts_with(' ') ? about : line; // a file's path, then what is wrong with it, indented
			if (unfinished.empty() || about != "/" + unfinished || line.find("share clusters") != std::string::npos) {
				found += line + "\n";
			}
		}
		for (char const* const what : {"share clusters", "Contains a free cluster", "cluster chain length is"}) {
			if (found.find(what) != std::string::npos) {
				return found;
			}
		}
		return "";
	}

	/// The disk as it is now in place of the card's, which FatFs then reads afresh.
	void putInTheCardsPlace() const { putInTheCardsPlace(disk()); }
	static void putInTheCardsPlace(std::string const& image) {
		fs::copy_file(image, std::getenv("HEADLESS_CARD"), fs::copy_options::overwrite_existing);
		CHECK(fileSystem.mount(1).has_value());
	}
	/// Start the next try on the same card. Only the sectors written need copying back.
	void undoWrites() {
		int const before = open(disk().c_str(), O_RDONLY | O_CLOEXEC);
		int const card = open(std::getenv("HEADLESS_CARD"), O_WRONLY | O_CLOEXEC);
		CHECK(before >= 0 && card >= 0);
		for (Step& step : done_) {
			if (!step.flush) {
				CHECK_EQUAL((ssize_t)step.bytes.size(), pread(before, step.bytes.data(), step.bytes.size(), step.at));
				put(card, step);
			}
		}
		close(card);
		close(before);
		done_.clear();
		CHECK(fileSystem.mount(1).has_value());
	}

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
/// Files after the ones there in a folder, so that the next one's entry is on another page of the disk than theirs.
void fillAPageOf(std::string const& folder, bool make) {
	for (int i = 0; i < 140; i++) {
		char name[16];
		snprintf(name, sizeof(name), "/FILL%04d.TXT", i);
		if (make) {
			writeCardFile(folder + name, "", 0);
		}
		else {
			f_unlink((folder + name).c_str());
		}
	}
}
/// Fails unless each disk a cut could leave has the old contents or the new, whole, under the file's name; and the
/// temporary file it was written as has no clusters of it, which whoever tidies up would free. How often it was new.
int oldOrNewAtEachCut(Recording& recording, std::string const& path, std::string const& temporary, std::string const& old,
                      std::string const& now, bool flushesHeld = false) {
	CHECK(old != now);
	int cuts = 0, news = 0;
	std::string last;
	recording.eachCut([&](std::string const& when) {
		ShellOutput const file = recording.read(path);
		cuts++;
		CHECK_TEXT(file.ok && (file.text == old || file.text == now), ("lost or broken: " + path + " " + when).c_str());
		std::string const clusters = recording.clustersOf(path);
		CHECK_TEXT(clusters.empty() || clusters != recording.clustersOf(temporary),
		           ("two names for one file: " + path + " " + when).c_str());
		STRCMP_EQUAL_TEXT("", recording.harm(flushesHeld ? temporary : "").c_str(), when.c_str());
		last = file.text == now ? "new" : "old";
		news += file.text == now ? 1 : 0;
	});
	STRCMP_EQUAL("new", last.c_str());
	printf("\npower cut: %s over an old one, cut %d ways: the new one %d times\n", path.c_str(), cuts, news);
	return news;
}
/// A song with one synth, saved nowhere, its clip the current one.
SoundInstrument& loadASynth() {
	loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(0);
	currentSong->setCurrentClip(clip);
	currentUIMode = UI_MODE_NONE;
	changeRootUI(&instrumentClipView);
	return static_cast<SoundInstrument&>(*clip->output);
}
/// A song with a kit of so many drums.
Kit& loadAKit(int howMany) {
	std::string drums, rows;
	for (int i = 0; i < howMany; i++) {
		std::string const n = std::to_string(i);
		drums += "<sound name=\"DRUM" + n + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
		         "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		rows += "<noteRow drumIndex=\"" + n + "\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" volume=\"0x4CCCCCA8\">\n"
		        "</soundParams>\n</noteRow>\n";
	}
	std::string text = SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})).text();
	text.insert(text.find("</instruments>"), "<kit presetName=\"CUTKIT\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                                             + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n");
	text.insert(text.find("</sessionClips>"),
	            "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"CUTKIT\" "
	            "instrumentPresetFolder=\"KITS\" isPlaying=\"0\" isSoloing=\"0\" length=\"384\" section=\"0\" "
	            "affectEntire=\"0\">\n<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	                + rows + "</noteRows>\n</instrumentClip>\n");
	mountTheCard();
	writeCardFile("SONGS/CUTSONG.XML", text.data(), text.size());
	loadSong("SONGS/CUTSONG.XML");
	f_unlink("SONGS/CUTSONG.XML");
	Clip* const clip = currentSong->sessionClips.getClipAtIndex(1);
	CHECK(clip->output->type == OutputType::KIT);
	currentSong->setCurrentClip(clip);
	currentUIMode = UI_MODE_NONE;
	changeRootUI(&instrumentClipView);
	return static_cast<Kit&>(*clip->output);
}
/// The current track saved as a preset of this name, over one of the same, as the save screen does.
bool savePreset(char const* name) {
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveInstrumentPresetUI));
	saveInstrumentPresetUI.enteredText.set(name);
	bool const saved = saveInstrumentPresetUI.performSave(true);
	if (getCurrentUI() == &saveInstrumentPresetUI) {
		saveInstrumentPresetUI.close();
	}
	return saved;
}
/// Old data in the free clusters that FatFs takes next, more than a test needs, which reads as files with clusters.
void leaveOldDataInTheFreeClusters() {
	constexpr DWORD kClusters = 2000;
	DWORD free = 0;
	FATFS* fs = nullptr;
	CHECK_EQUAL(FR_OK, f_getfree("", &free, &fs));
	CHECK(free > kClusters);
	DWORD const lastTaken = fs->last_clst;
	FIL filler{};
	CHECK_EQUAL(FR_OK, f_open(&filler, "FILLER.BIN", FA_WRITE | FA_CREATE_ALWAYS));
	std::string entries;
	while (entries.size() < Cluster::size) {
		entries += "OLDDATA TXT" + std::string(1, ' ') + std::string(14, 'x') + std::string("\x05\x00\x00\x40\x00\x00", 6);
	}
	CHECK_EQUAL(0, entries.size() % Cluster::size);
	for (DWORD i = 0; i < kClusters; i++) {
		UINT written = 0;
		CHECK_EQUAL(FR_OK, f_write(&filler, entries.data(), entries.size(), &written));
	}
	CHECK_EQUAL(FR_OK, f_close(&filler));
	fs->last_clst = lastTaken; // where it looks for a free one first
	f_unlink("FILLER.BIN");
}
/// A sync with this share folder, asked for on the Push, until it is done.
void syncWith(fs::path const& share) {
	share_sync_engine::configure({.shareRoot = share.string(), .quietSeconds = 0});
	share_sync_request::ask();
	auto const giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	do {
		share_sync_engine::tick();
		host_main::run(0.01);
	} while (share_sync_engine::busy() && std::chrono::steady_clock::now() < giveUp);
	share_sync_engine::configure({});
	display->cancelPopup();
}
/// While one lives, the card fails at one of the firmware's reads, writes and flushes, counted from 0, or at that one and
/// every one after it.
class CardFails {
public:
	CardFails(int at, bool andOn) {
		host_card::setFails([this, at, andOn] {
			int const now = asked_++;
			return now == at || (andOn && now > at);
		});
	}
	~CardFails() { stop(); }
	CardFails(CardFails const&) = delete;
	CardFails& operator=(CardFails const&) = delete;
	void stop() { host_card::setFails(nullptr); }
	int asked() const { return asked_; }

private:
	int asked_ = 0;
};
/// The card goes on after a failure: something else is written, with whatever FatFs still held, and it is mounted afresh, as
/// at the next start.
void theCardGoesOn(char const* other) {
	writeCardFile(other, "x", 1);
	f_unlink(other);
	CHECK(fileSystem.mount(1).has_value());
}
char const* const kSaving = ".deluq-saving.tmp"; ///< hosted::kSavingName (replace_file.h)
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
		host_card::setFails(nullptr);
		if (canTest()) {
			f_unlink("SONGS/CUT.XML");
		}
	}

	// With the save screen already open, the first read is the lookup of the file to replace.
	void failLookupAndTryAgain(SaveUI& screen, char const* path) {
		std::string const old = readCardFile(path);
		currentUIMode = UI_MODE_NONE;
		CHECK(openUI(&screen));
		screen.enteredText.set("CUT");
		display->cancelPopup();
		CHECK(fileSystem.mount(1).has_value()); // no directory sector cached
		CardFails card(0, false);
		bool const saved = screen.performSave(true);
		card.stop();
		auto const said = popup_text::slot().read();
		CHECK_FALSE(saved);
		CHECK_EQUAL(1, card.asked());
		CHECK(said.kind == popup_text::Kind::popup);
		STRCMP_EQUAL("SD card error", said.text.data());
		theCardGoesOn("SONGS/CUTNEXT.TXT");
		CHECK(readCardFile(path) == old);
		display->cancelPopup();
		CHECK(screen.performSave(true));
		std::string const now = readCardFile(path);
		CHECK(now != old);
		CHECK(now.size() > 1000);
	}
};

TEST(PowerCut, AFailedLookupLeavesTheOldPresetAndSaysWhy) {
	if (!canTest()) {
		return;
	}
	SoundInstrument& synth = loadASynth();
	CHECK(savePreset("CUT"));
	synth.transpose += 5;
	failLookupAndTryAgain(saveInstrumentPresetUI, "SYNTHS/CUT.XML");
	f_unlink("SYNTHS/CUT.XML");
	changeRootUI(&sessionView);
}

TEST(PowerCut, AFailedLookupLeavesTheOldSongAndSaysWhy) {
	if (!canTest()) {
		return;
	}
	loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})));
	save("CUT");
	currentSong->setBPM(currentSong->calculateBPM() + 10, false);
	failLookupAndTryAgain(saveSongUI, "SONGS/CUT.XML");
}

// Saved over an old one. The engine writes the new song beside it, and the old one's entry in the folder then says where the
// new one is (../../../hosted/replace_file.h): there is no moment without a song of that name.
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
	int cuts = 0, olds = 0, news = 0;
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
			FAIL(("the song is lost or broken " + when).c_str());
		}
	});
	printf("\npower cut: a save of %zu writes and %zu flushes, cut %d ways: the old song %d times, the new one %d\n",
	            recording.writes(), recording.flushes(), cuts, olds, news);
	STRCMP_EQUAL("new", last.c_str()); // once the screen says it is saved, it is
}

// The song's entry in its folder and the temporary file's on different pages of the disk: when the one was renamed to the
// other there was a moment with both, for the same clusters, and whoever deleted the temporary one freed the song's.
TEST(PowerCut, ASongNeverSharesItsClustersWithItsTemporaryFile) {
	if (!canTest()) {
		return;
	}
	save("CUT");
	fillAPageOf("SONGS", true);
	std::string const old = sampled_song::readCardFile("SONGS/CUT.XML");
	currentSong->setBPM(currentSong->calculateBPM() + 10, false);
	Recording recording;
	save("CUT");
	recording.stop();
	fillAPageOf("SONGS", false);
	oldOrNewAtEachCut(recording, "SONGS/CUT.XML", "SONGS/TEMP0000.XML", old, Recording::finished("SONGS/CUT.XML"));
}

// The folder is full, so the temporary file makes it a cluster longer. FatFs put that cluster in the folder's chain before it
// cleared it: a cut in between, and what a deleted file had left there was read as the folder's files.
TEST(PowerCut, AFolderThatGrowsNeverHasOldDataInIt) {
	if (!canTest()) {
		return;
	}
	leaveOldDataInTheFreeClusters();
	f_mkdir("CUTFULL");
	auto const save = [](char const* what) {
		CHECK(StorageManager::createXMLFile("CUTFULL/CUT.XML", smSerializer, true, false) == Error::NONE);
		smSerializer.write(what);
		CHECK(smSerializer.closeFileAfterWriting("CUTFULL/CUT.XML") == Error::NONE);
	};
	save("<old/>");
	int const others = Cluster::size / 32 - 3; // the entries it has room for, but for ., .. and CUT.XML
	char name[32];
	for (int i = 0; i < others; i++) {
		snprintf(name, sizeof(name), "CUTFULL/F%07d.TXT", i);
		writeCardFile(name, "", 0);
	}
	std::string const old = sampled_song::readCardFile("CUTFULL/CUT.XML");
	Recording recording;
	save("<new/>");
	recording.stop();
	std::string const now = Recording::finished("CUTFULL/CUT.XML");
	for (int i = 0; i < others; i++) {
		snprintf(name, sizeof(name), "CUTFULL/F%07d.TXT", i);
		f_unlink(name);
	}
	f_unlink("CUTFULL/CUT.XML");
	f_unlink("CUTFULL");
	oldOrNewAtEachCut(recording, "CUTFULL/CUT.XML", std::string("CUTFULL/") + kSaving, old, now);
}

TEST(PowerCut, AFailedLookupAtReplacementKeepsBothFiles) {
	if (!canTest()) {
		return;
	}
	char const* const from = "SONGS/CUTNEW.XML";
	char const* const to = "SONGS/CUT.XML";
	writeCardFile(from, "new", 3);
	writeCardFile(to, "old", 3);
	// Count the reads to open the source. The next one looks up the destination from the root.
	CHECK(fileSystem.mount(1).has_value());
	CardFails count(-1, false);
	FIL source{};
	CHECK_EQUAL(FR_OK, f_open(&source, from, FA_WRITE));
	count.stop();
	CHECK_EQUAL(FR_OK, f_close(&source));
	CHECK(fileSystem.mount(1).has_value());
	CardFails card(count.asked(), false);
	FRESULT const result = hosted::replaceFile(from, to);
	card.stop();
	CHECK_EQUAL(FR_DISK_ERR, result);
	CHECK(readCardFile(to) == "old");
	CHECK(readCardFile(from) == "new");
	f_unlink(from);
}

// The card fails for a moment as the new file takes the old one's place (../../../hosted/replace_file.h). FatFs still had the
// new entry to write, and wrote it as the file was closed, or with the next file: the save had failed, and yet the old one was
// gone. A failure means the old one, now and later.
TEST(PowerCut, AFileThatFailedToTakeAnothersPlaceNeverTakesIt) {
	if (!canTest()) {
		return;
	}
	std::string const to = "CUTFAIL/CUT.XML";
	std::string const from = std::string("CUTFAIL/") + kSaving;
	std::string const old(700, 'o');
	std::string const now(1200, 'n');
	f_mkdir("CUTFAIL");
	auto const filler = [](int i) { return "CUTFAIL/FILL" + std::to_string(i) + ".TXT"; };
	auto const replaced = [&] { return hosted::replaceFile(from.c_str(), to.c_str()) == FR_OK; };
	auto const start = [&](bool isNew) {
		f_unlink(to.c_str());
		f_unlink(from.c_str());
		if (!isNew) {
			writeCardFile(to, old.data(), old.size());
		}
		writeCardFile(from, now.data(), now.size());
	};
	// The two entries in different sectors of the folder: FatFs goes from one to the other.
	writeCardFile(to, "", 0);
	for (int i = 0; i < 20; i++) {
		writeCardFile(filler(i), "", 0);
	}
	int lastFailed = 0;
	for (bool const isNew : {true, false}) {
		for (bool const andOn : {true, false}) {
			for (int at = 0;; at++) {
				std::string const when = std::string(isNew ? "a new file" : "an old file") + ", access "
				                         + std::to_string(at) + (andOn ? " and on" : "");
				start(isNew);
				CardFails card(at, andOn);
				bool const done = replaced();
				card.stop();
				theCardGoesOn("CUTFAIL/NEXT.TXT");
				FILINFO info{};
				bool const there = f_stat(to.c_str(), &info) == FR_OK;
				std::string const has = there ? sampled_song::readCardFile(to) : "";
				CHECK_TEXT(has == (done ? now : isNew ? "" : old), when.c_str());
				STRCMP_EQUAL_TEXT("", Recording::harm(std::getenv("HEADLESS_CARD"), "").c_str(), when.c_str());
				if (card.asked() <= at) {
					CHECK_TEXT(done, when.c_str());
					break;
				}
				lastFailed = done ? lastFailed : at;
			}
		}
	}
	// The last moment it can fail at, the new entry written and not flushed: with the power gone while the old one is put back,
	// it is still one of the two.
	start(false);
	Recording recording;
	{
		CardFails const card(lastFailed, false);
		CHECK_FALSE(replaced());
	}
	recording.stop();
	int cuts = 0, news = 0;
	std::string last;
	recording.eachCut([&](std::string const& when) {
		ShellOutput const file = recording.read(to);
		CHECK_TEXT(file.ok && (file.text == old || file.text == now), when.c_str());
		std::string const clusters = recording.clustersOf(to);
		CHECK_TEXT(clusters != recording.clustersOf(from), when.c_str());
		STRCMP_EQUAL_TEXT("", recording.harm("").c_str(), when.c_str());
		cuts++;
		news += file.text == now ? 1 : 0;
		last = file.text;
	});
	CHECK(last == old);
	printf("\na failed replacement, cut %d ways: the new one %d times\n", cuts, news);
	for (int i = 0; i < 20; i++) {
		f_unlink(filler(i).c_str());
	}
	f_unlink(from.c_str());
	f_unlink(to.c_str());
	CHECK_EQUAL(FR_OK, f_unlink("CUTFAIL"));
}
// Every access of the save, through the last of the song's text and the replacement.
TEST(PowerCut, ASongWhoseSaveFailedIsStillTheOldOne) {
	if (!canTest()) {
		return;
	}
	loadASynth();
	save("CUT");
	std::string const old = sampled_song::readCardFile("SONGS/CUT.XML");
	writeCardFile("SONGS/TEMP0000.XML", "keep", 4); // this one isn't ours to remove
	fillAPageOf("SONGS", true);
	currentSong->setBPM(currentSong->calculateBPM() + 10, false);
	Recording recording;
	int failures = 0;
	for (int at = 0;; at++) {
		recording.undoWrites();
		currentUIMode = UI_MODE_NONE;
		CHECK(openUI(&saveSongUI));
		saveSongUI.enteredText.set("CUT");
		CardFails card(at, false);
		bool const saved = saveSongUI.performSave(true);
		card.stop();
		if (getCurrentUI() == &saveSongUI) {
			saveSongUI.close();
		}
		display->cancelPopup();
		theCardGoesOn("SONGS/CUTNEXT.TXT");
		std::string const when = "access " + std::to_string(at) + (saved ? ", saved" : ", not saved");
		std::string const has = sampled_song::readCardFile("SONGS/CUT.XML");
		CHECK_TEXT(saved ? has != old && has.size() > 1000 : has == old, when.c_str());
		CHECK_TEXT(readCardFile("SONGS/TEMP0000.XML") == "keep", when.c_str());
		if (!saved) {
			failures++;
			FILINFO info{};
			CHECK_EQUAL_TEXT(FR_NO_FILE, f_stat("SONGS/TEMP0001.XML", &info), when.c_str());
		}
		if (card.asked() <= at) {
			CHECK_TEXT(saved, when.c_str());
			printf("\na card that fails at one of %d accesses in a save: %d times the save failed\n", at, failures);
			break;
		}
	}
	recording.stop();
	fillAPageOf("SONGS", false);
	f_unlink("SONGS/TEMP0000.XML");
	changeRootUI(&sessionView);
	CHECK(failures > 5);
}

// A preset saved over an old one: the old file was emptied first, and a cut left neither.
TEST(PowerCut, APresetSavedOverAnOldOneIsTheOldOneOrTheNewOneWhole) {
	if (!canTest()) {
		return;
	}
	f_unlink("SYNTHS/CUT.XML");
	SoundInstrument& synth = loadASynth();
	CHECK(savePreset("CUT"));
	std::string const old = sampled_song::readCardFile("SYNTHS/CUT.XML");
	synth.transpose += 5;
	Recording recording;
	CHECK(savePreset("CUT"));
	recording.stop();
	std::string const now = Recording::finished("SYNTHS/CUT.XML");
	f_unlink("SYNTHS/CUT.XML");
	changeRootUI(&sessionView);
	oldOrNewAtEachCut(recording, "SYNTHS/CUT.XML", std::string("SYNTHS/") + kSaving, old, now);
}
TEST(PowerCut, AKitRowSavedOverAnOldPresetIsTheOldOneOrTheNewOneWhole) {
	if (!canTest()) {
		return;
	}
	f_unlink("SYNTHS/CUTROW.XML");
	Kit& kit = loadAKit(2);
	auto& clip = static_cast<InstrumentClip&>(*currentSong->sessionClips.getClipAtIndex(1));
	auto& drum = static_cast<SoundDrum&>(*kit.firstDrum);
	auto const saveRow = [&] {
		currentUIMode = UI_MODE_NONE;
		saveKitRowUI.setup(&drum, &clip.noteRows.getElement(0)->paramManager);
		CHECK(openUI(&saveKitRowUI));
		saveKitRowUI.enteredText.set("CUTROW");
		CHECK(saveKitRowUI.performSave(true));
	};
	saveRow();
	std::string const old = sampled_song::readCardFile("SYNTHS/CUTROW.XML");
	drum.transpose += 5;
	Recording recording;
	saveRow();
	recording.stop();
	std::string const now = Recording::finished("SYNTHS/CUTROW.XML");
	f_unlink("SYNTHS/CUTROW.XML");
	changeRootUI(&sessionView);
	oldOrNewAtEachCut(recording, "SYNTHS/CUTROW.XML", std::string("SYNTHS/") + kSaving, old, now);
}

// The card fills up as a kit is saved over a smaller one: the save fails, and the old one is as it was.
TEST(PowerCut, OnAFullCardAPresetSavedOverIsStillTheOldOne) {
	if (!canTest()) {
		return;
	}
	f_mkdir("KITS");
	f_unlink("KITS/CUTKIT.XML");
	loadAKit(1);
	CHECK(savePreset("CUTKIT"));
	std::string const old = sampled_song::readCardFile("KITS/CUTKIT.XML");
	loadAKit(48);
	DWORD freeBefore = 0, freeAfter = 0;
	FATFS* fs = nullptr;
	bool saved = true;
	{
		NearlyFull const full(1);
		f_getfree("", &freeBefore, &fs);
		saved = savePreset("CUTKIT");
		f_getfree("", &freeAfter, &fs);
	}
	std::string const there = sampled_song::readCardFile("KITS/CUTKIT.XML");
	CHECK(savePreset("CUTKIT")); // and with room again it is saved
	std::string const now = sampled_song::readCardFile("KITS/CUTKIT.XML");
	f_unlink("KITS/CUTKIT.XML");
	changeRootUI(&sessionView);
	CHECK(now.size() > 2 * Cluster::size); // or it would have had room
	CHECK_FALSE(saved);
	CHECK(there == old);
	CHECK_EQUAL(freeBefore, freeAfter);
}

// A file copied from the share over the card's: the old one was deleted before the new one had its name, and for a moment
// it could have two.
TEST(PowerCut, AFileFromTheShareIsTheOldOneOrTheNewOneWhole) {
	if (!canTest()) {
		return;
	}
	char name[] = "/tmp/power-cut-share-XXXXXX";
	fs::path const share = mkdtemp(name);
	std::string const old(40000, 'o');
	std::string const theirs(50000, 'n');
	f_mkdir("SYNTHS");
	f_unlink("SYNTHS/CUTSHARE.XML");
	writeCardFile("SYNTHS/CUTSHARE.XML", old.data(), old.size());
	fillAPageOf("SYNTHS", true);
	fs::create_directories(share / "SYNTHS");
	std::ofstream(share / "SYNTHS/CUTSHARE.XML", std::ios::binary) << theirs;
	fs::last_write_time(share / "SYNTHS/CUTSHARE.XML", fs::file_time_type::clock::now() + std::chrono::hours(1)); // the newer
	Recording recording;
	syncWith(share);
	recording.stop();
	std::string const now = Recording::finished("SYNTHS/CUTSHARE.XML");
	fillAPageOf("SYNTHS", false);
	f_unlink("SYNTHS/CUTSHARE.XML");
	fs::remove_all(share);
	CHECK(now == theirs);
	// Its temporary file is written with the flushes held, so half written it may lead to clusters still free: the next start
	// deletes it before anything else is written (share_sync::removeCardLeftovers()), and frees nothing then
	oldOrNewAtEachCut(recording, "SYNTHS/CUTSHARE.XML", "SYNTHS/.deluq-sync.tmp", old, now, true);
}

// New folders come with the file, on a card with old data in its free clusters: a cut never leaves a folder that leads to a
// cluster still free, or not yet cleared, whose old data would be read as its files.
TEST(PowerCut, AFolderFromTheShareNeverHasOldDataInIt) {
	if (!canTest()) {
		return;
	}
	char name[] = "/tmp/power-cut-share-XXXXXX";
	fs::path const share = mkdtemp(name);
	syncWith(share); // what the card has goes into the share first
	leaveOldDataInTheFreeClusters();
	std::string const theirs(3000, 'n');
	fs::create_directories(share / "SYNTHS/CUTNEW/INNER");
	std::ofstream(share / "SYNTHS/CUTNEW/INNER/A.XML", std::ios::binary) << theirs;
	fs::last_write_time(share / "SYNTHS/CUTNEW/INNER/A.XML", fs::file_time_type::clock::now() - std::chrono::minutes(1));
	Recording recording;
	syncWith(share);
	recording.stop();
	std::string const now = Recording::finished("SYNTHS/CUTNEW/INNER/A.XML");
	f_unlink("SYNTHS/CUTNEW/INNER/A.XML");
	f_unlink("SYNTHS/CUTNEW/INNER");
	f_unlink("SYNTHS/CUTNEW");
	fs::remove_all(share);
	CHECK(now == theirs);
	recording.eachCut([&](std::string const& when) {
		STRCMP_EQUAL_TEXT("", recording.harm("SYNTHS/CUTNEW/INNER/.deluq-sync.tmp").c_str(), when.c_str());
	});
}

// The same for a folder that is full, which the file's temporary name makes a cluster longer.
TEST(PowerCut, AFolderThatGrowsForAFileFromTheShareNeverHasOldDataInIt) {
	if (!canTest()) {
		return;
	}
	char name[] = "/tmp/power-cut-share-XXXXXX";
	fs::path const share = mkdtemp(name);
	f_mkdir("SYNTHS");
	f_mkdir("SYNTHS/CUTFULL");
	int const others = Cluster::size / 32 - 2; // the entries it has room for, but for . and ..
	auto const other = [](int i) {
		char path[40];
		snprintf(path, sizeof(path), "SYNTHS/CUTFULL/F%07d.XML", i);
		return std::string(path);
	};
	for (int i = 0; i < others; i++) {
		writeCardFile(other(i), "<sound/>", 8);
	}
	syncWith(share);
	leaveOldDataInTheFreeClusters();
	std::string const theirs(3000, 'n');
	std::ofstream(share / "SYNTHS/CUTFULL/A.XML", std::ios::binary) << theirs;
	fs::last_write_time(share / "SYNTHS/CUTFULL/A.XML", fs::file_time_type::clock::now() - std::chrono::minutes(1));
	Recording recording;
	syncWith(share);
	recording.stop();
	std::string const now = Recording::finished("SYNTHS/CUTFULL/A.XML");
	for (int i = 0; i < others; i++) {
		f_unlink(other(i).c_str());
	}
	f_unlink("SYNTHS/CUTFULL/A.XML");
	f_unlink("SYNTHS/CUTFULL");
	fs::remove_all(share);
	CHECK(now == theirs);
	recording.eachCut([&](std::string const& when) {
		STRCMP_EQUAL_TEXT("", recording.harm("SYNTHS/CUTFULL/.deluq-sync.tmp").c_str(), when.c_str());
	});
}

// A song's samples collected on a card that fills up: the save fails. With room again it is saved, with the samples whole:
// the piece copied the first time was taken for the sample.
TEST(PowerCut, ASampleCutShortByAFullCardIsCopiedAgain) {
	if (!canTest()) {
		return;
	}
	std::string const path = putWav("COLLECT", 3, sine(441));
	loadSong(SongFile(120).synth("type=\"sample\" loopMode=\"2\" fileName=\"" + path + "\"",
	                             "<zone startSamplePos=\"0\" endSamplePos=\"132300\" />\n", SongFile::row(60, {{0, 96}})));
	String collected, from;
	CHECK(audioFileManager.setupAlternateAudioFileDir(collected, "SONGS", "CUT") == Error::NONE);
	CHECK(collected.concatenate("/") == Error::NONE);
	from.set(path.c_str());
	CHECK(audioFileManager.setupAlternateAudioFilePath(collected, collected.getLength(), from) == Error::NONE);
	f_unlink(collected.get());
	auto const collect = [] {
		currentUIMode = UI_MODE_NONE;
		CHECK(openUI(&saveSongUI));
		saveSongUI.enteredText.set("CUT");
		saveSongUI.collectingSamples = true;
		bool const saved = saveSongUI.performSave(true);
		if (getCurrentUI() == &saveSongUI) {
			saveSongUI.close();
		}
		return saved;
	};
	bool saved = true;
	{
		NearlyFull const full(4); // the sample is more, and a folder or two may be made
		saved = collect();
	}
	CHECK(collect());
	std::string const copy = Recording::finished(collected.get());
	std::string const whole = Recording::finished(path);
	f_unlink(collected.get());
	CHECK_FALSE(saved);
	CHECK_EQUAL(whole.size(), copy.size());
	CHECK(copy == whole);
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

namespace {
/// The program started with the card as it is, up to where its song would play, and stopped.
void startAndStop() {
	deluq::Instance({.seconds = 0, .soundCard = {.open = [](std::string&) { return true; }, .lost = [] { return false; }, .close = [] {}},
	                 .log = [](std::string const&) {}})
	    .stop();
}
/// An audio clip's recording of a bar, made and over: where it is until its song is saved, and where it goes then.
struct ClipTake {
	std::string temporary, place;
};
ClipTake recordAClip(char const* songName) {
	loadAStereoSong(SongFile(120).audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                                        "mode=\"Sampler\" inputChannel=\"output\" outputRecordingIndex=\"0\""));
	currentSong->name.set(songName);
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(0));
	sampled_song::MainLoop loop;
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(1);
	CHECK(clip.getCurrentlyRecordingLinearly());
	session.toggleClipStatus(&clip, nullptr, false, 0); // its pad: it ends with its bar
	loop.run(2);
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
	auto const& sample = static_cast<Sample&>(*clip.sampleHolder.audioFile);
	return {.temporary = sample.tempFilePathForRecording.get(), .place = sample.filePath.get()};
}
} // namespace

// How an audio clip's take ended is in its file's header (engine patch 0121), and the header in the file's first sector. A cut
// leaves a take that goes on, or one that is over, all of it there: for a song saved amid an overdub, the old recording or the
// new one.
TEST(PowerCut, ATakesEndIsThereWithAllOfItOrNotAtAll) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	loadAStereoSong(SongFile(120).audioClip(putWav("BEFORE", 1, sine(300)), 0, 44100, 192, "isArmedForRecording=\"1\"",
	                                        "mode=\"Looper/FX\" inputChannel=\"mix\" outputRecordingIndex=\"0\""));
	auto& clip = static_cast<AudioClip&>(*currentSong->sessionClips.getClipAtIndex(0));
	sampled_song::MainLoop loop;
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	CHECK(clip.getCurrentlyRecordingLinearly());
	save("CUTDUB");
	Recording recording;
	session.toggleClipStatus(&clip, nullptr, false, 0); // its pad: it ends with its bar's half
	loop.run(1);
	CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
	recording.stop();
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.2);
	std::string const path = clip.sampleHolder.filePath.get();
	std::string const whole = soundOf(Recording::finished(path), "at the end");
	int goesOn = 0, over = 0;
	recording.eachCut([&](std::string const& when) {
		std::string const wav = recording.read(path).text;
		size_t const at = wav.find("dluq");
		if (wav.empty()) { // nothing of it was saved yet, 5 s being what may be lost
			goesOn++;
			return;
		}
		CHECK_TEXT(at != std::string::npos && at < 512, when.c_str());
		if (numberAt(wav, at + 12) == 0) {
			goesOn++;
			return;
		}
		over++;
		CHECK_EQUAL_TEXT(1, numberAt(wav, at + 12), when.c_str());
		CHECK_EQUAL_TEXT(192, numberAt(wav, at + 24), when.c_str());
		CHECK_TEXT(soundOf(wav, when) == whole, when.c_str());
	});
	CHECK(goesOn > 0 && over > 0);
}

// A song's recording is moved out of TEMP as the song is saved. Cut in the middle of that, the card has two names for one
// recording. Whoever then deleted the one in TEMP, to tidy up, freed the other's clusters for the next file to write over.
// The next start leaves it the name it was to get (hosted::finishMoves()).
TEST(PowerCut, ARecordingCutAsItIsMovedHasOneNameAfterTheNextStart) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	for (char const* const songName : {"", "CUTTAKES"}) { // SAMPLES/CLIPS/REC00000.WAV, or CLIPS/CUTTAKES/output_000.wav, say
		if (*songName != '\0') { // its entries in TEMP on two sectors: a cut can take the long name away and leave the short
			for (char const* const folder : {"SAMPLES/CLIPS", "SAMPLES/CLIPS/TEMP", "SAMPLES/CLIPS/TEMP/CUTTAKES"}) {
				f_mkdir(folder);
			}
			for (int i = 0; i < 13; i++) {
				writeCardFile("SAMPLES/CLIPS/TEMP/CUTTAKES/FILL" + std::to_string(i) + ".TXT", "", 0);
			}
		}
		ClipTake const take = recordAClip(songName);
		CHECK_TEXT(take.temporary.starts_with("SAMPLES/CLIPS/TEMP/"), take.temporary.c_str());
		std::string const whole = sampled_song::readCardFile(take.temporary);
		CHECK(whole.size() > 5 * Cluster::size);
		Recording recording;
		save("CUT");
		recording.stop();
		CHECK(Recording::finished(take.place) == whole);
		std::string const card = std::getenv("HEADLESS_CARD");
		std::string const after = card + ".after";
		fs::copy_file(card, after, fs::copy_options::overwrite_existing);
		int cuts = 0, twoNames = 0;
		recording.eachCut([&](std::string const& when) {
			cuts++;
			bool const moved = recording.read(take.place).text == whole;
			CHECK_TEXT(moved || recording.read(take.temporary).text == whole, ("the recording is lost " + when).c_str());
			if (recording.harm("").empty()) {
				return;
			}
			twoNames++;
			recording.putInTheCardsPlace();
			startAndStop();
			STRCMP_EQUAL_TEXT("", Recording::harm(card, "").c_str(), when.c_str());
			CHECK_TEXT(sampled_song::readCardFile(take.place) == whole, when.c_str());
			FILINFO info{};
			CHECK_EQUAL_TEXT(FR_NO_FILE, f_stat(take.temporary.c_str(), &info), when.c_str());
		});
		Recording::putInTheCardsPlace(after);
		fs::remove(after);
		printf("\npower cut: a recording moved to %s, cut %d ways: two names %d times\n", take.place.c_str(), cuts, twoNames);
		CHECK(twoNames > 0); // or this shows nothing
	}
}

// An unnamed song's take was still in TEMP as the power went, or as another song was loaded. The next unnamed song's first
// take got its number, since only the takes in SAMPLES/CLIPS counted, and wrote over it (engine patch 0098).
TEST(PowerCut, ATakeNotYetSavedIsNotWrittenOverByTheNext) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	for (char const* const songName : {"CUTKEPT", ""}) { // a named song's are in a folder of its own, and never were
		std::vector<std::string> takes, wholes;
		for (int i = 0; i < 3; i++) {
			// As at a start: the firmware knows of no take, only the card has them
			mountTheCard();
			audioFileManager.highestUsedAudioRecordingNumber.fill(-1);
			audioFileManager.highestUsedAudioRecordingNumberNeedsReChecking.set();
			ClipTake const take = recordAClip(songName);
			CHECK_TEXT(take.temporary.starts_with("SAMPLES/CLIPS/TEMP/"), take.temporary.c_str());
			for (size_t old = 0; old < takes.size(); old++) {
				CHECK_TEXT(take.temporary != takes[old], ("the same file again: " + takes[old]).c_str());
				CHECK_TEXT(sampled_song::readCardFile(takes[old]) == wholes[old], ("written over: " + takes[old]).c_str());
			}
			takes.push_back(take.temporary);
			wholes.push_back(sampled_song::readCardFile(take.temporary));
			CHECK(wholes.back().size() > kASecond);
		}
	}
}

namespace {
/// The current song saved under this name with its samples collected. Whether it was.
bool saveCollected(char const* name) {
	currentUIMode = UI_MODE_NONE;
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set(name);
	saveSongUI.collectingSamples = true;
	bool const saved = saveSongUI.performSave(true);
	if (getCurrentUI() == &saveSongUI) {
		saveSongUI.close();
	}
	return saved;
}
/// Fails unless the audio clip of the song saved under this name has a recording on the card, where the firmware looks for
/// it, that is this one.
void hasItsTake(std::string const& name, std::string const& whole) {
	std::string const text = sampled_song::readCardFile("SONGS/" + name + ".XML");
	std::string const attribute = "filePath=\"SAMPLES/CLIPS/";
	size_t const at = text.find(attribute);
	CHECK_TEXT(at != std::string::npos, "the song names no recording");
	size_t const from = at + strlen("filePath=\"");
	String named, collected;
	named.set(text.substr(from, text.find('"', from) - from).c_str());
	CHECK(audioFileManager.setupAlternateAudioFileDir(collected, "SONGS", name.c_str()) == Error::NONE);
	CHECK(collected.concatenate("/") == Error::NONE);
	CHECK(audioFileManager.setupAlternateAudioFilePath(collected, collected.getLength(), named) == Error::NONE);
	FILINFO info{};
	std::string const path = f_stat(collected.get(), &info) == FR_OK ? collected.get() : named.get();
	CHECK_EQUAL_TEXT(FR_OK, f_stat(path.c_str(), &info), ("the song names a recording that isn't there: " + path).c_str());
	CHECK_TEXT(sampled_song::readCardFile(path) == whole, path.c_str());
}
} // namespace

// Collected on a card that fills up, a recording had its new name, and was taken for collected, though its copy failed: the
// next try left it out, and the song named a file that wasn't there (engine patch 0099).
TEST(PowerCut, ARecordingWhoseCollectingFailedIsCollectedAtTheNextTry) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	ClipTake const take = recordAClip("");
	save("CUT");
	std::string const whole = sampled_song::readCardFile(take.place);
	CHECK(whole.size() > 5 * Cluster::size);
	{
		NearlyFull const full(4);
		CHECK_FALSE(saveCollected("CUT"));
	}
	hasItsTake("CUT", whole); // the song saved before, as it was
	CHECK(saveCollected("CUT"));
	hasItsTake("CUT", whole);
}

// The recording was collected for a song of another name, and the sample after it no longer fitted. Collected for the song's
// own name then, it was left out: it was in a collected folder, but the other song's.
TEST(PowerCut, ARecordingCollectedForASongThatWasNotSavedIsCollectedForTheNextToo) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	ClipTake const take = recordAClip("");
	save("CUT");
	std::string const whole = sampled_song::readCardFile(take.place);
	{
		NearlyFull const full(whole.size() / Cluster::size + 1 + 3); // the recording, and folders
		CHECK_FALSE(saveCollected("CUTOTHER"));
	}
	CHECK(saveCollected("CUT"));
	hasItsTake("CUT", whole);
}

namespace {
/// A WAV's channels, by its header.
int channelsOf(std::string const& wav) {
	return (uint8_t)wav.at(22);
}
/// Of a stereo recording's sound, the left side.
std::string leftOf(std::string const& sound) {
	std::string left;
	for (size_t at = 0; at + 6 <= sound.size(); at += 6) {
		left.append(sound, at, 3);
	}
	return left;
}
/// A song of a sound that is the same on both sides, whose recording is made mono once it is over.
void loadACenteredSong() {
	loadSong(SongFile(120).synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                             "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}})));
}
/// Resamples the song now loaded for so long; as it ends, calls this. Where it is on the card, and in memory.
struct Resample {
	std::string path;
	Sample* sample;
};
Resample resample(double seconds, std::function<void()> const& atItsEnd) {
	sampled_song::MainLoop loop;
	playbackHandler.playButtonPressed(0);
	loop.run(0.2);
	CHECK(audioRecorder.beginOutputRecording(AudioRecordingFolder::RESAMPLE, AudioInputChannel::OUTPUT, false, false));
	loop.run(seconds);
	Resample const made{.path = audioRecorder.recorder->filePathCreated.get(), .sample = audioRecorder.recorder->sample};
	atItsEnd();
	audioRecorder.endRecordingSoon();
	loop.run(2);
	CHECK(audioRecorder.recordingSource == AudioInputChannel::NONE); // it has ended
	playbackHandler.endPlayback();
	loop.run(0.2);
	return made;
}
/// Fails unless the clusters the firmware plays this sample from are its file's.
void playsFromItsFile(Resample const& made) {
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, made.path.c_str(), FA_READ));
	int const clusters = (int)((f_size(&file) - 1) / Cluster::size) + 1;
	CHECK_EQUAL(clusters, made.sample->clusters.getNumElements());
	for (int i = 0; i < clusters; i++) {
		CHECK_EQUAL(FR_OK, f_lseek(&file, (FSIZE_t)i * Cluster::size + 1));
		CHECK_EQUAL((uint32_t)(fileSystem.database + (file.clust - 2) * fileSystem.csize), made.sample->clusters.getElement(i)->sdAddress);
	}
	f_close(&file);
}
} // namespace

// A resample that is the same on both sides is made mono once it is over. That was done in its own file, from the start of it
// on: cut in the middle of that, the file said mono, and was so only up to there (engine patch 0100).
TEST(PowerCut, AResampleCutAsItIsMadeMonoIsWhole) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	loadACenteredSong();
	std::optional<Recording> recording;
	Resample const made = resample(7, [&] { recording.emplace(); });
	recording->stop();
	std::string const wav = Recording::finished(made.path);
	CHECK_EQUAL(1, channelsOf(wav));
	std::string const mono = soundOf(wav, "at the end");
	CHECK(mono.size() > 6 * 44100 * 3);
	playsFromItsFile(made);
	int cuts = 0, monos = 0, under_way = 0;
	std::string last;
	size_t const slash = made.path.rfind('/');
	std::string const beside = made.path.substr(0, slash + 1) + kSaving;
	recording->eachCut([&](std::string const& when) {
		cuts++;
		std::string const cut = recording->read(made.path).text;
		std::string const sound = soundOf(cut, when);
		if (channelsOf(cut) == 1) {
			monos++;
			CHECK_TEXT(sound == mono, ("mono, and not whole, " + when).c_str());
		}
		else {
			std::string const left = leftOf(sound);
			CHECK_TEXT(left.size() + 5 * 44100 * 3 + 2 * Cluster::size >= mono.size(), ("more than 5 s lost " + when).c_str());
			if (recording->read(beside).ok) { // the mono one is begun: from then on nothing at all is lost
				under_way++;
				CHECK_EQUAL_TEXT(mono.size(), left.size(), ("the stereo one isn't whole " + when).c_str());
			}
			// It may be a little longer: what is taken off its end for the button is there still
			size_t const both = std::min(left.size(), mono.size());
			CHECK_TEXT(left.compare(0, both, mono, 0, both) == 0, ("not what was recorded " + when).c_str());
		}
		CHECK_TEXT(recording->harm("").find("share clusters") == std::string::npos, ("two files in one place " + when).c_str());
		last = channelsOf(cut) == 1 ? "mono" : "stereo";
	});
	STRCMP_EQUAL("mono", last.c_str());
	CHECK(under_way > 0); // or this shows less than it says
	printf("\npower cut: a resample made mono, cut %d ways: mono %d times, under way %d times\n", cuts, monos, under_way);
	FILINFO info{};
	CHECK_EQUAL(FR_NO_FILE, f_stat(beside.c_str(), &info));
}

// With no room for the mono one beside it, it stays as it was recorded, all of it. Nor may the card's own count of its room be
// trusted: a FAT16 card, as DeluQ's is, has none until somebody has it counted, and FatFs then says 0xFFFFFFFF.
TEST(PowerCut, AResampleIsNotMadeMonoOnACardWithNoRoomForIt) {
	if (!canTest() || sampled_song::noRealCard()) {
		return;
	}
	for (bool const counted : {true, false}) {
		loadACenteredSong();
		NearlyFull const full(8 * kASecond / Cluster::size + 7); // the recording, and not half of it again
		if (!counted) {
			CHECK(fileSystem.mount(1).has_value()); // as at a start
			CHECK_EQUAL(0xFFFFFFFF, fileSystem.free_clst);
		}
		Resample const made = resample(8, [] {});
		std::string const wav = Recording::finished(made.path);
		CHECK_EQUAL(2, channelsOf(wav));
		std::string const sound = soundOf(wav, "at the end");
		CHECK(sound.size() > 79 * kASecond / 10); // the button's latency is taken off its end
		CHECK_EQUAL(sound.size(), made.sample->lengthInSamples * 6);
		CHECK_FALSE(made.sample->unloadable);
		playsFromItsFile(made);
		size_t const slash = made.path.rfind('/');
		FILINFO info{};
		CHECK_EQUAL(FR_NO_FILE, f_stat((made.path.substr(0, slash + 1) + kSaving).c_str(), &info));
	}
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

