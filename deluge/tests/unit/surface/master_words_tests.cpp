// The Push 2's Master knob on the surface's side: its words (master_words.h), its commands (surface_core.cpp), and the
// turn that goes on after what it was scrolling has closed (../firmware/master_command.h). The words are the design's
// (docs/ux/push-everyday.md, section 2).
#include "CppUTest/TestHarness.h"
#include "command_path.h"
#include "master_command.h"
#include "master_words.h"
#include "panel_peer.h"
#include "surface_core.h"
#include <memory>
#include <vector>

using namespace surface;
using front_panel::PanelPeer;
using front_panel::Verb;
using engine_status::Master;
using Does = Master::Does;
using Shift = Master::Shift;
using Why = Master::Why;

namespace {
Master volumeAt(uint8_t volume, Shift shift = Shift::nothing) {
	Master master{};
	master.does = Does::volume;
	master.volume = volume;
	master.shift = shift;
	return master;
}
Master shifted(Shift shift, uint8_t section = 0, Why why = Why::none) {
	Master master = volumeAt(64, shift);
	master.shiftHeld = true;
	master.section = section;
	master.why = why;
	return master;
}
/// The panel's two lines.
void says(char const* does, char const* under, Master const& master) {
	MasterPanel const panel = masterPanel(master, false);
	STRCMP_EQUAL(does, panel.does.c_str());
	STRCMP_EQUAL(under, panel.under.c_str());
	CHECK(panel.does.size() <= 14 && panel.under.size() <= 21); // as master_panel.h promises whoever draws it
}
void boxSays(char const* text, Master const& master, bool touched) {
	STRCMP_EQUAL(text, masterBox(masterPanel(master, touched)).text.c_str());
}
command_path::Command turned(uint32_t grip, int steps) {
	return command_path::TurnMaster{.grip = grip, .steps = steps};
}
} // namespace

TEST_GROUP(MasterWords){};

TEST(MasterWords, TheVolumeAndWhatShiftWouldDo) {
	MasterPanel const panel = masterPanel(volumeAt(80, Shift::section), true);
	CHECK(panel.shown && panel.touched && !panel.shift);
	CHECK_EQUAL(80, panel.volume.value());
	says("SONG VOLUME", "SHIFT: NEXT SECTION", volumeAt(80, Shift::stop));
	says("SONG VOLUME", "SHIFT: PRESET", volumeAt(80, Shift::preset));
	says("SONG VOLUME", "", volumeAt(80));
	CHECK_FALSE(masterPanel(Master{}, true).shown); // no song
}

TEST(MasterWords, WithShiftWhatATurnWillDo) {
	says("SECTION 3", "WHEN THE LOOP ENDS", shifted(Shift::section, 3));
	says("STOP ALL", "NO SECTION AFTER 4", shifted(Shift::stop, 4));
	CHECK(masterPanel(shifted(Shift::stop, 4), false).stops);
	Master armed = shifted(Shift::loops, 3);
	armed.loops = 2;
	says("2 LOOPS", "THEN SECTION 3", armed);
	armed.thenStops = true;
	armed.loops = 1;
	says("1 LOOP", "THEN STOP ALL", armed);
	says("PRESET", "CAN'T BE UNDONE", shifted(Shift::preset));
	CHECK(masterPanel(shifted(Shift::channel), false).lasting);
	says("MODE", "", shifted(Shift::mode));
	says("PARAMETER", "", shifted(Shift::parameter));
	says("NOTHING NOW", "PLAY FIRST", shifted(Shift::nothing, 0, Why::notPlaying));
	says("NOTHING NOW", "NO ONE SECTION PLAYS", shifted(Shift::nothing, 0, Why::noOneSection));
	says("NOTHING NOW", "LET GO OF THE PADS", shifted(Shift::nothing, 0, Why::padsHeld));
}

TEST(MasterWords, InAMenuOrWithSomethingHeldItIsSelect) {
	Master menu{};
	menu.does = Does::menu;
	menu.press = Master::Press::load;
	says("SELECT", "PRESS: LOAD", menu);
	menu.press = Master::Press::open;
	says("SELECT", "PRESS: OPEN", menu);
	menu.press = Master::Press::choose;
	says("SELECT", "PRESS: CHOOSE", menu);
	menu.press = Master::Press::save;
	says("SELECT", "PRESS: SAVE", menu);
	menu.press = Master::Press::none;
	says("SELECT", "", menu);
	menu.does = Does::held;
	says("SELECT", "FOR WHAT YOU HOLD", menu);
	menu.shiftHeld = true;
	boxSays("", menu, true);
}

// The box on the Mix and Device pages: nothing at rest, and the numbers the Deluge has for a volume, 0 to 50.
TEST(MasterWords, TheBoxOnThePagesIsThereOnlyWhenThereIsSomethingToSay) {
	boxSays("", volumeAt(80, Shift::section), false);
	boxSays("SONG 31", volumeAt(80, Shift::section), true);
	boxSays("SONG 50", volumeAt(128), true);
	CHECK((MasterBox{.text = "MASTER: SECTION 3", .wide = true, .red = false, .filled = false}
	       == masterBox(masterPanel(shifted(Shift::section, 3), false))));
	CHECK((MasterBox{.text = "MASTER: STOP ALL", .wide = true, .red = true, .filled = true}
	       == masterBox(masterPanel(shifted(Shift::stop, 4), true))));
	boxSays("", shifted(Shift::nothing, 0, Why::notPlaying), true);
}

TEST(MasterWords, TheBoxIsDrawnWhereTheDesignHasIt) {
	auto const pixels = std::make_unique<std::array<uint16_t, push_page::kPixels>>();
	auto const at = [&](int x, int y) { return (*pixels)[size_t(y) * 960 + size_t(x)]; };
	pixels->fill(0x1234);
	drawMasterBox({push_page::Pixels(*pixels)}, masterBox(masterPanel(volumeAt(80), true)));
	CHECK_EQUAL(push_page::color::white, at(842, 0));
	CHECK_EQUAL(push_page::color::white, at(957, 19));
	CHECK_EQUAL(0x1234, at(841, 0));
	CHECK_EQUAL(0x1234, at(958, 0));
	CHECK_EQUAL(0x1234, at(842, 20));
	pixels->fill(0x1234);
	drawMasterBox({push_page::Pixels(*pixels)}, masterBox(masterPanel(shifted(Shift::stop, 4), false)));
	CHECK_EQUAL(push_page::color::red, at(722, 0));
	CHECK_EQUAL(push_page::color::black, at(723, 1)); // a frame, not a fill
	CHECK_EQUAL(0x1234, at(721, 0));
	pixels->fill(0x1234);
	drawMasterBox({push_page::Pixels(*pixels)}, {});
	CHECK_EQUAL(0x1234, at(900, 5));
}

TEST_GROUP(MasterKnob){};

// Push 2 doc: the master encoder is CC 79, 7-bit two's complement, and its touch note 8. It is no encoder of the
// Deluge's: each turn is a command that says which touch it was made in.
TEST(MasterKnob, ATurnIsACommandWithItsStepsAndItsTouch) {
	Core core;
	PanelPeer panel;
	core.fromPush({0xB0, 79, 3}, panel);
	core.fromPush({0x90, 8, 127}, panel);
	CHECK(core.masterTouched());
	core.fromPush({0xB0, 79, 124}, panel);
	uint32_t const moves = core.masterMoves();
	core.fromPush({0x90, 8, 0}, panel);
	CHECK_FALSE(core.masterTouched());
	CHECK(core.masterMoves() != moves);
	core.fromPush({0xB0, 79, 0}, panel); // no turn
	CHECK((panel.verbs
	       == std::vector<Verb>{Verb::command(turned(0, 3)), Verb::command(command_path::NewEdit{}), Verb::command(turned(1, -4))}));
}

// Steps of one touch add up while they wait; another touch's are another turn.
TEST(MasterKnob, StepsOfOneTouchAddUpInTheQueue) {
	auto const queue = std::make_unique<command_path::Queue>();
	queue->open();
	CHECK_FALSE(queue->masterWaits(0));
	queue->post(turned(1, 5), queue->song(), 0);
	queue->post(turned(1, 6), queue->song(), 0);
	queue->post(turned(2, -1), queue->song(), 3);
	CHECK(queue->masterWaits(0));
	CHECK((turned(1, 11) == queue->take(0)->command));
	CHECK_FALSE(queue->masterWaits(2)); // made after a press the firmware hasn't read
	CHECK(queue->masterWaits(3));
	CHECK((turned(2, -1) == queue->take(3)->command));
}

TEST(MasterKnob, EightStepsAreADetentAndTurningBackDropsWhatIsShortOfOne) {
	master_command::Detents detents;
	CHECK_EQUAL(0, detents.take(7));
	CHECK_EQUAL(1, detents.take(1));
	CHECK_EQUAL(0, detents.take(5));
	CHECK_EQUAL(-1, detents.take(-8));
	CHECK_EQUAL(3, detents.take(30));
}

// What it was scrolling has closed: the same hand's steps are dropped for as long as it goes on, until it lifts or rests.
TEST(MasterKnob, ATurnThatWasScrollingDoesNotSpillIntoTheVolume) {
	master_command::Spill spill;
	CHECK_FALSE(spill.drops(1, 10.0)); // nothing was scrolled
	spill.scrolled(1, 11.0);
	CHECK(spill.drops(1, 11.2));
	CHECK(spill.drops(1, 11.4)); // 0.2 s after the last
	CHECK_FALSE(spill.drops(1, 11.75)); // it rested
	CHECK_FALSE(spill.drops(1, 11.8));
	spill.scrolled(1, 12.0);
	CHECK_FALSE(spill.drops(2, 12.01)); // lifted, and touched again
}
