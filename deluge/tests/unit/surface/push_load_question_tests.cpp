// The load question on the Push 2 (docs/ux/push-everyday.md, section 5): its keys, Master and lights in the core
// (surface_core.h), and its display (push_load_question.h) against the design's pictures, pixel for pixel.
// Push 2 doc, MIDI Implementation Chart: CC 20 to 27 are the buttons below the display, CC 28 Master's, CC 79 its encoder
// (two's complement steps), note 8 its touch, CC 119 Undo, CC 111 Browse; a press is value 127, a release 0.
#include "CppUTest/TestHarness.h"
#include "page_shot.h"
#include "panel_peer.h"
#include "push_load_question.h"
#include "push_pictures.h"
#include "surface_core.h"
#include "surface_mapping.h"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

using front_panel::Button;
using front_panel::PanelPeer;
using front_panel::Verb;
using surface::Core;
using surface::Output;
namespace load_view = surface::load_view;

namespace {
using Verbs = std::vector<Verb>;
constexpr uint8_t kMaster = 28, kMasterEncoder = 79, kMasterTouch = 8, kUndo = 119, kBrowse = 111, kLower = 20;
Button const kSelect{4, 3}; // definitions_cxx.hpp: SELECT_ENC
int const kDetent = Core::kMasterStepsAChoice;

Verb answer(int choice) {
	return Verb::command(command_path::AnswerLoad{.choice = uint8_t(choice)});
}

/// A core with the question just asked, at time 10.
struct Asked {
	Core core;
	PanelPeer panel;
	explicit Asked(int first = 0) {
		core.at(10);
		core.loadQuestion(true, first, first == 2);
	}
	Output press(uint8_t cc, double at) {
		core.at(at);
		return core.fromPush({0xB0, cc, 127}, panel);
	}
	void release(uint8_t cc) { core.fromPush({0xB0, cc, 0}, panel); }
	void turn(int steps, double at) {
		core.at(at);
		core.fromPush({0xB0, kMasterEncoder, uint8_t(steps & 0x7F)}, panel);
	}
};

/// The last value sent to a button's light, or -1.
int light(Output const& out, uint8_t cc) {
	int value = -1;
	for (auto const& message : out.toPush) {
		if (message.status == 0xB0 && message.data1 == cc) {
			value = message.data2;
		}
	}
	return value;
}

struct Reference {
	char const* name;
	std::array<uint32_t, 20> bands; ///< The CRC-32 of every 8 rows of the picture, as RGB bytes
};
std::vector<Reference> const kReferences = {
#include "push_load_question_reference.inc"
};

load_question::State nightBus() {
	load_question::State state;
	state.phase = load_question::Phase::asking;
	state.playing = true;
	load_question::State::put(state.song, "Night Bus");
	load_question::State::put(state.toLoad, "Four Engines");
	load_question::State::put(state.saveAs, "Night Bus 2");
	return state;
}

/// What the engine says in each of the design's pictures, and the choice Master is at.
std::optional<load_view::Page> pageFor(std::string const& name) {
	load_question::State state = nightBus();
	if (name == "load-question") {
		return load_view::pageOf(state, 0);
	}
	if (name == "load-save-failed") {
		state.failed = load_question::Failed::card;
		state.first = load_question::Choice::cancel;
		return load_view::pageOf(state, 2);
	}
	if (name == "load-saving") {
		state.phase = load_question::Phase::saving;
		return load_view::pageOf(state, 0);
	}
	if (name == "load-loading") {
		state.phase = load_question::Phase::loading;
		return load_view::pageOf(state, 0);
	}
	if (name == "load-armed") {
		state.phase = load_question::Phase::armed;
		state.loops = 2;
		return load_view::pageOf(state, 0);
	}
	return std::nullopt;
}
} // namespace

TEST_GROUP(PushLoadQuestion){};

// Each choice is over two keys; the third and sixth are between them and do nothing.
TEST(PushLoadQuestion, TheKeysBelowTheDisplayAnswerInPairs) {
	int const choices[8] = {0, 0, -1, 1, 1, -1, 2, 2};
	for (int key = 0; key < 8; key++) {
		Asked q;
		q.press(uint8_t(kLower + key), 10.01); // at once: a key is no habit
		q.release(uint8_t(kLower + key));
		CHECK((q.panel.verbs == (choices[key] < 0 ? Verbs{} : Verbs{answer(choices[key])})));
	}
}

TEST(PushLoadQuestion, UndoCancels) {
	Asked q;
	q.press(kUndo, 10.01);
	q.release(kUndo);
	CHECK((q.panel.verbs == Verbs{answer(2)}));
}

// The press of Master that chose the song is still down as the question opens: its release is the Deluge's, a second
// press within kMasterPressAfter is nobody's, and one after it saves and loads.
TEST(PushLoadQuestion, APressOfMasterByHabitWaits) {
	Core core;
	PanelPeer panel;
	core.at(9.9);
	core.fromPush({0xB0, kMaster, 127}, panel);
	core.at(10);
	core.loadQuestion(true, 0, false);
	core.fromPush({0xB0, kMaster, 0}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(kSelect), Verb::release(kSelect)}));
	panel.verbs.clear();
	core.at(10.3);
	core.fromPush({0xB0, kMaster, 127}, panel);
	core.fromPush({0xB0, kMaster, 0}, panel);
	core.fromPush({0xB0, kBrowse, 127}, panel);
	core.fromPush({0xB0, kBrowse, 0}, panel);
	CHECK(panel.verbs.empty());
	core.at(10.41);
	core.fromPush({0xB0, kMaster, 127}, panel);
	core.fromPush({0xB0, kMaster, 0}, panel);
	CHECK((panel.verbs == Verbs{answer(0)}));
}

// Browse does nothing in the question, afterward either.
TEST(PushLoadQuestion, BrowseDoesNothing) {
	Asked q;
	q.press(kBrowse, 11);
	q.release(kBrowse);
	CHECK(q.panel.verbs.empty());
}

// A hand still turning as it opens doesn't move the choice: not until it has rested for kMasterRest.
TEST(PushLoadQuestion, MastersTurnsWaitForTheHandToRest) {
	Asked q;
	for (double at = 10.05; at < 10.9; at += 0.1) {
		q.turn(kDetent, at);
	}
	CHECK_EQUAL(0, q.core.loadChoice());
	q.turn(kDetent, 11.3);
	CHECK_EQUAL(1, q.core.loadChoice());
}

// Or until the finger has lifted.
TEST(PushLoadQuestion, MastersTurnsCountOnceTheFingerHasLifted) {
	Asked q;
	q.turn(kDetent, 10.05);
	CHECK_EQUAL(0, q.core.loadChoice());
	q.core.fromPush({0x80, kMasterTouch, 0}, q.panel);
	q.turn(kDetent, 10.1);
	CHECK_EQUAL(1, q.core.loadChoice());
	CHECK(q.panel.verbs.empty()); // no turn of the Deluge's select knob
}

// Turning stops at the first and last choice, and Master's press takes the one it is at.
TEST(PushLoadQuestion, TurningStopsAtTheEndsAndMasterPressesTheChoice) {
	Asked q;
	q.turn(-3 * kDetent, 11);
	CHECK_EQUAL(0, q.core.loadChoice());
	q.turn(5 * kDetent, 11.1);
	CHECK_EQUAL(2, q.core.loadChoice());
	q.turn(-kDetent, 11.2);
	CHECK_EQUAL(1, q.core.loadChoice());
	q.press(kMaster, 11.3);
	CHECK((q.panel.verbs == Verbs{answer(1)}));
}

// One answer: what is pressed after it, while the engine works on it, is not a second.
TEST(PushLoadQuestion, OneAnswerIsSent) {
	Asked q;
	q.press(kLower, 11);
	q.press(kLower + 3, 11.1);
	q.press(kMaster, 11.2);
	CHECK((q.panel.verbs == Verbs{answer(0)}));
}

// Once a save has failed CANCEL is where Master is, and a press by habit waits again.
TEST(PushLoadQuestion, AfterAFailedSaveCancelIsFirst) {
	Asked q;
	q.turn(kDetent, 11);
	q.press(kLower, 11.1);
	q.release(kLower);
	q.panel.verbs.clear();
	q.core.at(11.5);
	Output const out = q.core.loadQuestion(true, 2, true);
	CHECK_EQUAL(2, q.core.loadChoice());
	CHECK_EQUAL(surface::mapping::kKeyOn, light(out, kLower + 6));
	CHECK_EQUAL(surface::mapping::kKeyDim, light(out, kLower + 3)); // where Master was turned to before
	q.press(kMaster, 11.6);
	q.release(kMaster);
	CHECK(q.panel.verbs.empty());
	q.press(kMaster, 12);
	CHECK((q.panel.verbs == Verbs{answer(2)}));
}

// The pads and the Deluge's buttons do nothing meanwhile, their releases neither.
TEST(PushLoadQuestion, NothingElseIsPlayedOnTheDeluge) {
	Asked q;
	q.core.at(11);
	q.core.fromPush({0x90, 36, 100}, q.panel); // a pad
	q.core.fromPush({0x80, 36, 0}, q.panel);
	q.press(85, 11); // Play
	q.release(85);
	q.core.fromPush({0xB0, 71, 1}, q.panel); // a track encoder
	q.core.fromPush({0xB0, 14, 1}, q.panel); // tempo
	CHECK(q.panel.verbs.empty());
}

// The six keys that choose are lit, the chosen pair brighter; the two between are dark. Gone with the question.
TEST(PushLoadQuestion, TheKeysAreLitInPairs) {
	Core core;
	PanelPeer panel;
	core.at(10);
	Output const out = core.loadQuestion(true, 0, false);
	using namespace surface::mapping;
	// What the keys show from here: a fresh core's own lights for them, then what was sent since
	std::array<int, 8> lights{};
	Core const fresh;
	for (int key = 0; key < 8; key++) {
		int const sent = light(out, uint8_t(kLower + key));
		lights[key] = sent >= 0 ? sent : fresh.lowerKeysLit()[key] ? -2 : (key == 2 || key == 5) ? -3 : kKeyDim;
	}
	CHECK((lights == std::array<int, 8>{kKeyOn, kKeyOn, kLedOff, kKeyDim, kKeyDim, kLedOff, kKeyDim, kKeyDim}));
	core.at(11);
	core.fromPush({0x80, kMasterTouch, 0}, panel);
	Output const turned = core.fromPush({0xB0, kMasterEncoder, uint8_t(kDetent)}, panel);
	CHECK_EQUAL(kKeyDim, light(turned, kLower));
	CHECK_EQUAL(kKeyOn, light(turned, kLower + 3));
	Output const closed = core.loadQuestion(false, 0, false);
	CHECK(light(closed, kLower + 3) >= 0 && light(closed, kLower + 3) != kKeyOn); // its own light again
	core.fromPush({0xB0, kMaster, 127}, panel);
	CHECK((panel.verbs == Verbs{Verb::press(kSelect)})); // the Deluge's again
}

// Each of the design's pictures, pixel for pixel.
TEST(PushLoadQuestion, TheDisplayIsTheDesignsPictures) {
	int compared = 0;
	for (Reference const& reference : kReferences) {
		auto const page = pageFor(reference.name);
		CHECK_TEXT(page.has_value(), reference.name);
		std::vector<uint16_t> pixels(surface::push_page::kPixels, 0x1234);
		load_view::render(*page, surface::push_page::Pixels(pixels.data(), surface::push_page::kPixels));
		std::vector<uint8_t> const rgb = surface::page_shot::rgbBytes(pixels);
		constexpr size_t kBand = 8 * 960 * 3;
		std::string differs = reference.name;
		for (size_t b = 0; b < reference.bands.size(); b++) {
			if (surface::page_shot::crc32(&rgb[b * kBand], kBand) != reference.bands[b]) {
				differs += " rows " + std::to_string(b * 8) + "-" + std::to_string(b * 8 + 7);
			}
		}
		STRCMP_EQUAL(reference.name, differs.c_str());
		compared++;
	}
	CHECK_EQUAL(5, compared);
}

// What the design's pictures don't show: a song never saved, the other reason, a name too long, nothing playing.
TEST(PushLoadQuestion, TheWords) {
	load_question::State state = nightBus();
	state.neverSaved = true;
	state.song = {};
	state.saveAs = {};
	load_view::Page page = *load_view::pageOf(state, 1);
	STRCMP_EQUAL("THIS SONG ISN'T SAVED", page.title.c_str());
	STRCMP_EQUAL("IT HAS NO FILE YET", page.line.c_str());
	STRCMP_EQUAL("", page.saveAs.c_str());
	CHECK_EQUAL(1, page.chosen);
	state.failed = load_question::Failed::overdubsPending;
	STRCMP_EQUAL("NOT SAVED: OVERDUBS PENDING", load_view::pageOf(state, 2)->title.c_str());
	state.failed = load_question::Failed::recording;
	STRCMP_EQUAL("SAVED WITHOUT A RECORDING", load_view::pageOf(state, 2)->title.c_str());
	state = nightBus();
	load_question::State::put(state.song, "A song with a very long name 12");
	load_question::State::put(state.saveAs, "A song with a very long name 13");
	STRCMP_EQUAL("A SONG WITH A VERY LON12 ISN'T SAVED", load_view::pageOf(state, 0)->title.c_str());
	STRCMP_EQUAL("AS A SONG WITH A 13", load_view::pageOf(state, 0)->saveAs.c_str());
	state.phase = load_question::Phase::loading;
	state.playing = false;
	STRCMP_EQUAL("", load_view::pageOf(state, 0)->line.c_str());
	state.phase = load_question::Phase::armed;
	state.loops = 1;
	STRCMP_EQUAL("STARTS IN 1 LOOP", load_view::pageOf(state, 0)->line.c_str());
	state.phase = load_question::Phase::none;
	CHECK_FALSE(load_view::pageOf(state, 0).has_value());
}

// The pictures: the question takes the whole display, whatever page was up, and gives it back.
TEST(PushLoadQuestion, TheQuestionTakesTheDisplayAndGivesItBack) {
	surface::PushPictures pictures;
	std::array<uint8_t, 768> const oled{};
	auto const first = pictures.step({.mix = true, .newDisplay = true}, oled, 1);
	CHECK(first.has_value());
	std::vector<uint16_t> const mix(first->begin(), first->end());
	auto const page = load_view::pageOf(nightBus(), 0);
	auto const asked = pictures.step({.mix = true, .load = page}, oled, 2);
	CHECK(asked.has_value());
	std::vector<uint16_t> expected(surface::push_page::kPixels);
	load_view::render(*page, surface::push_page::Pixels(expected.data(), surface::push_page::kPixels));
	CHECK(std::equal(expected.begin(), expected.end(), asked->begin()));
	CHECK_FALSE(pictures.step({.mix = true, .load = page}, oled, 3).has_value()); // nothing new
	auto const turned = pictures.step({.mix = true, .load = load_view::pageOf(nightBus(), 1)}, oled, 4);
	CHECK(turned.has_value());
	auto const back = pictures.step({.mix = true}, oled, 5);
	CHECK(back.has_value());
	CHECK(std::equal(mix.begin(), mix.end(), back->begin()));
}

// What was held as the question opened does nothing more once it is let go: no tap of Mute, Solo, Delete or Duplicate. A
// button of the Deluge's is still let go there.
TEST(PushLoadQuestion, WhatWasHeldAsItOpenedIsNoTap) {
	for (uint8_t const cc : {60, 61, 118, 88}) {
		Core core;
		PanelPeer panel;
		core.selected({.there = true, .selected = true});
		core.at(10);
		core.fromPush({0xB0, cc, 127}, panel);
		core.fromPush({0xB0, kBrowse, 127}, panel);
		panel.verbs.clear();
		core.loadQuestion(true, 0, false);
		core.fromPush({0xB0, cc, 0}, panel);
		CHECK(panel.verbs.empty());
		core.fromPush({0xB0, kBrowse, 0}, panel);
		CHECK_EQUAL(1, std::ranges::count_if(panel.verbs, [](Verb const& verb) { return verb.kind == Verb::Kind::release; }));
	}
}

// A key or pad the question took, whose release never came: unplugged, or lost on the way. Pressed again once the question
// has gone it is the Deluge's, and so is its release.
TEST(PushLoadQuestion, NothingItTookStaysTakenAfterALostRelease) {
	for (bool const unplugged : {true, false}) {
		Asked asked;
		asked.press(kUndo, 11);
		asked.core.fromPush({0x90, 40, 100}, asked.panel);
		if (unplugged) {
			asked.core.releaseAll(asked.panel);
		}
		asked.core.loadQuestion(false, 0, false);
		asked.panel.verbs.clear();
		asked.press(kUndo, 12);
		asked.release(kUndo);
		asked.core.fromPush({0x90, 40, 100}, asked.panel);
		asked.core.fromPush({0x80, 40, 0}, asked.panel);
		CHECK_EQUAL(4, asked.panel.verbs.size());
		CHECK((asked.panel.verbs[1] == Verb{Verb::Kind::release, asked.panel.verbs[0].what}));
		CHECK((asked.panel.verbs[3] == Verb{Verb::Kind::release, asked.panel.verbs[2].what}));
	}
}

// Before a new song the same display with its own words, in the same places.
TEST(PushLoadQuestion, TheWordsBeforeANewSong) {
	load_question::State state = nightBus();
	state.newSong = true;
	state.toLoad = {};
	load_view::Page const page = *load_view::pageOf(state, 0);
	STRCMP_EQUAL("NIGHT BUS ISN'T SAVED", page.title.c_str());
	STRCMP_EQUAL("FOR A NEW SONG", page.toLoad.c_str());
	STRCMP_EQUAL("AS NIGHT BUS 2", page.saveAs.c_str());
	CHECK_TRUE(page.newSong);
	for (char const* const words : load_view::kNewSongChoices) {
		CHECK(std::string_view(words).size() * 12 <= 232);
	}
	std::vector<uint16_t> load(surface::push_page::kPixels), fresh(surface::push_page::kPixels);
	load_view::render(*load_view::pageOf(nightBus(), 0), surface::push_page::Pixels(load.data(), surface::push_page::kPixels));
	load_view::render(page, surface::push_page::Pixels(fresh.data(), surface::push_page::kPixels));
	for (size_t i = 0; i < load.size(); i++) { // only the third line and the first two keys differ
		int const x = int(i % 960), y = int(i / 960);
		CHECK(load[i] == fresh[i] || (y >= 70 && y < 84) || (y >= 143 && y < 157 && x < 600));
	}
	state.phase = load_question::Phase::saving;
	STRCMP_EQUAL("THEN A NEW SONG", load_view::pageOf(state, 0)->line.c_str());
	state.phase = load_question::Phase::loading;
	STRCMP_EQUAL("NEW SONG", load_view::pageOf(state, 0)->title.c_str());
	STRCMP_EQUAL("", load_view::pageOf(state, 0)->line.c_str());
}
