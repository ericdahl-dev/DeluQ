// Every note the arpeggiator switches on gets its note-off (modulation/arpeggiator.cpp): whichever held note it's
// playing, in whatever order the notes are released, and when a kit's row below a held one is deleted.
#include "CppUTest/TestHarness.h"
#include "instruments.h"
#include "mocks/memory.h"
#include "modulation/arpeggiator.h"
#include <algorithm>
#include <array>
#include <limits>
#include <set>

TEST_GROUP(ArpNoteOffTests){};

namespace {
constexpr int32_t kC = 60;
constexpr int32_t kE = 64;
constexpr std::array<int16_t, kNumExpressionDimensions> kNoMPE{};

// The notes the arp's instructions leave sounding: a note-off ends every voice of its note, as a Sound's does
class Sounding {
public:
	std::set<int32_t> notes;

	void handle(ArpReturnInstruction const& instruction) {
		for (int32_t n = 0; n < ARP_MAX_INSTRUCTION_NOTES && instruction.glideNoteCodeOffPostArp[n] != ARP_NOTE_NONE;
		     n++) {
			notes.erase(instruction.glideNoteCodeOffPostArp[n]);
		}
		for (int32_t n = 0; n < ARP_MAX_INSTRUCTION_NOTES && instruction.noteCodeOffPostArp[n] != ARP_NOTE_NONE; n++) {
			notes.erase(instruction.noteCodeOffPostArp[n]);
		}
		if (instruction.arpNoteOn != nullptr) {
			for (int32_t n = 0;
			     n < ARP_MAX_INSTRUCTION_NOTES && instruction.arpNoteOn->noteCodeOnPostArp[n] != ARP_NOTE_NONE; n++) {
				notes.insert(instruction.arpNoteOn->noteCodeOnPostArp[n]);
			}
		}
	}
};

// An arp synced to 16ths, played as the sequencer plays it: its steps on the ticks, the clock simulated
class Played {
public:
	Instruments world; // For the song the arp reads its key from
	ArpeggiatorSettings settings;
	Sounding sounding;

	Played() {
		settings.mode = ArpMode::ARP;
		settings.syncLevel = SYNC_LEVEL_16TH;
		settings.syncType = SYNC_TYPE_EVEN;
		settings.numOctaves = 1;
		settings.octaveMode = ArpOctaveMode::UP;
		settings.noteMode = ArpNoteMode::UP;
	}

	void on(ArpeggiatorBase& arp, int32_t note) {
		arp.setSimulateClock(true); // So the notes wait for the steps
		ArpReturnInstruction instruction;
		arp.noteOn(&settings, note, 100, &instruction, MIDI_CHANNEL_NONE, kNoMPE.data());
		sounding.handle(instruction);
	}
	ArpReturnInstruction off(ArpeggiatorBase& arp, int32_t note) {
		ArpReturnInstruction instruction;
		arp.noteOff(&settings, note, &instruction);
		sounding.handle(instruction);
		return instruction;
	}
	// Steps the arp, a period at a time
	void steps(ArpeggiatorBase& arp, int32_t count) {
		for (int32_t s = 0; s < count; s++) {
			ArpReturnInstruction instruction;
			arp.doTickForward(&settings, &instruction, s * settings.getTicksPerPeriod(), false);
			sounding.handle(instruction);
		}
	}
	// A render after the notes are released, as the sound keeps rendering while a voice sounds
	void render(ArpeggiatorBase& arp) {
		ArpReturnInstruction instruction;
		arp.render(&settings, &instruction, 128, 0x80000000, 0);
		sounding.handle(instruction);
	}
};
} // namespace

// With no memory for the notes in the PATTERN mode's order, the arp read them from where they weren't. It plays them from low to
// high, and in their order once there is memory (engine patch 0145).
TEST(ArpNoteOffTests, APatternThatMemoryIsShortForPlaysTheNotesInTurn) {
	Played played;
	played.settings.noteMode = ArpNoteMode::PATTERN;
	played.settings.notePattern.fill(0); // Each note before the ones already there: from high to low
	Arpeggiator arp;
	constexpr int32_t kG = 67;
	for (int32_t const note : {kC, kE, kG}) {
		played.on(arp, note);
	}
	auto const next = [&] {
		played.steps(arp, 1);
		LONGS_EQUAL(1, played.sounding.notes.size());
		return *played.sounding.notes.begin();
	};
	parameter_test::resetAllocator();
	parameter_test::failAllocationsAfter(0, 1 << 20);
	for (int32_t const note : {kC, kE, kG}) {
		LONGS_EQUAL(note, next());
	}
	parameter_test::resetAllocator();
	for (int32_t const note : {kG, kE, kC}) {
		LONGS_EQUAL(note, next());
	}
}

// Bass steps play the lowest note whichever note the arp is on. The bass note, released first, then the other one in
// the same tick (as a sequenced chord ends): the bass note is switched off, not left on.
TEST(ArpNoteOffTests, ABassStepsNoteReleasedBeforeTheLastIsSwitchedOff) {
	Played played;
	played.settings.bassProbability = std::numeric_limits<uint32_t>::max();
	Arpeggiator arp;
	played.on(arp, kC);
	played.on(arp, kE);
	played.steps(arp, 2); // On the second step the arp is on E, but plays the bass note C
	CHECK((played.sounding.notes == std::set<int32_t>{kC}));

	played.off(arp, kC);
	played.off(arp, kE);
	played.render(arp);

	CHECK(played.sounding.notes.empty());
}

// In the as-played note mode the arp plays the notes in the order they were pressed. E pressed first is the one
// playing; released, then C: E is switched off.
TEST(ArpNoteOffTests, AnAsPlayedNoteReleasedBeforeTheLastIsSwitchedOff) {
	Played played;
	played.settings.noteMode = ArpNoteMode::AS_PLAYED;
	Arpeggiator arp;
	played.on(arp, kE);
	played.on(arp, kC);
	played.steps(arp, 1);
	CHECK((played.sounding.notes == std::set<int32_t>{kE}));

	played.off(arp, kE);
	played.off(arp, kC);
	played.render(arp);

	CHECK(played.sounding.notes.empty());
}

// The note playing released while another is held is switched off then, not left for the next step.
TEST(ArpNoteOffTests, TheNotePlayingReleasedWithAnotherHeldIsSwitchedOff) {
	Played played;
	played.settings.noteMode = ArpNoteMode::AS_PLAYED;
	Arpeggiator arp;
	played.on(arp, kE);
	played.on(arp, kC);
	played.steps(arp, 1);

	played.off(arp, kE);

	CHECK(played.sounding.notes.empty());
}

// The kit arp's notes are row indexes. A row below the held one deleted: the held row, now one lower, stays held, and
// releasing it switches off the row it plays, at its new index.
TEST(ArpNoteOffTests, AKitRowBelowAHeldOneDeletedLeavesItsNoteToBeSwitchedOff) {
	Played played;
	ArpeggiatorForKit arp;
	played.on(arp, 3);
	played.steps(arp, 1);
	CHECK((played.sounding.notes == std::set<int32_t>{3}));

	arp.removeDrumIndex(&played.settings, 1);
	CHECK(arp.hasAnyInputNotesActive());
	ArpReturnInstruction instruction = played.off(arp, 2);

	LONGS_EQUAL(2, instruction.noteCodeOffPostArp[0]);
	CHECK_FALSE(arp.hasAnyInputNotesActive());
}

// A key pressed while the arp runs takes a place in the arp's list that a released key may have left its record in:
// the note the arp played for that key, and that it was arpeggiated. The new key's record starts clean. Otherwise,
// with the arp switched off while the key is held, the new key is taken for one the arp was playing and the released
// key's note is started again, and no release ever ends it.
TEST(ArpNoteOffTests, ANewKeyDoesNotStartTheNoteOfAKeyReleasedBeforeIt) {
	constexpr int32_t kG = 67;
	constexpr int32_t kA = 69;
	Played played;
	Arpeggiator arp;
	played.on(arp, kC);
	played.on(arp, kG);
	played.steps(arp, 4); // Both keys have been played by the arp
	played.off(arp, kG);
	played.on(arp, kA); // Takes G's place in the list, before any step plays it

	played.settings.mode = ArpMode::OFF; // The arp is switched off with C and A held
	for (int32_t r = 0; r < 4; r++) {
		played.render(arp);
	}
	CHECK(played.sounding.notes.count(kG) == 0);

	played.off(arp, kC);
	played.off(arp, kA);
	played.render(arp);
	CHECK(played.sounding.notes.empty());
}

// A key pressed between two held ones moves the upper one's record up a place, and the new key's place keeps a copy
// of it: the note the arp played for the upper key, marked as arpeggiated. With the arp switched off then, each key
// the arp was playing is started once as its own note. The new key, which the arp never played, starts nothing; with
// the copy left in its record it started the upper key's note a second time.
TEST(ArpNoteOffTests, AKeyPressedBetweenTwoHeldOnesStartsNoNoteOfTheUpperOne) {
	constexpr int32_t kG = 67;
	Played played;
	Arpeggiator arp;
	played.on(arp, kC);
	played.on(arp, kG);
	played.steps(arp, 4); // Both keys have been played by the arp
	played.on(arp, kE);   // Between C and G, before any step plays it

	played.settings.mode = ArpMode::OFF; // The arp is switched off with all three held
	int32_t startsOfG = 0;
	int32_t startsOfOtherNotesThanTheHeldOnes = 0;
	for (int32_t r = 0; r < 6; r++) {
		ArpReturnInstruction instruction;
		arp.render(&played.settings, &instruction, 128, 0x80000000, 0);
		if (instruction.arpNoteOn != nullptr) {
			int32_t note = instruction.arpNoteOn->noteCodeOnPostArp[0];
			startsOfG += (note == kG);
			startsOfOtherNotesThanTheHeldOnes += (note != kC && note != kE && note != kG);
		}
		played.sounding.handle(instruction);
	}
	CHECK(startsOfG <= 1);
	LONGS_EQUAL(0, startsOfOtherNotesThanTheHeldOnes);

	played.off(arp, kC);
	played.off(arp, kE);
	played.off(arp, kG);
	played.render(arp);
	CHECK(played.sounding.notes.empty());
}

// Bass steps play the lowest key in place of the one whose turn it is. Four keys pressed in every order, played for
// a while and released one by one with steps and renders between: once every key is up, nothing sounds.
TEST(ArpNoteOffTests, WithBassStepsNothingSoundsOnceEveryKeyIsUp) {
	Played played;
	played.settings.bassProbability = std::numeric_limits<uint32_t>::max();
	Arpeggiator arp;
	std::array<int32_t, 4> keys{60, 64, 67, 71};
	int32_t roundsLeftSounding = 0;
	for (int32_t round = 0; round < 96; round++) {
		std::next_permutation(keys.begin(), keys.end());
		for (int32_t key : keys) {
			played.on(arp, key);
		}
		played.steps(arp, 1 + round % 7);
		for (int32_t key : keys) {
			played.off(arp, key);
			if (round % 3 == 1) {
				played.steps(arp, 1);
			}
			else if (round % 3 == 2) {
				played.render(arp);
			}
		}
		played.render(arp);
		CHECK_FALSE(arp.hasAnyInputNotesActive());
		roundsLeftSounding += !played.sounding.notes.empty();
		played.sounding.notes.clear();
	}
	LONGS_EQUAL(0, roundsLeftSounding);
}
