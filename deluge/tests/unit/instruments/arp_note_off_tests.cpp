// Every note the arpeggiator switches on gets its note-off (modulation/arpeggiator.cpp): whichever held note it's
// playing, in whatever order the notes are released, and when a kit's row below a held one is deleted.
#include "CppUTest/TestHarness.h"
#include "instruments.h"
#include "mocks/memory.h"
#include "model/voice/voice.h"
#include "modulation/arpeggiator.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>
#include <limits>
#include <random>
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

// A key pressed while others are held takes a place in the arp's list, and the records beside it are moved to make
// room: the new key's place keeps a copy of one of them, with the note the arp played for that key, marked as
// arpeggiated. With the arp switched off then, each key the arp was playing is started once as its own note. The new
// key, which the arp never played, starts nothing; with the copy left in its record it started another key's note a
// second time. Below, between and above the held keys, since which record is copied depends on where the room is made.
TEST(ArpNoteOffTests, AKeyPressedBesideHeldOnesStartsNoNoteOfTheirs) {
	constexpr int32_t kG = 67;
	constexpr int32_t kB = 71;
	for (int32_t newKey : {55, 62, 65, 69, 76}) {
		Played played;
		Arpeggiator arp;
		played.on(arp, kC);
		played.on(arp, kG);
		played.on(arp, kB);
		played.steps(arp, 6);     // All three keys have been played by the arp
		played.on(arp, newKey);   // Before any step plays it

		played.settings.mode = ArpMode::OFF; // The arp is switched off with all four held
		std::multiset<int32_t> starts;
		for (int32_t r = 0; r < 8; r++) {
			ArpReturnInstruction instruction;
			arp.doTickForward(&played.settings, &instruction, r, false); // A tick hands back one held note
			if (instruction.arpNoteOn != nullptr) {
				starts.insert(instruction.arpNoteOn->noteCodeOnPostArp[0]);
			}
			played.sounding.handle(instruction);
		}
		for (int32_t note : {kC, kG, kB}) {
			CHECK_TEXT(starts.count(note) <= 1, "a held key's note was started twice");
		}
		CHECK_TEXT(starts.count(newKey) == 0, "the new key, which the arp never played, was started");
		LONGS_EQUAL(starts.size(), starts.count(kC) + starts.count(kG) + starts.count(kB));

		for (int32_t key : {kC, kG, kB, newKey}) {
			played.off(arp, key);
		}
		played.render(arp);
		CHECK(played.sounding.notes.empty());
	}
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

// The arp switched on or off with keys held, and no note stopped for it: launching another of a track's clips does that
// to the keys held on it (Output::setActiveClip()), where the sound editor's menus stop every note first.
namespace {
// What the instructions leave sounding, heard by a Sound (a note-off ends every voice of its note) and by a MIDI
// receiver that counts (a note-off ends one of its note's note-ons)
class SwitchedWhileHeld : public Played {
public:
	Arpeggiator arp;
	std::multiset<int32_t> counted;
	uint32_t position{0};

	SwitchedWhileHeld() { settings.mode = ArpMode::OFF; }

	void hear(ArpReturnInstruction const& instruction, bool hears_note_on = true) {
		auto const stop = [&](int16_t note) {
			sounding.notes.erase(note);
			if (auto const one = counted.find(note); one != counted.end()) {
				counted.erase(one);
			}
		};
		for (int32_t n = 0; n < ARP_MAX_INSTRUCTION_NOTES && instruction.glideNoteCodeOffPostArp[n] != ARP_NOTE_NONE;
		     n++) {
			stop(instruction.glideNoteCodeOffPostArp[n]);
		}
		for (int32_t n = 0; n < ARP_MAX_INSTRUCTION_NOTES && instruction.noteCodeOffPostArp[n] != ARP_NOTE_NONE; n++) {
			stop(instruction.noteCodeOffPostArp[n]);
		}
		if (instruction.arpNoteOn == nullptr || !hears_note_on) {
			return;
		}
		for (int32_t n = 0;
		     n < ARP_MAX_INSTRUCTION_NOTES && instruction.arpNoteOn->noteCodeOnPostArp[n] != ARP_NOTE_NONE; n++) {
			sounding.notes.insert(instruction.arpNoteOn->noteCodeOnPostArp[n]);
			counted.insert(instruction.arpNoteOn->noteCodeOnPostArp[n]);
			instruction.arpNoteOn->noteStatus[n] = ArpNoteStatus::PLAYING; // As every caller of the arp does
		}
	}
	void press(int32_t key) {
		arp.setSimulateClock(true);
		ArpReturnInstruction instruction;
		arp.noteOn(&settings, key, 100, &instruction, MIDI_CHANNEL_NONE, kNoMPE.data());
		hear(instruction);
	}
	void release(int32_t key) {
		ArpReturnInstruction instruction;
		arp.noteOff(&settings, key, &instruction);
		hear(instruction, false); // Only a CV track plays the note that this may hand back
	}
	void step() {
		ArpReturnInstruction instruction;
		arp.doTickForward(&settings, &instruction, position, false);
		position += settings.getTicksPerPeriod();
		hear(instruction);
	}
	// As a track does: with the arp off it isn't rendered
	void renderTrack() {
		if (settings.mode != ArpMode::OFF) {
			ArpReturnInstruction instruction;
			arp.render(&settings, &instruction, 128, 0x80000000, 0);
			hear(instruction);
		}
	}
	void checkSilent() {
		CHECK_TEXT(sounding.notes.empty(), "a voice is left sounding with every key up");
		CHECK_TEXT(counted.empty(), "a MIDI receiver is left with a note on with every key up");
	}
};
} // namespace

TEST(ArpNoteOffTests, AKeyHeldAsTheArpIsSwitchedOnStopsWhenReleased) {
	SwitchedWhileHeld track;
	track.press(kC);
	track.press(kE);
	track.settings.mode = ArpMode::ARP;

	track.release(kE); // Before the arp has played it
	CHECK((track.sounding.notes == std::set<int32_t>{kC}));
	track.step();
	track.release(kC);
	track.renderTrack();
	track.checkSilent();
}

// From the top octave down, the arp plays the key an octave up first: its own note isn't what the arp switches off
TEST(ArpNoteOffTests, AKeyHeldAsTheArpIsSwitchedOnStopsWhenReleasedFromAnotherOctave) {
	SwitchedWhileHeld track;
	track.settings.numOctaves = 2;
	track.settings.octaveMode = ArpOctaveMode::DOWN;
	track.settings.noteMode = ArpNoteMode::DOWN;
	track.press(kC);
	track.settings.mode = ArpMode::ARP;
	track.step();
	CHECK(track.sounding.notes.contains(kC + 12));

	track.release(kC);
	track.renderTrack();
	track.checkSilent();
}

// And the other way: what the arp was sounding, an octave up, as it was switched off
TEST(ArpNoteOffTests, AKeyHeldAsTheArpIsSwitchedOffStopsWhenReleasedFromAnotherOctave) {
	for (bool stepped : {false, true}) {
		SwitchedWhileHeld track;
		track.settings.numOctaves = 2;
		track.settings.mode = ArpMode::ARP;
		track.press(kC);
		track.step();
		track.step();
		CHECK(track.sounding.notes.contains(kC + 12));

		track.settings.mode = ArpMode::OFF;
		if (stepped) {
			track.step(); // Hands the key back as a plain note
		}
		track.release(kC);
		track.checkSilent();
	}
}

// A sequenced note on a key that is down already has the arp as it finds it: no note-off it didn't have. (A sound of
// one-shot samples leaves its keys in the arp's list long after they ended, and its tails must ring on.)
TEST(ArpNoteOffTests, AKeyPlayedAgainOnceTheArpIsOnIsTheArpsAlone) {
	SwitchedWhileHeld track;
	track.press(kC);
	track.press(kE);
	track.settings.mode = ArpMode::ARP;
	track.press(kE);

	ArpReturnInstruction instruction;
	track.arp.noteOff(&track.settings, kE, &instruction);

	LONGS_EQUAL(ARP_NOTE_NONE, instruction.noteCodeOffPostArp[0]);
	LONGS_EQUAL(ARP_NOTE_NONE, instruction.glideNoteCodeOffPostArp[0]);
}

namespace {
// Keys, steps, renders and the arp's modes in any order, and the arp on and off if it `switches`: with every key up,
// nothing sounds
void playAtRandom(bool switches) {
	std::mt19937 random(1);
	int32_t changed = 0; // How often with keys held
	for (int32_t round = 0; round < 1000; round++) {
		SwitchedWhileHeld track;
		track.settings.mode = switches ? ArpMode::OFF : ArpMode::ARP;
		std::set<int32_t> held;
		for (int32_t event = 0; event < 40; event++) {
			int32_t const key = 48 + static_cast<int32_t>(random() % 24);
			switch (random() % 8) {
			case 0:
			case 1:
				if (held.size() < 6 && held.insert(key).second) {
					track.press(key);
				}
				break;
			case 2:
				if (!held.empty()) {
					int32_t const released = *std::next(held.begin(), static_cast<int32_t>(random() % held.size()));
					held.erase(released);
					track.release(released);
				}
				break;
			case 3:
				if (switches) {
					track.settings.mode = track.settings.mode == ArpMode::OFF ? ArpMode::ARP : ArpMode::OFF;
					changed += static_cast<int32_t>(!held.empty());
				}
				break;
			case 4:
				track.settings.noteMode = static_cast<ArpNoteMode>(random() % 9);
				track.settings.octaveMode = static_cast<ArpOctaveMode>(random() % 5);
				track.settings.numOctaves = 1 + random() % 3;
				track.settings.flagForceArpRestart = (random() % 2) != 0;
				changed += static_cast<int32_t>(!switches && !held.empty());
				break;
			case 5:
				track.renderTrack();
				break;
			default:
				track.step();
			}
		}
		for (int32_t key : held) {
			track.release(key);
		}
		track.renderTrack();
		track.checkSilent();
	}
	CHECK_TRUE(changed > 1000);
}
} // namespace

TEST(ArpNoteOffTests, HoweverTheArpIsSwitchedNothingSoundsOnceEveryKeyIsUp) {
	playAtRandom(true);
}

TEST(ArpNoteOffTests, WhateverModesTheArpChangesToNothingSoundsOnceEveryKeyIsUp) {
	playAtRandom(false);
}

// The same on a synth, by what does it: a key held while another of its clips, with its arp on, takes the track over
TEST(ArpNoteOffTests, ASynthsKeyHeldAsAClipWithItsArpOnIsLaunchedStopsWhenReleased) {
	Instruments world;
	SoundInstrument& synth = *world.synth;
	InstrumentClip* launched = world.addSynthClip();
	launched->arpSettings.mode = ArpMode::ARP;
	synth.setupPatchingForAllParamManagers(world.song);
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto const play = [&](InstrumentClip* clip, bool on) {
		ModelStackWithThreeMainThings* stack = world.stack(memory)->addTimelineCounter(clip)->addOtherTwoThingsButNoNoteRow(
		    &synth, &clip->paramManager);
		synth.sendNote(stack, on, kE, kNoMPE.data(), MIDI_CHANNEL_NONE, 100, 0, 0, 0);
	};
	play(world.synth_clip, true);
	// The voice waits for the audio engine, which isn't in these tests: started here, as it would
	synth.noteOnPostArpeggiator(world.stack(memory)
	                                ->addTimelineCounter(world.synth_clip)
	                                ->addOtherTwoThingsButNoNoteRow(&synth, &world.synth_clip->paramManager)
	                                ->addSoundFlags(),
	                            kE, kE, 100, kNoMPE.data(), 0, 0, 0);
	CHECK_TRUE(synth.hasActiveVoices());

	world.activate(launched);
	play(launched, false);

	for (auto const& voice : synth.voices()) {
		CHECK_TRUE(voice->envelopes[0].state >= EnvelopeStage::RELEASE);
	}
	synth.killAllVoices();
	AudioEngine::VoicePool::get().clear(); // Its storage is made with its first voice, and kept
}
