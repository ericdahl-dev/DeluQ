// The export page in the surface core (surface_core.h; docs/ux/push-export-page.md): its two ways in, what its controls ask of the
// engine as commands, what is held while it is open and while an export works, and New's release.
// Push 2 doc, MIDI Implementation Chart: CC 87 New, CC 86 Record, CC 85 Play, CC 119 Undo, CC 51 Session, CC 20 to 27 the
// buttons below the display, CC 102 to 109 those above it, CC 28 Master's button, note 36 the first pad.
#include "CppUTest/TestHarness.h"
#include "panel_peer.h"
#include "surface_core.h"
#include <algorithm>
#include <vector>

using front_panel::Button;
using front_panel::PanelPeer;
using front_panel::Verb;
using surface::Core;
using command_path::ExportPage;
namespace export_page = surface::export_page;

namespace {
constexpr uint8_t kNew = 87, kRecord = 86, kPlay = 85, kUndo = 119, kSession = 51, kLower = 20, kMaster = 28;
Button const kSave{6, 3}, kRecordButton{8, 2}, kPlayButton{8, 3};

Verb asked(ExportPage::What what, export_page::Tracks tracks = export_page::Tracks::arrangement, bool stops = false) {
	return Verb::command(ExportPage{.what = what, .tracks = uint8_t(tracks), .stopsTheSong = stops});
}

export_page::Song song(bool playing = false) {
	export_page::Cost const cost{{20'000'000, 40'000'000}, 60};
	return {.loaded = true,
	        .name = "Night Bus",
	        .playing = playing,
	        .clips = 4,
	        .choices = {{export_page::Tracks::songView, 16, 32, cost}, {export_page::Tracks::none, 0, 0, cost}}};
}
export_job::State room() {
	export_job::State job;
	job.spare = 500'000'000;
	return job;
}

struct Played {
	Core core;
	PanelPeer panel;
	export_job::State job = room();
	export_page::Song now = song();
	uint32_t refused = 0;
	double at = 10;

	explicit Played(bool can = true) {
		core.at(at);
		see(can);
	}
	void see(bool can = true) { core.exportSeen(can, true, now, job, refused, panel); }
	void press(uint8_t cc) { core.fromPush({0xB0, cc, 127}, panel); }
	void release(uint8_t cc) { core.fromPush({0xB0, cc, 0}, panel); }
	void tap(uint8_t cc) {
		press(cc);
		release(cc);
	}
	void later(double seconds) {
		at += seconds;
		core.at(at);
		core.tick(at, panel);
	}
	/// New held, Record tapped, New let go, and the keys' 0.4 s past.
	void open() {
		press(kNew);
		tap(kRecord);
		later(1);
		release(kNew);
		see();
		later(1);
		panel.verbs.clear();
	}
	bool sent(Verb const& verb) const { return std::ranges::find(panel.verbs, verb) != panel.verbs.end(); }
	int commands() const {
		return int(std::ranges::count_if(panel.verbs, [](Verb const& verb) { return verb.kind == Verb::Kind::command; }));
	}
};
} // namespace

TEST_GROUP(PushExportCore){};

TEST(PushExportCore, NewAndRecordOpenThePageAndRecordNeverReachesTheDeluge) {
	Played played;
	played.press(kNew);
	played.tap(kRecord);
	CHECK(played.sent(asked(ExportPage::What::open, export_page::Tracks::arrangement)));
	CHECK(!played.core.exportPage().isOpen()); // not before the engine has answered, with the song's choices
	played.see();
	CHECK(played.core.exportPage().isOpen());
	CHECK(!played.sent(Verb::press(kRecordButton)));
	CHECK(!played.sent(Verb::release(kRecordButton)));
}

// Within half a second of its press the firmware takes New's release for a tap, and opens its save screen.
TEST(PushExportCore, NewsReleaseWaitsUntilItIsNoTap) {
	Played played;
	played.press(kNew);
	CHECK(played.sent(Verb::press(kSave)));
	played.tap(kRecord);
	played.later(0.1);
	played.release(kNew);
	CHECK(!played.sent(Verb::release(kSave)));
	played.later(0.4); // 0.5 s after the press
	CHECK(!played.sent(Verb::release(kSave)));
	played.later(0.15);
	CHECK(played.sent(Verb::release(kSave)));
}

TEST(PushExportCore, WithoutAnExporterRecordIsRecord) {
	Played played(false);
	played.press(kNew);
	played.tap(kRecord);
	CHECK(!played.core.exportPage().isOpen());
	CHECK(played.sent(Verb::press(kRecordButton)));
	LONGS_EQUAL(0, played.commands());
}

TEST(PushExportCore, TheFirstKeyStartsWithTheChoiceAndWhatItSaid) {
	Played played;
	played.open();
	played.tap(kLower);
	CHECK(played.sent(asked(ExportPage::What::start, export_page::Tracks::songView, false)));
	CHECK(played.core.exportPage().working());
}

TEST(PushExportCore, WhileTheSongPlaysTheKeySaysThatItStopsAndMasterIsOnClose) {
	Played played;
	played.now = song(true);
	played.see();
	played.open();
	played.tap(kMaster); // by habit: CLOSE
	CHECK(!played.core.exportPage().isOpen());
	CHECK(played.sent(asked(ExportPage::What::close, export_page::Tracks::none)));
	LONGS_EQUAL(1, played.commands());
	played.open();
	played.tap(kLower);
	CHECK(played.sent(asked(ExportPage::What::start, export_page::Tracks::songView, true)));
}

// The engine counts each start that yielded no export: the page goes back to ready, and the Push isn't held for nothing.
TEST(PushExportCore, AStartTheEngineRefusedGivesThePushBack) {
	Played played;
	played.open();
	played.tap(kLower);
	CHECK(played.core.exportPage().working());
	played.refused = 1;
	played.see();
	CHECK(!played.core.exportPage().working());
	CHECK(played.core.exportPage().isOpen());
}

TEST(PushExportCore, WhileItWorksOnlyCancelDoesAnything) {
	Played played;
	played.open();
	played.tap(kLower);
	played.job.phase = export_job::Phase::working;
	played.job.run = 1;
	played.see();
	played.later(1);
	played.panel.verbs.clear();
	for (uint8_t const cc : {kPlay, kUndo, kSession, kMaster, kNew, kRecord, uint8_t(kLower + 3)}) {
		played.tap(cc);
	}
	played.core.fromPush({0x90, 36, 100}, played.panel); // a pad
	played.core.fromPush({0x80, 36, 0}, played.panel);
	LONGS_EQUAL(0, played.panel.verbs.size());
	CHECK(played.core.exportPage().working());
	played.tap(kLower + 7);
	CHECK(played.sent(asked(ExportPage::What::cancel, export_page::Tracks::none)));
	LONGS_EQUAL(1, played.panel.verbs.size());
}

TEST(PushExportCore, ThePadsDontPlayAndPlayIsPlayWhileItIsOpen) {
	Played played;
	played.open();
	played.core.fromPush({0x90, 36, 100}, played.panel);
	played.core.fromPush({0x80, 36, 0}, played.panel);
	LONGS_EQUAL(0, played.panel.verbs.size());
	played.tap(kPlay);
	CHECK(played.sent(Verb::press(kPlayButton)));
	CHECK(played.core.exportPage().isOpen());
}

TEST(PushExportCore, AViewButtonClosesItAndDoesWhatItDoes) {
	Played played;
	played.open();
	played.press(kSession);
	CHECK(!played.core.exportPage().isOpen());
	CHECK(played.sent(asked(ExportPage::What::close, export_page::Tracks::none)));
	CHECK(played.panel.verbs.size() >= 2); // and Session's own press
}

TEST(PushExportCore, UndoClosesItAndUndoesNothing) {
	Played played;
	played.open();
	played.tap(kUndo);
	CHECK(!played.core.exportPage().isOpen());
	LONGS_EQUAL(1, played.panel.verbs.size());
	CHECK(played.sent(asked(ExportPage::What::close, export_page::Tracks::none)));
}

// Unplugged with New held, its release never comes: Record is Record then, for the next Push and until New is held again.
TEST(PushExportCore, RecordIsRecordAfterThePushWasUnpluggedWithNewHeld) {
	for (bool const opened : {false, true}) {
		Played played;
		played.press(kNew);
		if (opened) { // and New let go before its time, so that its release waits
			played.tap(kRecord);
			played.release(kNew);
			played.see();
			played.later(0.5);
			played.tap(kUndo); // closed
		}
		played.core.releaseAll(played.panel);
		played.panel.verbs.clear();
		played.later(5);
		LONGS_EQUAL(0, played.panel.verbs.size()); // it was let go with the rest
		played.tap(kRecord);
		CHECK(played.sent(Verb::press(kRecordButton)));
		CHECK(played.sent(Verb::release(kRecordButton)));
		LONGS_EQUAL(0, played.commands());
		played.open(); // and the way in works as before
		CHECK(played.core.exportPage().isOpen());
	}
}

// The load question comes up while New is held, and New is let go under it.
TEST(PushExportCore, RecordIsRecordAfterNewWasLetGoUnderTheLoadQuestion) {
	Played played;
	played.press(kNew);
	played.core.loadQuestion(true, 0, false);
	played.later(1);
	played.release(kNew);
	CHECK(played.sent(Verb::release(kSave)));
	played.core.loadQuestion(false, 0, false);
	played.panel.verbs.clear();
	played.tap(kRecord);
	CHECK(played.sent(Verb::press(kRecordButton)));
	LONGS_EQUAL(0, played.commands());
}

// The question comes up just after New and Record: New's release still waits until it is no tap, and Record's is the page's.
TEST(PushExportCore, TheWayInsReleasesAreItsOwnUnderTheLoadQuestionToo) {
	Played played;
	played.press(kNew);
	played.press(kRecord);
	played.core.loadQuestion(true, 0, false);
	played.later(0.1);
	played.release(kRecord);
	played.release(kNew);
	CHECK(!played.sent(Verb::release(kRecordButton)));
	CHECK(!played.sent(Verb::release(kSave)));
	played.later(0.6);
	CHECK(played.sent(Verb::release(kSave)));
}

// Its keys' lights: the pair of the key Master would press bright, the others' dim, and none where there is no key.
TEST(PushExportCore, TheLowerButtonsAreLitAsThePagesKeys) {
	Played played;
	played.press(kNew);
	played.tap(kRecord);
	played.see();
	auto const lights = played.core.exportPage().lights();
	LONGS_EQUAL(122, lights[0]);
	LONGS_EQUAL(0, lights[2]);
	LONGS_EQUAL(123, lights[7]);
}
