// The HDMI screen's help page (hdmi_help.h; docs/ux/hdmi-help-page.md): Shift + Setup on the Push, which page shows, and the
// kiosk's drawing of it against the design's pictures (docs/ux/hdmi-help-page/), made from docs/manual.md. That the words are the
// manual's is docs/ux/hdmi_help_test.py's to check.
#include "CppUTest/TestHarness.h"
#include "hdmi_help.h"
#include "hdmi_mix_page.h"
#include "hdmi_mix_page_cases.h"
#include "note_repeat.h"
#include "panel_peer.h"
#include "share_sync_request.h"
#include "surface_core.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace hdmi = surface::hdmi;
namespace help = surface::hdmi::help;
namespace page = surface::hdmi::mixpage;
namespace es = engine_status;
using front_panel::PanelPeer;
using front_panel::Verb;
using help::View;

namespace {
constexpr uint8_t kSetup = 30, kShift = 49, kRecord = 86, kMix = 112;

struct Push : surface::Core {
	using Core::Core;
	PanelPeer panel;
	surface::Output press(uint8_t cc) { return fromPush({0xB0, cc, 127}, panel); }
	surface::Output letGo(uint8_t cc) { return fromPush({0xB0, cc, 0}, panel); }
	void tap(uint8_t cc) {
		press(cc);
		letGo(cc);
	}
	void shiftSetup() {
		press(kShift);
		tap(kSetup);
		letGo(kShift);
	}
};
} // namespace

TEST_GROUP(HdmiHelpKeys){};

TEST(HdmiHelpKeys, ShiftAndSetupShowsItAndClosesItAndLeavesAllElse) {
	Push push;
	push.tap(kMix);
	unsigned const hints = share_sync_request::hints.load();
	push.press(kShift);
	push.press(kSetup);
	CHECK_FALSE(push.helpShown()); // on Setup's release, as its tap
	push.letGo(kSetup);
	CHECK_TRUE(push.helpShown());
	push.letGo(kShift);
	CHECK_TRUE(push.mixShown());
	CHECK_EQUAL(hints, share_sync_request::hints.load());
	CHECK(std::ranges::find(push.panel.verbs, Verb::command(command_path::ShiftUsed{})) != push.panel.verbs.end()); // no latch
	push.shiftSetup();
	CHECK_FALSE(push.helpShown());
	CHECK_TRUE(push.mixShown());
}

TEST(HdmiHelpKeys, SetupAloneAndItsCombosAreAsTheyWere) {
	Push push;
	push.tap(kMix);
	push.tap(kSetup);
	CHECK_FALSE(push.helpShown());
	CHECK_FALSE(push.mixShown());
	push.press(kShift); // The WAV take, with Shift down too: no help
	push.press(kSetup);
	CHECK_TRUE(push.press(kRecord).wavCombo);
	push.letGo(kRecord);
	push.letGo(kSetup);
	push.letGo(kShift);
	CHECK_FALSE(push.helpShown());
}

TEST(HdmiHelpKeys, APushThatIsGoneClosesIt) {
	Push push;
	push.shiftSetup();
	push.releaseAll(push.panel);
	CHECK_FALSE(push.helpShown());
}

TEST_GROUP(HdmiHelpView){};

TEST(HdmiHelpView, ItIsTheOpenViewsOrPages) {
	Push push;
	push.enableDevicePage(true);
	es::Status status{};
	status.song = true;
	status.rootView = es::RootView::clip;
	CHECK(help::viewOf(push, status) == View::none); // closed
	push.shiftSetup();
	CHECK(help::viewOf(push, status) == View::clip);
	status.rootView = es::RootView::song;
	CHECK(help::viewOf(push, status) == View::song);
	status.rootView = es::RootView::arranger;
	CHECK(help::viewOf(push, status) == View::arranger);
	status.rootView = es::RootView::automation;
	CHECK(help::viewOf(push, status) == View::automation);
	status.rootView = es::RootView::other;
	CHECK(help::viewOf(push, status) == View::any);
	push.tap(kMix);
	CHECK(help::viewOf(push, status) == View::mix);
	status.menu = true; // over any page: the Master knob is the menu's
	CHECK(help::viewOf(push, status) == View::menu);
	status.menu = false;
	push.device(0, 4, 0, false, 2, 7);
	push.song(true, true, false);
	push.tap(110); // Device
	CHECK(help::viewOf(push, status) == View::device);
	push.tap(108); // SONG, the seventh key above the display
	CHECK(help::viewOf(push, status) == View::songPage);
	push.press(kShift);
	push.tap(35); // Convert
	push.letGo(kShift);
	CHECK(help::viewOf(push, status) == View::haze);
}

TEST(HdmiHelpView, NoteViewIsNoteRepeats) {
	struct Firmware : note_repeat::Port {
		note_repeat::Moment moment{.noteView = true, .mayRepeat = true, .playing = true, .tick = 0, .ticksPerQuarter = 96, .recording = false};
		note_repeat::Moment now() override { return moment; }
		bool isPressed(front_panel::Pad) override { return false; }
		bool play(front_panel::Pad, int) override { return true; }
		void endNotes() override {}
	} firmware;
	note_repeat::Repeater repeater;
	Push push{&repeater};
	repeater.run(firmware);
	push.shiftSetup();
	CHECK(help::viewOf(push, es::Status{}) == View::note);
}

TEST(HdmiHelpView, EachHasAPageAndNothingElseDoes) {
	POINTERS_EQUAL(nullptr, help::pageOf(View::none));
	for (int n = 1; n <= int(View::menu); n++) {
		CHECK(help::pageOf(View(n)) != nullptr);
	}
	POINTERS_EQUAL(nullptr, help::pageOf(View(int(View::menu) + 1))); // whatever stands in the shared memory
	STRCMP_EQUAL("ANYWHERE", help::pageOf(View::any)->title);
	STRCMP_EQUAL("CLIP VIEW", help::pageOf(View::clip)->title);
	STRCMP_EQUAL("MENU OR BROWSER", help::pageOf(View::menu)->title);
}

// --- The drawing ---
namespace {
struct Reference {
	char const* name;
	uint32_t bands[1080 / 8];
};
Reference const kReferences[] = {
#include "hdmi_help_reference.inc"
};

/// zlib's CRC-32 of 8 rows' RGB bytes, as the reference's checksums are made.
uint32_t band(std::vector<uint32_t> const& px, int b) {
	uint32_t crc = ~0u;
	for (size_t i = size_t(b) * 8 * 1920; i < size_t(b + 1) * 8 * 1920; i++) {
		for (int const shift : {16, 8, 0}) {
			crc ^= (px[i] >> shift) & 0xFF;
			for (int k = 0; k < 8; k++) {
				crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
			}
		}
	}
	return ~crc;
}

struct Screen {
	std::vector<uint32_t> px = std::vector<uint32_t>(size_t(page::kWidth) * page::kHeight);
	page::Painter painter;
	std::vector<hdmi::Rect> draw(page::View const& view) { return painter.draw(view, {}, px); }
};
std::vector<uint32_t> fresh(page::View const& view) {
	Screen screen;
	screen.draw(view);
	return screen.px;
}
page::View helping(char const* state, View view) {
	page::View v = page::cases::straight(state).view;
	v.help = view;
	return v;
}
int pixels(std::vector<hdmi::Rect> const& rects) {
	int n = 0;
	for (hdmi::Rect const& r : rects) {
		n += r.width * r.height;
	}
	return n;
}
} // namespace

TEST_GROUP(HdmiHelpDrawing){};

TEST(HdmiHelpDrawing, EachPageIsTheDesignsPicture) {
	int view = 1;
	for (Reference const& r : kReferences) {
		std::string const name = r.name;
		page::View v = helping("normal", name.starts_with("clip") ? View::clip : View(view));
		if (name == "clip-full") {
			v = helping("recording-long-names", View::clip);
			v.mode = "SESSION - 32 TRACKS";
			v.selected = "FIELD R128";
			v.position = "1070.1";
			v.places = 32;
		}
		else if (name == "clip-popup") {
			v.banner = page::Banner{"FILTER FREQ: 32", 10};
		}
		view++;
		std::vector<uint32_t> const px = fresh(v);
		for (int b = 0; b < 1080 / 8; b++) {
			CHECK_EQUAL_TEXT(r.bands[b], band(px, b), (name + " y" + std::to_string(b * 8)).c_str());
		}
	}
	CHECK_EQUAL(int(View::menu) + 2, view - 1);
}

// What it costs (ADR 0007): the page is drawn and sent once, when it opens or the view changes. While it shows, the tracks'
// meters, which are most of what the kiosk sends while the song plays, aren't drawn at all, whatever they do; a popup sends the
// title's place alone.
TEST(HdmiHelpDrawing, WhileItShowsTheTracksCostNothing) {
	Screen screen;
	page::View v = page::cases::straight("tracks-32").view;
	screen.draw(v);
	v.help = View::clip;
	std::vector<hdmi::Rect> rects = screen.draw(v);
	CHECK_EQUAL(1, rects.size());
	CHECK((rects[0] == hdmi::Rect{0, 162, 1920, 918}));
	CHECK(screen.px == fresh(v));
	for (page::Strip& strip : v.strips) {
		strip.level = -3;
		strip.peak = -2;
		strip.name = "ANOTHER";
	}
	v.places = 12; // tracks come and go
	CHECK(screen.draw(v).empty());
	v.position = "13.1";
	CHECK_EQUAL(1, screen.draw(v).size()); // the header goes on
	v.banner = page::Banner{"FILTER FREQ: 32", 10};
	CHECK_EQUAL(1872 * 92, pixels(screen.draw(v)));
	CHECK(screen.px == fresh(v));
	v.banner.reset();
	CHECK_EQUAL(1872 * 92, pixels(screen.draw(v)));
	CHECK(screen.px == fresh(v));
	v.help = View::mix;
	screen.draw(v);
	CHECK(screen.px == fresh(v));
	v.help = View::none;
	screen.draw(v);
	CHECK(screen.px == fresh(v));
}

// Over and after the other states: the panel, a popup over the tracks, no song.
TEST(HdmiHelpDrawing, ItComesAndGoesOverEveryState) {
	Screen screen;
	for (char const* state : {"normal", "popup", "no-song", "menu", "tracks-48", "no-song-menu", "clipping"}) {
		page::View v = page::cases::straight(state).view;
		screen.draw(v);
		v.help = View::song;
		v.panel = false; // as the model has it
		screen.draw(v);
		CHECK_TEXT(screen.px == fresh(v), state);
		v = page::cases::straight(state).view;
		screen.draw(v);
		CHECK_TEXT(screen.px == fresh(v), state);
	}
}

TEST_GROUP(HdmiHelpModel){};

TEST(HdmiHelpModel, ItIsTheEnginesWordAndKeepsThePanelAway) {
	page::Model model(std::string("1a2b3c4d")); // with the start screen, which it ends
	hdmi::MirrorSnapshot s;
	s.heartbeat = 1;
	s.dashboards = 1;
	s.dashboard.statusRead = true;
	s.dashboard.status.song = s.dashboard.status.menu = true;
	s.dashboard.help = View::menu;
	page::View v = model.update(s, true, 5, 0);
	CHECK(v.help == View::menu);
	CHECK_FALSE(v.panel);
	CHECK_FALSE(v.start.has_value());
	s.dashboard.help = View::none;
	v = model.update(s, true, 5, 0.1);
	CHECK(v.help == View::none);
	CHECK_TRUE(v.panel);
	s.dashboard.help = View(200); // no view
	CHECK(model.update(s, true, 5, 0.2).help == View::none);
	s.dashboard.help = View::clip;
	CHECK(model.update(s, false, 5, 0.3).help == View::none); // no engine: the screen says that
}
