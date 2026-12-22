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
	CHECK((panel.verbs == Verbs{Verb::press(kLoad), Verb::release(kLoad)}));
}

TEST(ShareCombo, BrowseAloneIsALoad) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	CHECK_EQUAL(0, asks());
	CHECK((panel.verbs == Verbs{Verb::press(kLoad), Verb::release(kLoad)}));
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
