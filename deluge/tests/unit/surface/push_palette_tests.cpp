// The Push 2's own colors over several runs of DeluQ (push_palette.h, Dex 1ju3sf73): the surface core on a pretend
// Push 2 that outlives a run (pretend_push.h). When DeluQ stops, the Push 2 has its factory colors back, even if the
// run before was killed. No firmware, no waiting.
#include "CppUTest/TestHarness.h"
#include "panel_peer.h"
#include "pretend_push.h"
#include "surface_core.h"
#include <deque>
#include <optional>
#include <string>

namespace {
using pretend::Bytes;
using pretend::Push;
using surface::Core;
using surface::PushPalette;

/// A run of DeluQ on the Push 2: every message goes to it and every answer comes back at once, up to `answers` of them.
class Run {
public:
	explicit Run(Push& push, std::optional<PushPalette::Colors> factory = std::nullopt)
	    : core(nullptr, factory), push_(push) {}
	/// The port opened: the start, and what follows from the Push 2's answers. `answers`: how many of them come.
	void open(int answers = 1000) { play(core.start({}), answers); }
	/// The clean stop.
	void stop() { play(core.stop(panel_), 0); }
	/// The Push 2 unplugged: what the core sends then reaches nobody.
	void unplugged() { core.stop(panel_); }

	Core core;

private:
	void play(surface::Output const& first, int answers) {
		std::deque<surface::Output> waiting{first};
		while (!waiting.empty()) {
			auto const out = waiting.front();
			waiting.pop_front();
			for (auto const& m : out.toPush) {
				push_.message(m.status, m.data1, m.data2);
			}
			for (auto const& m : out.sysexToPush) {
				if (Bytes const reply = push_.sysex(m); !reply.empty() && answers-- > 0) {
					waiting.push_back(core.fromPushSysex(reply));
				}
			}
		}
	}
	Push& push_;
	front_panel::PanelPeer panel_;
};
} // namespace

TEST_GROUP(PushPalette){};

TEST(PushPalette, ACleanRunLeavesThePushItsFactoryColorsAndDark) {
	Push push;
	Run run(push);
	run.open();
	CHECK_FALSE(push.factoryColors()); // DeluQ's, while it runs
	run.stop();
	CHECK(push.factoryColors());
	CHECK(push.dark());
}

// The run before was killed, so the Push 2 holds DeluQ's colors; it is switched off and on while DeluQ runs, and comes
// back with its own. The new port is read afresh, and the stop puts them back.
TEST(PushPalette, SwitchedOffAndOnDuringARunAfterAKilledOneItGetsItsOwnColorsBack) {
	Push push;
	Run(push).open(); // killed: no stop
	Run run(push);
	run.open();
	run.unplugged();
	push.powerCycle();
	run.open();
	run.stop();
	CHECK(push.factoryColors());
}

// What a run read from a Push 2 with nothing of DeluQ's in it is the copy to keep: after a killed run, the next one,
// given the copy, puts the factory colors back.
TEST(PushPalette, AfterAKilledRunTheKeptCopyBringsTheFactoryColorsBack) {
	Push push;
	Run first(push);
	first.open();
	auto const kept = first.core.palette().factory(); // killed: no stop
	CHECK(kept.has_value());
	Run next(push, kept);
	next.open();
	CHECK_EQUAL(63, next.core.palette().delugeEntriesRead());
	next.stop();
	CHECK(push.factoryColors());
}

// The same if the next run is stopped before it has read the palette: at once (before its start), or part way.
TEST(PushPalette, AStopBeforeThePaletteIsReadStillBringsTheFactoryColorsBack) {
	for (int answers : {-1, 0, 1, 30, 62}) {
		Push push;
		Run first(push);
		first.open();
		auto const kept = first.core.palette().factory();
		Run next(push, kept);
		if (answers >= 0) {
			next.open(answers);
		}
		next.stop();
		CHECK_TEXT(push.factoryColors(), std::to_string(answers).c_str());
	}
}

// With no copy, a Push 2 that a killed run left all DeluQ's colors in teaches DeluQ nothing: there is no copy to keep,
// however many clean runs follow. Switched off and on with DeluQ stopped, it does, and from then on it gets them back.
TEST(PushPalette, OnlyAPowerCycleTeachesTheColorsOnceAKilledRunHasLeftDeluQs) {
	Push push;
	Run(push).open(); // killed
	for (int i = 0; i < 3; i++) {
		Run run(push);
		run.open();
		CHECK_FALSE(run.core.palette().factory().has_value());
		run.stop();
		CHECK_FALSE(push.factoryColors());
	}
	push.powerCycle();
	Run run(push);
	run.open();
	CHECK(run.core.palette().factory().has_value());
	run.stop();
	CHECK(push.factoryColors());
}

// The cable alone out and back: the Push 2 kept DeluQ's colors, and the copy read first in this run is the one put back.
TEST(PushPalette, UnpluggedAndPluggedBackWithDeluQsColorsKeptItGetsItsOwnBack) {
	Push push;
	Run run(push);
	run.open();
	run.unplugged();
	run.open();
	run.stop();
	CHECK(push.factoryColors());
}

// Even one entry left of DeluQ's colors, wherever it is, and the read is not the copy to keep.
TEST(PushPalette, AReadWithOneOfDeluQsColorsAnywhereIsNotTheFactorys) {
	for (int left = 1; left <= 63; left++) {
		Push push;
		Bytes set{0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, uint8_t(left)};
		auto const c = surface::mapping::delugeEntryColor(uint8_t(left));
		for (uint8_t const level : {c.r, c.g, c.b, uint8_t(2)}) {
			set.insert(set.end(), {uint8_t(level & 0x7F), uint8_t(level >> 7)});
		}
		set.push_back(0xF7);
		push.sysex(set);
		Run run(push);
		run.open();
		CHECK_EQUAL(1, run.core.palette().delugeEntriesRead());
		CHECK_FALSE(run.core.palette().factory().has_value());
	}
}

// A copy that holds one of DeluQ's colors (a file someone edited) is not used.
TEST(PushPalette, ACopyWithOneOfDeluQsColorsIsNotTaken) {
	PushPalette::Colors colors = pretend::kFactory;
	CHECK(PushPalette(colors).factory().has_value());
	colors[47] = {255, 0, 0, 84}; // entry 48: 16 * 3, the brightest red (surface_mapping.h)
	CHECK_FALSE(PushPalette(colors).factory().has_value());
}

// With no copy, two reads part DeluQ's: what is put back is the one with fewer of its colors.
TEST(PushPalette, WithNoCopyTheReadWithTheFewestOfDeluQsColorsIsPutBack) {
	Push push;
	Run(push).open(); // killed
	PushPalette::Messages restore;
	PushPalette(pretend::kFactory).stop(restore);
	for (int i = 0; i < 40; i++) { // a restore cut short: entries 1 to 40 the factory's, 41 to 63 DeluQ's
		push.sysex(restore[size_t(i)]);
	}
	Run run(push);
	run.open();
	CHECK_EQUAL(23, run.core.palette().delugeEntriesRead());
	run.unplugged();
	run.open(); // plugged back with all of DeluQ's
	run.stop();
	for (int i = 1; i <= 40; i++) {
		CHECK(push.entry(i) == pretend::kFactory[size_t(i - 1)]);
	}
}
