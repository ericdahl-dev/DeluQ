// The export page (push_export_page.h; the design: docs/ux/push-export-page.md): its display against the design's pictures, pixel for
// pixel, and what its controls do. The export behind it is a stand-in: its state is what a test says.
#include "CppUTest/TestHarness.h"
#include "page_shot.h"
#include "push_export_page.h"
#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace surface::export_page;
using export_job::Kind;
using export_job::Phase;
using export_job::Why;
using Step_ = export_job::Step;
namespace page_shot = surface::page_shot;

namespace {
struct Reference {
	char const* name;
	std::array<uint32_t, 20> bands; ///< The CRC-32 of every 8 rows of the picture, as RGB bytes
};
std::vector<Reference> const kReferences = {
#include "push_export_page_reference.inc"
};

/// The design's example: so many minutes of files, 15.9 MB each in stereo; and what takes so many seconds, 10 for the card and 25 a minute.
Cost cost(double minutes, double takes) {
	auto const low = uint64_t(minutes * 7'950'000);
	return {{low, low * 2}, (takes - 10) * 60 / 25};
}
Cost const kLoops = cost(5.6, 40);
Choice const kArrangement{Tracks::arrangement, 32, 64, cost(16 * 74 / 60. + 5.6, 58)};
Choice const kSongView{Tracks::songView, 16, 32, cost(16 * 42 / 60. + 5.6, 45)};
Choice const kNone{Tracks::none, 0, 0, kLoops};

Song nightBus() {
	return {.loaded = true, .name = "Night Bus", .clips = 24, .choices = {kArrangement, kSongView, kNone}};
}
Song fourEngines() {
	Song song = nightBus();
	song.name = "Four Engines";
	song.choices[0] = {Tracks::arrangement, 128, 256, cost(23 * 266 / 60. + 5.6, 170)};
	return song;
}
Song onlyArranged() {
	Song song = nightBus();
	song.clips = 0;
	song.choices = {{Tracks::arrangement, 32, 64, cost(16 * 74 / 60., 41)}};
	return song;
}
export_job::State idle(uint64_t spare = 512'000'000) {
	export_job::State job;
	job.spare = spare;
	return job;
}
constexpr char const* kLongest = "The very long name of a song that never ends 12";

/// The page as a player has it: opened at 0 with this song, and looked at from 1 on.
struct Opened {
	ExportPage page;
	Song song;
	export_job::State job;
	double now = 1;

	explicit Opened(Song const& of = nightBus(), export_job::State const& with = idle()) : song(of), job(with) {
		page.see(song, job, 0);
		page.open(0);
	}
	void see() { page.see(song, job, now); }
	/// Starts, and the export says this.
	void starts() {
		page.lowerButton(0, now);
		CHECK(page.take().has_value());
		job.run++;
		job.phase = Phase::working;
		see();
		now += 1;
	}
	void at(Step_ step, uint32_t at, uint32_t of, double done, std::optional<int> left) {
		job.at = {.step = step, .at = at, .of = of};
		job.done = done;
		job.secondsLeft = left;
		see();
		now += 1;
	}
	void ends(Phase phase, Why why = Why::none) {
		job.phase = phase;
		job.why = why;
		see();
		now += 1;
	}
	void isDone(int tracks, int loops, uint64_t megabytes, std::vector<export_job::Thing> check = {}) {
		job.trackFiles = tracks;
		job.loopFiles = loops;
		job.bytes = megabytes * 1'000'000;
		job.check = std::move(check);
		ends(Phase::done);
	}
	int chosen() const {
		Page const shown = page.page();
		for (int i = 0; i < 3; i++) {
			if (shown.keys[size_t(i)] && shown.keys[size_t(i)]->chosen) {
				return i;
			}
		}
		return -1;
	}
	bool has(int key) const { return page.page().keys[size_t(key)].has_value(); }
};

Opened working(Song const& song = nightBus()) {
	Opened it(song);
	it.starts();
	return it;
}
Opened finished(char const* folder = "NIGHT BUS-20261231-143005") {
	Opened it = working();
	it.job.folder = folder;
	return it;
}
Opened blockedBy(std::function<void(Song&, export_job::State&)> const& what) {
	Song song = nightBus();
	export_job::State job = idle();
	what(song, job);
	return Opened(song, job);
}
Opened failedBy(Why why, int turned = 0) {
	Opened it;
	it.page.turn(0, turned, 1);
	it.now = 2;
	it.starts();
	it.ends(Phase::failed, why);
	return it;
}

std::map<std::string, std::function<Opened()>> const kCases{
    {"02-ready", [] { return Opened(); }},
    {"03-ready-song-view", [] { Opened it; it.page.touch(0, true); it.page.turn(0, 1, 1); return it; }},
    {"04-ready-no-arrangement", [] { Song song = nightBus(); song.choices.erase(song.choices.begin()); return Opened(song); }},
    {"05-loops-only", [] { Opened it; it.page.turn(0, 5, 1); return it; }},
    {"06-stops-the-song", [] { return blockedBy([](Song& song, auto&) { song.playing = true; }); }},
    {"07-working-out-the-room", [] { return blockedBy([](Song& song, auto&) { song.choices[0].cost.reset(); }); }},
    {"08-may-not-fit", [] { return blockedBy([](Song& song, auto&) { song.choices[0] = {Tracks::arrangement, 64, 128, cost(16 * 140 / 60. + 5.6, 95)}; }); }},
    {"09-no-room", [] { return Opened(fourEngines()); }},
    {"10-no-room-at-all", [] { Opened it(fourEngines(), idle(12'000'000)); it.page.turn(0, 2, 1); return it; }},
    {"11-in-the-way-recording", [] { return blockedBy([](Song& song, auto&) { song.recording = true; song.take = true; }); }},
    {"12-in-the-way-other-export", [] { return blockedBy([](Song&, auto& job) { job.another = true; }); }},
    {"13-nothing-to-export", [] { return blockedBy([](Song& song, auto&) { song.choices.clear(); }); }},
    {"13b-no-song", [] { return Opened(Song{}); }},
    {"14-working-song", [] { return working(); }},
    {"15-working-tracks", [] { Opened it = working(); it.at(Step_::tracks, 23, 32, 0.31, 48); return it; }},
    {"16-working-loops", [] {
	     Opened it = working();
	     it.song.name = "Four Engines";
	     it.at(Step_::loops, 3, 4, 0.785, 80);
	     return it;
     }},
    {"17-working-set", [] { Opened it = working(); it.at(Step_::set, 0, 0, 1, 5); return it; }},
    {"18-canceling", [] { Opened it = working(); it.job.phase = Phase::canceling; it.at(Step_::tracks, 23, 32, 0.31, 48); return it; }},
    {"19-canceled", [] { Opened it = working(); it.ends(Phase::canceled); return it; }},
    {"20-done", [] { Opened it = finished(); it.isDone(16, 30, 214); return it; }},
    {"21-done-check", [] {
	     Opened it = finished();
	     it.isDone(16, 30, 214, {{Kind::missing, "02 DRUMS 03 OPEN HAT"}, {Kind::missing, "03 LEAD - SECTION 2"}, {Kind::silent, "Clap 3"},
	                             {Kind::clipped, "01 BASS"}, {Kind::cutOff, "05 PAD"}});
	     return it;
     }},
    {"22-done-check-one", [] { Opened it = finished(); it.isDone(16, 30, 214, {{Kind::silent, "CLAP 3"}}); return it; }},
    {"23-failed-full", [] { return failedBy(Why::full); }},
    {"24-failed-card", [] { return failedBy(Why::card); }},
    {"25-failed-share", [] { return failedBy(Why::share); }},
    {"26-failed-memory", [] { return failedBy(Why::memory); }},
    {"27-failed-ended", [] { return failedBy(Why::ended); }},
    {"29-power-cut-notice", [] { return blockedBy([](Song&, auto& job) { job.cleared = true; }); }},
    {"33-longest-working", [] { Opened it = working(); it.song.name = kLongest; it.at(Step_::tracks, 9999, 9999, 0.999, 35999); return it; }},
    {"34-longest-done", [] {
	     Opened it = finished("The very long name of a song that never ends 12-20261231-143005");
	     it.song.name = kLongest;
	     it.isDone(199, 1024, 19800);
	     return it;
     }},
    {"35-longest-check", [] {
	     Opened it = finished("The very long name of a song that never ends 12-20261231-143005");
	     std::vector<export_job::Thing> things;
	     for (int i = 0; i < 40; i++) {
		     things.push_back({Kind::silent, "A very long name of a sample 12"});
		     things.push_back({Kind::clipped, "01 A very long name of a track 12"});
		     things.push_back({Kind::cutOff, "12 A very long name of a track 01 A very long name of a drum 7"});
	     }
	     it.isDone(1, 1, 1, things);
	     it.page.turnMaster(99, it.now);
	     return it;
     }},
    {"36-no-clip-is-on", [] { return blockedBy([](Song& song, auto&) { song.choices = {kNone}; }); }},
    {"37-working-loops-only", [] { Opened it; it.page.turn(0, 2, 1); it.starts(); it.at(Step_::loops, 2, 4, 0.4, 30); return it; }},
    {"38-in-the-way-wav-take", [] { return blockedBy([](Song& song, auto& job) { song.take = true; job.another = true; }); }},
    {"39-in-the-way-shared-folder", [] { return blockedBy([](Song& song, auto& job) { job.shareFailed = true; job.spare.reset(); song.loading = true; }); }},
    {"40-in-the-way-loading", [] { return blockedBy([](Song& song, auto&) { song.loading = true; }); }},
    {"41-only-the-arrangement", [] { return Opened(onlyArranged()); }},
    {"42-only-the-arrangement-no-room", [] { return Opened(onlyArranged(), idle(12'000'000)); }},
    {"43-working-only-the-arrangement", [] { Opened it = working(onlyArranged()); it.at(Step_::tracks, 23, 32, 0.37, 26); return it; }},
    {"44-done-only-the-arrangement", [] { Opened it = finished(); it.isDone(16, 0, 166); return it; }},
    {"45-working-ending", [] { Opened it = working(); it.at(Step_::tracks, 33, 32, 0.45, 38); return it; }},
    {"46-working-still-at-it", [] {
	     Opened it = working();
	     it.song.name = "Four Engines";
	     it.job.still = true;
	     it.at(Step_::loops, 3, 4, 0.785, 80);
	     return it;
     }},
    {"47-failed-full-loops-only", [] { return failedBy(Why::full, 2); }},
};
} // namespace

TEST_GROUP(PushExportPage){};

TEST(PushExportPage, ItsPicturesAreTheDesigns) {
	std::string wrong;
	for (Reference const& reference : kReferences) {
		auto const found = kCases.find(reference.name);
		if (found == kCases.end()) {
			wrong += std::string(reference.name) + " has no case; ";
			continue;
		}
		std::vector<uint16_t> pixels(surface::push_page::kPixels);
		render(found->second().page.page(), surface::push_page::Pixels(pixels.data(), surface::push_page::kPixels));
		std::vector<uint8_t> const rgb = page_shot::rgbBytes(pixels);
		constexpr size_t kBand = 960 * 3 * 8;
		for (size_t band = 0; band < reference.bands.size(); band++) {
			if (page_shot::crc32(rgb.data() + band * kBand, kBand) != reference.bands[band]) {
				wrong += std::string(reference.name) + " at y " + std::to_string(band * 8) + "; ";
			}
		}
	}
	STRCMP_EQUAL("", wrong.c_str());
	LONGS_EQUAL(kCases.size(), kReferences.size());
}

TEST(PushExportPage, AnExportStartsAsTheKeySays) {
	Opened stopped;
	stopped.page.turn(0, 1, 1);
	stopped.page.lowerButton(1, 1);
	CHECK((stopped.page.take() == Command{Command::Kind::start, Tracks::songView, false}));
	CHECK_FALSE(stopped.page.take().has_value()); // once
	CHECK(stopped.page.working());

	Opened playing = kCases.at("06-stops-the-song")();
	playing.page.lowerButton(0, 1);
	CHECK((playing.page.take() == Command{Command::Kind::start, Tracks::arrangement, true}));
}

// Whatever refuses, there is no key, so neither button nor Master starts anything.
TEST(PushExportPage, WhatIsInTheWayStartsNothing) {
	for (char const* const name : {"07-working-out-the-room", "09-no-room", "10-no-room-at-all", "11-in-the-way-recording", "12-in-the-way-other-export",
	                               "13-nothing-to-export", "13b-no-song", "38-in-the-way-wav-take", "39-in-the-way-shared-folder", "40-in-the-way-loading"}) {
		Opened it = kCases.at(name)();
		CHECK_FALSE_TEXT(it.has(0), name);
		it.page.lowerButton(0, 5);
		it.page.lowerButton(1, 5);
		CHECK_FALSE_TEXT(it.page.take().has_value(), name);
		it.page.master(5);
		CHECK_TEXT((it.page.take() == Command{Command::Kind::close}), name);
	}
}

TEST(PushExportPage, MasterNeverStopsTheMusicByHabit) {
	LONGS_EQUAL(0, Opened().chosen());
	LONGS_EQUAL(0, kCases.at("08-may-not-fit")().chosen());
	for (char const* const name : {"06-stops-the-song", "19-canceled", "29-power-cut-notice", "20-done", "23-failed-full"}) {
		LONGS_EQUAL_TEXT(2, kCases.at(name)().chosen(), name);
	}
	LONGS_EQUAL(-1, working().chosen());
}

// It is put on EXPORT as the page opens or once the room is known, and by itself never after that.
TEST(PushExportPage, MasterMovesByItselfOnlyToClose) {
	Opened it = kCases.at("07-working-out-the-room")();
	LONGS_EQUAL(2, it.chosen());
	it.song = nightBus();
	it.see();
	LONGS_EQUAL(0, it.chosen());
	it.song.playing = true;
	it.see();
	LONGS_EQUAL(2, it.chosen());
	it.song.playing = false;
	it.see();
	LONGS_EQUAL(2, it.chosen());
	it.page.turnMaster(-1, 5);
	LONGS_EQUAL(0, it.chosen());
	it.song.recording = true;
	it.see();
	LONGS_EQUAL(2, it.chosen());
	it.song.recording = false;
	it.see();
	LONGS_EQUAL(2, it.chosen());
}

TEST(PushExportPage, ASongThatStopsPutsNoStartUnderTheHand) {
	Opened it = kCases.at("06-stops-the-song")(); // it played as the page opened
	it.song.playing = false;
	it.see();
	STRCMP_EQUAL("EXPORT", it.page.page().keys[0]->words.c_str());
	LONGS_EQUAL(2, it.chosen());
	// Nor while the room isn't known yet as it stops.
	Opened early = blockedBy([](Song& song, auto&) { song.playing = true; song.choices[0].cost.reset(); });
	early.song.playing = false;
	early.see();
	early.song = nightBus();
	early.see();
	LONGS_EQUAL(2, early.chosen());
}

TEST(PushExportPage, MasterMovesBetweenTheKeysThatAreThere) {
	Opened it(fourEngines());
	it.page.turnMaster(-1, 1);
	LONGS_EQUAL(1, it.chosen()); // LOOPS ONLY
	it.page.turnMaster(-1, 1.1);
	LONGS_EQUAL(1, it.chosen());
	it.page.master(2);
	CHECK_FALSE(it.page.take().has_value()); // it doesn't start
	STRCMP_EQUAL("NONE", it.page.page().cells[0].value.c_str());
	CHECK(it.has(0));
	LONGS_EQUAL(2, it.chosen());
}

// The hand that chose the page is still on Master.
TEST(PushExportPage, MasterDoesntTurnUntilItHasRestedOrIsLetGo) {
	Opened it;
	it.page.turnMaster(1, 0.1);
	it.page.turnMaster(1, 0.35);
	LONGS_EQUAL(0, it.chosen());
	it.page.turnMaster(1, 0.66);
	LONGS_EQUAL(2, it.chosen());
	Opened other;
	other.page.letGoOfMaster();
	other.page.turnMaster(1, 0.1);
	LONGS_EQUAL(2, other.chosen());
}

TEST(PushExportPage, KeysRestWhenWhatTheySayChangesUnderTheHand) {
	Opened it;
	it.page.see(it.song, it.job, 0.1);
	it.page.lowerButton(0, 0.39); // the page has just opened
	CHECK_FALSE(it.page.take().has_value());
	it.song.playing = true;
	it.page.see(it.song, it.job, 1);
	it.page.lowerButton(0, 1.39);
	it.page.lowerButton(7, 1.39);
	CHECK_FALSE(it.page.take().has_value());
	it.page.lowerButton(0, 1.41);
	CHECK(it.page.take().has_value());
	// A press on CANCEL as the export ends doesn't close the page unread.
	Opened end = working();
	end.isDone(1, 1, 1);
	end.page.lowerButton(7, end.now - 0.7);
	CHECK(end.page.isOpen());
}

TEST(PushExportPage, WhileItWorksOnlyCancelWorks) {
	Opened it = working();
	it.at(Step_::tracks, 1, 32, 0.1, std::nullopt);
	it.page.master(9);
	it.page.undo(9);
	it.page.turnMaster(1, 9);
	it.page.turn(0, 1, 9);
	it.page.lowerButton(0, 9);
	it.page.lowerButton(3, 9);
	CHECK_FALSE(it.page.leave());
	CHECK_FALSE(it.page.take().has_value());
	it.page.lowerButton(6, 9);
	CHECK((it.page.take() == Command{Command::Kind::cancel}));
	it.ends(Phase::canceling);
	CHECK_FALSE(it.has(2));
	it.ends(Phase::canceled);
	CHECK_FALSE(it.page.working());
	it.page.turn(0, 1, 20); // the notice goes
	STRCMP_EQUAL("INTO SHARED FOLDER", it.page.page().keys[0]->over.c_str());
}

// The last export's end isn't this one's.
TEST(PushExportPage, AnExportThatHasntBegunShowsTheFirstStep) {
	export_job::State job = idle();
	job.run = 3;
	job.phase = Phase::done;
	job.done = 1;
	Opened it(nightBus(), job);
	CHECK_FALSE(it.page.working());
	it.page.lowerButton(0, 1);
	it.see();
	CHECK(it.page.working());
	STRCMP_EQUAL("0 %", it.page.page().right.c_str());
	it.song.playing = true; // by MIDI clock, so nothing started
	it.see();
	it.page.refused(2);
	CHECK_FALSE(it.page.working());
	STRCMP_EQUAL("STOP AND EXPORT", it.page.page().keys[0]->words.c_str());
	LONGS_EQUAL(2, it.chosen());
}

// Whatever becomes of a start, the Push isn't held for good: no export began, and nobody said so.
TEST(PushExportPage, AStartThatYieldsNoExportGivesThePushBack) {
	Opened it;
	it.page.lowerButton(0, 1);
	it.page.see(it.song, it.job, 1);
	CHECK(it.page.working());
	it.page.see(it.song, it.job, 1 + ExportPage::kBeginSeconds - 0.1);
	CHECK(it.page.working());
	it.page.see(it.song, it.job, 1 + ExportPage::kBeginSeconds);
	CHECK_FALSE(it.page.working());
	CHECK(it.has(0)); // it can be tried again
	LONGS_EQUAL(2, it.chosen());
	// One that did begin is waited for, however long it takes.
	Opened begun = working();
	begun.page.see(begun.song, begun.job, 1000);
	CHECK(begun.page.working());
}

TEST(PushExportPage, OneUnderWayIsShownAsThePageOpens) {
	export_job::State job = idle();
	job.run = 1;
	job.phase = Phase::working;
	job.at = {.step = Step_::tracks, .at = 23, .of = 32};
	job.done = 0.31;
	Opened it(nightBus(), job);
	CHECK(it.page.working());
	STRCMP_EQUAL("31 %", it.page.page().right.c_str());
}

TEST(PushExportPage, TheEndStaysUntilItIsClosed) {
	Opened it = kCases.at("21-done-check")();
	for (int i = 0; i < 5; i++) {
		it.page.turnMaster(1, it.now);
	}
	STRCMP_EQUAL("3-5 OF 5. TURN MASTER FOR MORE", it.page.page().words[7].text.c_str());
	it.page.turnMaster(-9, it.now);
	STRCMP_EQUAL("1-3 OF 5. TURN MASTER FOR MORE", it.page.page().words[7].text.c_str());
	it.page.master(it.now);
	CHECK_FALSE(it.page.isOpen());
	CHECK((it.page.take() == Command{Command::Kind::close}));

	Opened failed = kCases.at("23-failed-full")();
	failed.page.lowerButton(0, failed.now);
	CHECK_FALSE(failed.page.take().has_value());
	CHECK(failed.has(0)); // the ready page again
	STRCMP_EQUAL("EXPORT NIGHT BUS", failed.page.page().title.c_str());
}

// The finished WAVs are there, and the lists aren't: neither exported as if all were well, nor failed with nothing kept.
TEST(PushExportPage, AnIncompleteExportSaysSo) {
	Opened it = finished("NIGHT BUS-20261231-143005 INCOMPLETE");
	it.job.incomplete = true;
	it.isDone(16, 30, 214, {{Kind::missing, "CLIPS.JSON, REPORT.TXT"}});
	Page const page = it.page.page();
	STRCMP_EQUAL("EXPORTED, BUT CHECK 1 THING", page.title.c_str());
	STRCMP_EQUAL("EXPORTS/NIGHT BUS-20261231-143005 INCOMPLETE", page.words[0].text.c_str());
	STRCMP_EQUAL("MISSING", page.words[1].text.c_str());
	STRCMP_EQUAL("CLIPS.JSON, REPORT.TXT: COULDN'T BE WRITTEN", page.words[2].text.c_str());
	// With no REPORT.TXT there, it isn't pointed to.
	CHECK(std::ranges::none_of(page.words, [](Words const& words) { return words.text.starts_with("THE FOLDER'S REPORT"); }));
}

TEST(PushExportPage, WhatWasCutOffIsToldOnce) {
	Opened it = kCases.at("29-power-cut-notice")();
	it.page.undo(2);
	CHECK_FALSE(it.page.isOpen());
	it.page.open(3);
	STRCMP_EQUAL("INTO SHARED FOLDER", it.page.page().keys[0]->over.c_str());
}

TEST(PushExportPage, ItsLights) {
	CHECK((Opened().page.lights() == std::array<uint8_t, 8>{122, 122, 0, 0, 0, 0, 123, 123}));
	CHECK((Opened(fourEngines()).page.lights() == std::array<uint8_t, 8>{0, 0, 0, 123, 123, 0, 122, 122}));
	CHECK((working().page.lights() == std::array<uint8_t, 8>{0, 0, 0, 0, 0, 0, 123, 123}));
	CHECK((kCases.at("23-failed-full")().page.lights() == std::array<uint8_t, 8>{123, 123, 0, 0, 0, 0, 122, 122}));
	CHECK((ExportPage().lights() == std::array<uint8_t, 8>{}));
}
