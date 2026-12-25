// The share sync's combo on the Push 2 (Dex xdxkitf0, the UI Designer's): Setup held, then Browse, asks the engine for a
// sync (share_sync_request.h), and the Browse press and its release are the host's: no LOAD reaches the firmware.
// Browse first, then Setup, is a LOAD as always. Setup tapped alone asks for the combo's hint popup.
// Push 2 doc, MIDI Implementation Chart: CC 30 is Setup, CC 111 Browse; a press is value 127, a release 0.
#include "CppUTest/TestHarness.h"
#include "panel_peer.h"
#include "share_sync_request.h"
#include "surface_core.h"
#include <vector>

using front_panel::Button;
using front_panel::PanelPeer;
using front_panel::Verb;
using surface::Core;

namespace {
using Verbs = std::vector<Verb>;
constexpr uint8_t kSetup = 30;
constexpr uint8_t kBrowse = 111;
Button const kLoad{6, 1}; // definitions_cxx.hpp: LOAD
} // namespace

TEST_GROUP(ShareCombo) {
	unsigned asksBefore = 0;
	unsigned hintsBefore = 0;
	void setup() override {
		share_sync_request::take();
		share_sync_request::takeHint();
		asksBefore = share_sync_request::asks.load();
		hintsBefore = share_sync_request::hints.load();
	}
	unsigned asks() const { return share_sync_request::asks.load() - asksBefore; }
	unsigned hints() const { return share_sync_request::hints.load() - hintsBefore; }
};

TEST(ShareCombo, SetupHeldThenBrowseAsksForOneSyncAndNoLoad) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	core.fromPush({0xB0, kSetup, 0}, panel);
	CHECK_EQUAL(1, asks());
	CHECK(share_sync_request::take());
	CHECK(panel.verbs.empty()); // neither Browse's press nor its release
	CHECK_EQUAL(0, hints());    // a combo was used: no hint
}

TEST(ShareCombo, BrowseThenSetupIsALoadAndNoSync) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	core.fromPush({0xB0, kSetup, 0}, panel);
	CHECK_EQUAL(0, asks());
	CHECK((panel.verbs == Verbs{Verb::press(kLoad), Verb::command(command_path::BrowseTrack{}), Verb::release(kLoad)}));
	CHECK_EQUAL(0, hints()); // Setup wasn't tapped alone: Browse was held through it, as Record held first
}

TEST(ShareCombo, BrowseAloneIsALoad) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	CHECK_EQUAL(0, asks());
	CHECK((panel.verbs == Verbs{Verb::press(kLoad), Verb::command(command_path::BrowseTrack{}), Verb::release(kLoad)}));
}

// Setup released before Browse: Browse's release still isn't the firmware's (its press never was).
TEST(ShareCombo, BrowsesReleaseAfterSetupsIsStillTheHosts) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kSetup, 0}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	CHECK_EQUAL(1, asks());
	CHECK(panel.verbs.empty());
}

TEST(ShareCombo, SetupTappedAloneAsksForTheHint) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.fromPush({0xB0, kSetup, 0}, panel);
	CHECK_EQUAL(1, hints());
	CHECK_EQUAL(0, asks());
	CHECK(panel.verbs.empty());
}

// Two presses of Browse with Setup held: two asks, which the engine takes as one while a sync runs.
TEST(ShareCombo, EachBrowseWithSetupHeldAsks) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	for (int i = 0; i < 2; i++) {
		core.fromPush({0xB0, kBrowse, 127}, panel);
		core.fromPush({0xB0, kBrowse, 0}, panel);
	}
	CHECK_EQUAL(2, asks());
	CHECK(panel.verbs.empty());
}

// The Push 2 gone with Setup held: plugged back, Browse is a LOAD again.
TEST(ShareCombo, APush2GoneForgetsSetupHeld) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.releaseAll(panel);
	core.fromPush({0xB0, kBrowse, 127}, panel);
	CHECK_EQUAL(0, asks());
	CHECK((panel.verbs == Verbs{Verb::press(kLoad)}));
}

// Setup is one modifier for both of its combos (docs/ux/master-record.md section 2, share_sync_request.h): Setup + Record
// is the WAV take's, Setup + Browse the share sync's, and Setup tapped with neither shows the hint naming both.
TEST_GROUP(SetupCombos) {
	unsigned asksBefore = 0;
	unsigned hintsBefore = 0;
	void setup() override {
		share_sync_request::take();
		share_sync_request::takeHint();
		asksBefore = share_sync_request::asks.load();
		hintsBefore = share_sync_request::hints.load();
	}
	unsigned asks() const { return share_sync_request::asks.load() - asksBefore; }
	unsigned hints() const { return share_sync_request::hints.load() - hintsBefore; }
};

namespace {
constexpr uint8_t kRecord = 86;
constexpr uint8_t kMix = 112;
Button const kDelugeRecord{8, 2}; // definitions_cxx.hpp: RECORD
} // namespace

TEST(SetupCombos, SetupAndRecordIsATakeAndNoHintNoSync) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	CHECK(core.fromPush({0xB0, kRecord, 127}, panel).wavCombo);
	core.fromPush({0xB0, kRecord, 0}, panel);
	core.fromPush({0xB0, kSetup, 0}, panel);
	CHECK_EQUAL(0, hints());
	CHECK_EQUAL(0, asks());
	CHECK(panel.verbs.empty());
}

// Both combos in one hold of Setup: a sync and a take, the Deluge sees nothing, and no hint at the release.
TEST(SetupCombos, BothCombosInOneHold) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	CHECK_FALSE(core.fromPush({0xB0, kBrowse, 127}, panel).wavCombo);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	CHECK(core.fromPush({0xB0, kRecord, 127}, panel).wavCombo);
	core.fromPush({0xB0, kRecord, 0}, panel);
	CHECK_FALSE(core.fromPush({0xB0, kSetup, 0}, panel).wavCombo);
	CHECK_EQUAL(1, asks());
	CHECK_EQUAL(0, hints());
	CHECK(panel.verbs.empty());
}

// Setup tapped alone with the Mix page shown: the hint, and the Mix page left (Setup is a view button), on its release.
TEST(SetupCombos, SetupTappedAloneShowsTheHintAndLeavesMix) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kMix, 127}, panel);
	core.fromPush({0xB0, kMix, 0}, panel);
	core.fromPush({0xB0, kSetup, 127}, panel);
	CHECK(core.mixShown());
	CHECK_EQUAL(0, hints());
	core.fromPush({0xB0, kSetup, 0}, panel);
	CHECK_FALSE(core.mixShown());
	CHECK_EQUAL(1, hints());
	CHECK(panel.verbs.empty());
}

// Setup + Browse with the Mix page shown: the sync, and the Mix page stays.
TEST(SetupCombos, SetupAndBrowseLeavesMixShown) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kMix, 127}, panel);
	core.fromPush({0xB0, kMix, 0}, panel);
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	core.fromPush({0xB0, kSetup, 0}, panel);
	CHECK(core.mixShown());
	CHECK_EQUAL(1, asks());
	CHECK_EQUAL(0, hints());
}

// Without Setup, Record and Browse are the Deluge's RECORD and LOAD.
TEST(SetupCombos, RecordAndBrowseAloneAreTheDelugesOwn) {
	Core core;
	PanelPeer panel;
	CHECK_FALSE(core.fromPush({0xB0, kRecord, 127}, panel).wavCombo);
	core.fromPush({0xB0, kRecord, 0}, panel);
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	CHECK((panel.verbs
	       == Verbs{Verb::press(kDelugeRecord), Verb::release(kDelugeRecord), Verb::press(kLoad), Verb::command(command_path::BrowseTrack{}), Verb::release(kLoad)}));
	CHECK_EQUAL(0, asks());
	CHECK_EQUAL(0, hints());
}

// A Push replug (start()) forgets Setup held for Browse as well as Record.
TEST(SetupCombos, AReplugForgetsSetupHeldForBrowse) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kSetup, 127}, panel);
	core.start(front_panel::Mirror{});
	core.fromPush({0xB0, kBrowse, 127}, panel);
	CHECK_EQUAL(0, asks());
	CHECK((panel.verbs == Verbs{Verb::press(kLoad)}));
}
