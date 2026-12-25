// A pulled plug (../firmware/card_write_order.h): whatever moment it comes at, the card's songs are whole. The card's own
// layer says what it wrote to the image and when that was flushed (host_card::setRecorder()). From that the disk is made as
// a cut could leave it at each moment: everything flushed by then, and of what was written since, none, all, each write
// alone, or all but one, since the kernel puts them on the disk in any order. mtools, not the engine, then reads the song.
// The C++ library first: the firmware's printf.h, which its screens bring, renames snprintf().
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "host_card.h"
#include "sampled_song.h"
#include "gui/ui/save/save_song_ui.h"
#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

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
	size_t writes() const { return done_.size() - flushes(); }
	size_t flushes() const {
		return (size_t)std::count_if(done_.begin(), done_.end(), [](Step const& s) { return s.flush; });
	}
	/// A file of the disk's; not ok if it isn't there, or its clusters don't lead to its end.
	ShellOutput read(std::string const& path) const { return run("mtype -i " + disk() + " '::" + path + "' 2> /dev/null"); }

	/// Calls check for each disk a cut could leave from here on: from the moment before the first write to the end.
	void eachCut(std::function<void(std::string const& when)> const& check) {
		int const fd = open(disk().c_str(), O_RDWR | O_CLOEXEC);
		CHECK(fd >= 0);
		std::vector<Step const*> unflushed;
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
			as({}, when + "nothing of what wasn't flushed");
			if (unflushed.empty()) {
				return;
			}
			as(unflushed, when + "all of it");
			for (size_t one = 0; unflushed.size() > 1 && one < unflushed.size(); one++) {
				as({unflushed[one]}, when + "only write " + std::to_string(one));
				auto rest = unflushed;
				rest.erase(rest.begin() + (ptrdiff_t)one);
				as(rest, when + "all but write " + std::to_string(one));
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
	static void put(int fd, Step const& step) {
		CHECK_EQUAL((ssize_t)step.bytes.size(), pwrite(fd, step.bytes.data(), step.bytes.size(), step.at));
	}
	std::string disk() const { return dir_ / "card.img"; }
	fs::path dir_;
	std::vector<Step> done_;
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
