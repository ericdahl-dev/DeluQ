// Which of the Deluge's own sounds go into a set for Live as notes with the DelugeSynth plugin (deluge_synth_rule.h).
// What each case is held against is in the pull request of 2026-12-31: both engines' renders of one sound a feature.
// CppUTest makes "new" a macro, which the headers of containers don't stand: they come first.
#include "deluge_synth_rule.h"
#include <fstream>
#include <iterator>
#include <string>

#ifdef IN_UNIT_TESTS // The bounce has the engine. The text tests run alone too.
#include "bounce.h"
#include "bounce_test_card.h"
#include "model/clip/instrument_clip.h"
#include "model/song/song.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include "../headless/song_content.h"
#include <filesystem>

extern Song* currentSong;
#endif

#include "CppUTest/TestHarness.h"

namespace {
std::string replaced(std::string all, std::string const& what, std::string const& with) {
	size_t const at = all.find(what);
	CHECK_TEXT(at != std::string::npos, what.c_str());
	return at == std::string::npos ? all : all.replace(at, what.size(), with);
}
/// A saw through a low-pass filter, in the form of a preset that DeluQ saves.
std::string const kSaw = R"(<?xml version="1.0" encoding="UTF-8"?>
<sound firmwareVersion="c1.4.0" earliestCompatibleFirmware="4.1.0-alpha" polyphonic="poly" voicePriority="1" mode="subtractive" modFXType="none"
	lpfMode="24dB" hpfMode="HPLadder" filterRoute="H2L" distortionMode="legacy" maxVoices="8">
	<osc1 type="saw" transpose="0" cents="0" retrigPhase="-1" />
	<osc2 type="square" transpose="-12" cents="0" retrigPhase="-1" />
	<lfo1 type="triangle" syncLevel="0" />
	<lfo2 type="triangle" syncLevel="0" />
	<unison num="1" detune="8" spread="0" />
	<delay pingPong="1" analog="0" syncLevel="7" syncType="0" />
	<defaultParams volume="0x4CCCCCA8" pan="0x00000000" lpfFrequency="0x10000000" lpfResonance="0x80000000" sampleRateReduction="0x80000000" bitCrush="0x80000000"
		noteProbability="0x7FFFFFFF" ratchetProbability="0x80000000" spreadVelocity="0x80000000">
		<envelope1 attack="0x80000000" decay="0xE6666654" sustain="0x7FFFFFFF" release="0x851EB851" />
		<patchCables>
			<patchCable source="velocity" destination="volume" polarity="bipolar" amount="0x3FFFFFE8" />
			<patchCable source="lfo1" destination="pitch" polarity="bipolar" amount="0x08000000" />
		</patchCables>
		<equalizer bass="0x00000000" treble="0x00000000" bassFrequency="0x00000000" trebleFrequency="0x00000000" />
	</defaultParams>
	<arpeggiator mode="off" syncLevel="7" arpMode="off" noteMode="up" octaveMode="up" />
</sound>
)";
std::string const kArpOff = R"(arpeggiator mode="off" syncLevel="7" arpMode="off" noteMode="up")";
std::string const kArpOn = R"(arpeggiator mode="up" syncLevel="7" arpMode="arp" noteMode="up")";

std::string whyNot(std::string const& sound, bool ducked = false) {
	std::string all;
	for (std::string const& one : bounce::delugeSynthPlays(sound, ducked).why) {
		all += (all.empty() ? "" : "; ") + one;
	}
	return all;
}
void isAudio(char const* why, std::string const& what, std::string const& with, int line) {
	STRCMP_EQUAL_LOCATION(why, whyNot(replaced(kSaw, what, with)).c_str(), with.c_str(), __FILE__, line);
}
void isNotes(std::string const& what, std::string const& with, int line) { isAudio("", what, with, line); }
#define IS_AUDIO(why, what, with) isAudio(why, what, with, __LINE__)
#define IS_NOTES(what, with) isNotes(what, with, __LINE__)
} // namespace

TEST_GROUP(DelugeSynthRule) {};

TEST(DelugeSynthRule, aPlainSoundIsNotes) {
	CHECK(bounce::delugeSynthPlays(kSaw).asNotes());
	STRCMP_EQUAL("", whyNot(kSaw).c_str());
}

TEST(DelugeSynthRule, whatBothEnginesHaveIsNotes) {
	for (char const* type : {"sine", "triangle", "square", "analogSquare", "analogSaw", "dx7"}) {
		IS_NOTES("type=\"saw\"", std::string("type=\"") + type + '"');
	}
	IS_NOTES("mode=\"subtractive\"", "mode=\"fm\"");
	IS_NOTES("mode=\"subtractive\"", "mode=\"ringmod\"");
	for (char const* filter : {"12dB", "24dBDrive", "SVF_Band", "SVF_Notch", "Off"}) {
		IS_NOTES("lpfMode=\"24dB\"", std::string("lpfMode=\"") + filter + '"');
	}
	IS_NOTES("polyphonic=\"poly\"", "polyphonic=\"legato\"");
	IS_NOTES("volume=\"0x4C", "portamento=\"0xE0000000\" compressorThreshold=\"0x40000000\" waveFold=\"0x00000000\" volume=\"0x4C");
}

TEST(DelugeSynthRule, whatTheOlderEngineLacksIsAudio) {
	IS_AUDIO("its oscillator (supersaw)", "type=\"saw\"", "type=\"supersaw\"");
	IS_AUDIO("its synth mode", "mode=\"subtractive\"", "mode=\"va\"");
	IS_AUDIO("its synth mode", "mode=\"subtractive\"", "mode=\"physical\"");
	std::string const warped = replaced(kSaw, "<unison", "<modulator1 transpose=\"0\" warp=\"bar\" ratio=\"150\" detune=\"10\" /><unison");
	STRCMP_EQUAL("its synth mode", whyNot(replaced(warped, "mode=\"subtractive\"", "mode=\"va\"")).c_str()); // and nothing more about the same
	IS_AUDIO("its lowpass gate", "lpfMode=\"24dB\"", "lpfMode=\"LPG\"");
	IS_AUDIO("its modulation effect", "modFXType=\"none\"", "modFXType=\"trio\"");
	IS_AUDIO("its stereo width", "maxVoices", "stereoWidth=\"25\" maxVoices");
	IS_AUDIO("the form of its envelopes", "<unison", "<envelope1Settings mode=\"ahd\" curve=\"32\" /><unison");
	IS_AUDIO("one of DeluQ's own synths", "maxVoices", "hostedEngine=\"303\" maxVoices");
}

TEST(DelugeSynthRule, whatItPlaysOtherwiseIsAudio) {
	IS_AUDIO("its modulation effect", "modFXType=\"none\"", "modFXType=\"chorus\"");
	std::string const chorus = replaced(replaced(kSaw, "modFXType=\"none\"", "modFXType=\"chorus\""), "volume=\"0x4C", "modFXDepth=\"0x80000000\" volume=\"0x4C");
	STRCMP_EQUAL("", whyNot(chorus).c_str()); // Without depth it adds nothing
	STRCMP_EQUAL("its modulation effect", whyNot(replaced(chorus, "destination=\"pitch\"", "destination=\"modFXDepth\"")).c_str());
	STRCMP_EQUAL("its modulation effect", whyNot(replaced(chorus, "\"chorus\"", "\"flanger\"")).c_str());
	IS_AUDIO("its DX7 engine's settings", "type=\"saw\"", "type=\"dx7\" dx7randomdetune=\"1\"");
	IS_AUDIO("an LFO in time with the song", "<lfo1 type=\"triangle\" syncLevel=\"0\"", "<lfo1 type=\"triangle\" syncLevel=\"5\"");
	IS_AUDIO("its lowered sample rate", "sampleRateReduction=\"0x80000000\"", "sampleRateReduction=\"0x00000000\"");
}

TEST(DelugeSynthRule, anLfoThatMovesNothingStandsAgainstNothing) {
	IS_NOTES("<lfo2 type=\"triangle\" syncLevel=\"0\"", "<lfo2 type=\"warbler\" syncLevel=\"0\"");
	std::string const unused = replaced(kSaw, "amount=\"0x08000000\"", "amount=\"0x00000000\"");
	STRCMP_EQUAL("", whyNot(replaced(unused, "<lfo1 type=\"triangle\" syncLevel=\"0\"", "<lfo1 type=\"sah\" syncLevel=\"5\"")).c_str());
}

TEST(DelugeSynthRule, aVoicesLfoInTimeWithTheSongIsNotes) {
	std::string const own = replaced(kSaw, "source=\"lfo1\"", "source=\"lfo2\"");
	STRCMP_EQUAL("", whyNot(replaced(own, "<lfo2 type=\"triangle\" syncLevel=\"0\"", "<lfo2 type=\"triangle\" syncLevel=\"5\"")).c_str());
}

TEST(DelugeSynthRule, aModulationWhoseDepthIsModulatedIsAudio) {
	std::string const depth = replaced(kSaw, "destination=\"volume\" polarity=\"bipolar\" amount=\"0x3FFFFFE8\" />",
	                                   "destination=\"volume\" polarity=\"bipolar\" amount=\"0x3FFFFFE8\"><depthControlledBy><patchCable source=\"lfo2\" polarity=\"bipolar\" amount=\"0x10000000\" />"
	                                   "</depthControlledBy></patchCable>");
	char const* const reason = "a modulation whose depth is modulated";
	STRCMP_EQUAL(reason, whyNot(depth).c_str());
	STRCMP_EQUAL((std::string(reason) + "; an LFO that moves by chance").c_str(), whyNot(replaced(depth, "<lfo2 type=\"triangle\"", "<lfo2 type=\"rwalk\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(depth, "amount=\"0x10000000\"", "amount=\"0x00000000\"")).c_str());
}

/// DeluQ writes "unipolar2", which the older engine takes for bipolar. X and Y have no polarity, and a cable at nothing does nothing.
TEST(DelugeSynthRule, aUnipolarModulationOfTodaysFormIsAudio) {
	IS_AUDIO("a unipolar modulation", "polarity=\"bipolar\" amount=\"0x08000000\"", "polarity=\"unipolar2\" amount=\"0x08000000\"");
	IS_NOTES("polarity=\"bipolar\" amount=\"0x08000000\"", "polarity=\"unipolar2\" amount=\"0x00000000\"");
	IS_NOTES("source=\"lfo1\" destination=\"pitch\" polarity=\"bipolar\"", "source=\"y\" destination=\"pitch\" polarity=\"unipolar2\"");
	IS_AUDIO("a unipolar modulation", "source=\"lfo1\" destination=\"pitch\" polarity=\"bipolar\"", "source=\"aftertouch\" destination=\"pitch\" polarity=\"unipolar2\"");
}

/// DeluQ runs a filter for such a cable (engine patch 0142), the older engine only if something else brings the filter in.
TEST(DelugeSynthRule, aCableToAFiltersMorphAloneIsAudio) {
	std::string const open = replaced(kSaw, "lpfFrequency=\"0x10000000\"", "lpfFrequency=\"0x7FFFFFFF\" lpfMorph=\"0x80000000\" hpfFrequency=\"0x80000000\" hpfMorph=\"0x80000000\"");
	STRCMP_EQUAL("", whyNot(open).c_str());
	char const* const reason = "a modulation of a filter's morph alone";
	for (std::string const end : {"lpf", "hpf"}) {
		std::string const moved = replaced(open, "destination=\"pitch\"", "destination=\"" + end + "Morph\"");
		STRCMP_EQUAL_TEXT(reason, whyNot(moved).c_str(), end.c_str());
		// What brings the filter in there too
		STRCMP_EQUAL_TEXT(end == "lpf" ? "a modulated low-pass filter that opens all the way" : "",
		                  whyNot(replaced(moved, "destination=\"volume\"", "destination=\"" + end + "Frequency\"")).c_str(), end.c_str());
		STRCMP_EQUAL_TEXT("", whyNot(replaced(moved, end + "Morph=\"0x80000000\"", end + "Morph=\"0x00000000\"")).c_str(), end.c_str());
		STRCMP_EQUAL_TEXT("", whyNot(replaced(moved, end == "lpf" ? "lpfFrequency=\"0x7FFFFFFF\"" : "hpfFrequency=\"0x80000000\"", end + "Frequency=\"0x00000000\"")).c_str(), end.c_str());
		STRCMP_EQUAL_TEXT("", whyNot(replaced(moved, "amount=\"0x08000000\"", "amount=\"0x00000000\"")).c_str(), end.c_str());
	}
	std::string const lpf = replaced(open, "destination=\"pitch\"", "destination=\"lpfMorph\"");
	STRCMP_EQUAL("", whyNot(replaced(lpf, "lpfMode=\"24dB\"", "lpfMode=\"24dBDrive\"")).c_str());
}

/// Pulled all the way down it sounds on in DeluQ (engine patch 0164). Before its version 0.3.0 the plugin divides by 0 there, which ends the host with it.
TEST(DelugeSynthRule, anAnalogSquareWhosePulseWidthMayGoAllTheWayDownIsAudio) {
	std::string const square = replaced(kSaw, "type=\"saw\"", "type=\"analogSquare\"");
	char const* const reason = "an analog square whose pulse width moves";
	STRCMP_EQUAL(reason, whyNot(replaced(square, "destination=\"pitch\"", "destination=\"oscAPhaseWidth\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(square, "destination=\"pitch\"", "destination=\"oscBPhaseWidth\"")).c_str());
	IS_NOTES("destination=\"pitch\"", "destination=\"oscAPhaseWidth\"");
	STRCMP_EQUAL("an analog square with its pulse width all the way down", whyNot(replaced(square, "defaultParams ", "defaultParams oscAPulseWidth=\"0x80000000\" ")).c_str());
}

/// A plain low-pass filter that is moved and comes to stand wide open is left out in DeluQ, and runs in the older engine: 0.4 dB duller at the top.
TEST(DelugeSynthRule, aModulatedLowPassThatOpensAllTheWayIsAudio) {
	char const* const reason = "a modulated low-pass filter that opens all the way";
	std::string const moved = replaced(replaced(kSaw, "destination=\"pitch\"", "destination=\"lpfFrequency\""), "lpfResonance", "lpfMorph=\"0x80000000\" lpfResonance");
	STRCMP_EQUAL("", whyNot(moved).c_str());
	std::string const open = replaced(moved, "lpfFrequency=\"0x10000000\"", "lpfFrequency=\"0x7FFFFFFF\"");
	STRCMP_EQUAL(reason, whyNot(open).c_str());
	STRCMP_EQUAL(reason, whyNot(replaced(open, "24dB", "12dB")).c_str());
	// By reckoning: three quarters of the way up, a modulation of 0x08000000 falls short, and one of 0x3FFFFFFF doesn't.
	std::string const high = replaced(moved, "lpfFrequency=\"0x10000000\"", "lpfFrequency=\"0x40000000\"");
	STRCMP_EQUAL("", whyNot(high).c_str());
	STRCMP_EQUAL(reason, whyNot(replaced(high, "amount=\"0x08000000\"", "amount=\"0x3FFFFFFF\"")).c_str());
	STRCMP_EQUAL(reason, whyNot(replaced(high, "amount=\"0x08000000\"", "amount=\"0xC0000001\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(replaced(high, "amount=\"0x08000000\"", "amount=\"0x3FFFFFFF\""), "source=\"lfo1\"", "source=\"y\"")).c_str()); // rests
	// The others run in both, and so does this one with a morph, or a resonance past the middle.
	for (std::string const mode : {"24dBDrive", "SVF_Band", "SVF_Notch"}) {
		STRCMP_EQUAL_TEXT("", whyNot(replaced(open, "24dB", mode)).c_str(), mode.c_str());
	}
	STRCMP_EQUAL("", whyNot(replaced(open, "lpfMorph=\"0x80000000\"", "lpfMorph=\"0x00000000\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(open, "lpfResonance=\"0x80000000\"", "lpfResonance=\"0x20000000\"")).c_str());
	STRCMP_EQUAL(reason, whyNot(replaced(open, "lpfResonance=\"0x80000000\"", "lpfResonance=\"0x00000000\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(kSaw, "lpfFrequency=\"0x10000000\"", "lpfFrequency=\"0x7FFFFFFF\"")).c_str());
}

/// The older engine's clicks as a note begins. Measured: the same up to the middle of its knob, 19 dB under and worse from 0x10000000 on.
TEST(DelugeSynthRule, aHighPassLadderWithMuchResonanceIsAudio) {
	char const* const reason = "the resonance of its high-pass filter";
	auto const highPass = [&](std::string const& resonance, std::string const& frequency = "0x00000000") {
		return replaced(kSaw, "lpfFrequency", "hpfFrequency=\"" + frequency + "\" hpfMorph=\"0x80000000\" hpfResonance=\"" + resonance + "\" lpfFrequency");
	};
	STRCMP_EQUAL("", whyNot(highPass("0x80000000")).c_str());
	STRCMP_EQUAL("", whyNot(highPass("0x00000000")).c_str());
	STRCMP_EQUAL(reason, whyNot(highPass("0x10000000")).c_str());
	STRCMP_EQUAL(reason, whyNot(replaced(highPass("0x80000000"), "destination=\"pitch\"", "destination=\"hpfResonance\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(highPass("0x10000000"), "HPLadder", "SVF_Band")).c_str());
	STRCMP_EQUAL("", whyNot(highPass("0x10000000", "0x80000000")).c_str()); // off
	STRCMP_EQUAL(reason, whyNot(replaced(highPass("0x10000000", "0x80000000"), "destination=\"pitch\"", "destination=\"hpfFrequency\"")).c_str());
}

/// WARBLE and DIMENSION say since when they are quieter.
TEST(DelugeSynthRule, aModulationEffectsVersionIsNoReasonOfItsOwn) {
	IS_AUDIO("its modulation effect", "modFXType=\"none\"", "modFXType=\"dimension\" modFXVersion=\"2\"");
}

TEST(DelugeSynthRule, theSmoothDistortionCountsOnlyWhereItDistorts) {
	std::string const smooth = replaced(kSaw, "distortionMode=\"legacy\"", "distortionMode=\"smooth\"");
	STRCMP_EQUAL("", whyNot(smooth).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(smooth, "maxVoices", "clippingAmount=\"6\" maxVoices")).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(smooth, "volume=\"0x4C", "saturation=\"0x20000000\" volume=\"0x4C")).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(smooth, "bitCrush=\"0x80000000\"", "bitCrush=\"0x00000000\"")).c_str());
	IS_NOTES("maxVoices", "clippingAmount=\"6\" maxVoices");
}

TEST(DelugeSynthRule, saturationAloneDefaultsToSmooth) {
	std::string const old = replaced(kSaw, "distortionMode=\"legacy\"", "");
	STRCMP_EQUAL("", whyNot(replaced(old, "defaultParams ", "defaultParams saturation=\"0x80000000\" ")).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(old, "defaultParams ", "defaultParams saturation=\"0x20000000\" ")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(old, "maxVoices", "clippingAmount=\"6\" maxVoices")).c_str());
	IS_NOTES("defaultParams ", "defaultParams saturation=\"0x20000000\" ");
	IS_AUDIO("its distortion mode", "distortionMode=\"legacy\"", "distortionMode=\"new\"");
}

TEST(DelugeSynthRule, anArpeggiatorThatPlaysByChanceIsAudio) {
	std::string const arp = replaced(kSaw, kArpOff, kArpOn);
	STRCMP_EQUAL("", whyNot(arp).c_str());
	STRCMP_EQUAL("the order of its arpeggiator's notes", whyNot(replaced(arp, "noteMode=\"up\"", "noteMode=\"random\"")).c_str());
	STRCMP_EQUAL("notes of its that come by chance", whyNot(replaced(arp, "ratchetProbability=\"0x80000000\"", "ratchetProbability=\"0x00000000\"")).c_str());
	STRCMP_EQUAL("its arpeggiator, which isn't in time with the song", whyNot(replaced(arp, "syncLevel=\"7\" arpMode", "syncLevel=\"0\" arpMode")).c_str());
	STRCMP_EQUAL("its arpeggiator's pattern, made anew each time it is loaded", whyNot(replaced(arp, "noteMode=\"up\"", "noteMode=\"pattern\"")).c_str());
	STRCMP_EQUAL("", whyNot(replaced(arp, "noteMode=\"up\"", "noteMode=\"pattern\" notePattern=\"0001020304050607\"")).c_str());
	STRCMP_EQUAL("a setting nobody has compared (newStep)", whyNot(replaced(arp, "noteMode=\"up\"", "noteMode=\"up\" newStep=\"1\"")).c_str());
	// While it is off its own chances are never taken.
	IS_NOTES("ratchetProbability=\"0x80000000\"", "ratchetProbability=\"0x00000000\"");
	IS_AUDIO("notes of its that come by chance", "noteProbability=\"0x7FFFFFFF\"", "noteProbability=\"0x00000000\"");
}

TEST(DelugeSynthRule, aSampledSoundNamesItsFiles) {
	std::string const zone = "<zone startSamplePos=\"0\" endSamplePos=\"66150\" />";
	std::string const sampled = replaced(kSaw, "<osc1 type=\"saw\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" />",
	                                     "<osc1 type=\"sample\" loopMode=\"2\" reversed=\"0\" timeStretchEnable=\"0\" timeStretchAmount=\"0\"><sampleRanges>"
	                                     "<sampleRange rangeTopNote=\"54\" fileName=\"SAMPLES/LOW.WAV\" transpose=\"5\">" + zone + "</sampleRange><sampleRange fileName=\"SAMPLES/HIGH.WAV\">" + zone
	                                         + "</sampleRange></sampleRanges></osc1>");
	auto const verdict = bounce::delugeSynthPlays(sampled);
	STRCMP_EQUAL("", whyNot(sampled).c_str());
	CHECK_EQUAL(2, verdict.samples.size());
	STRCMP_EQUAL("SAMPLES/LOW.WAV", verdict.samples[0].c_str());
	STRCMP_EQUAL("SAMPLES/HIGH.WAV", verdict.samples[1].c_str());
	STRCMP_EQUAL("how its sample repeats", whyNot(replaced(sampled, "loopMode=\"2\"", "loopMode=\"4\"")).c_str());
	STRCMP_EQUAL("its sample's crossfade", whyNot(replaced(sampled, "reversed", "loopCrossfadeMs=\"50\" reversed")).c_str());
	STRCMP_EQUAL("its sample's time stretching", whyNot(replaced(sampled, "timeStretchEnable=\"0\"", "timeStretchEnable=\"1\"")).c_str());
	STRCMP_EQUAL("samples of its that take turns", whyNot(replaced(sampled, zone, zone + "<roundRobinAlternates />")).c_str());
	STRCMP_EQUAL("a setting nobody has compared (newPart)", whyNot(replaced(sampled, zone, zone + "<newPart />")).c_str());
}

TEST(DelugeSynthRule, whatComesFromOutsideOrMovesIsAudio) {
	std::string const duckable = replaced(kSaw, "source=\"lfo1\" destination=\"pitch\"", "source=\"compressor\" destination=\"volumePostReverbSend\"");
	STRCMP_EQUAL("", whyNot(duckable).c_str());
	STRCMP_EQUAL("the ducking by other tracks", whyNot(duckable, true).c_str());
	STRCMP_EQUAL("", whyNot(kSaw, true).c_str());
	// Its own notes duck it: the plugin has hits in time with the song there, which DeluQ hasn't.
	STRCMP_EQUAL("the ducking by its own notes", whyNot(replaced(duckable, "maxVoices", "sideChainSend=\"2147483647\" maxVoices")).c_str());
	IS_NOTES("maxVoices", "sideChainSend=\"2147483647\" maxVoices");
	IS_AUDIO("a setting of its that is another by chance with each note", "source=\"lfo1\"", "source=\"random\"");
	IS_AUDIO("its reverb send moves", "destination=\"pitch\"", "destination=\"reverbAmount\"");
	IS_AUDIO("a setting of its that moves in the clip", "pan=\"0x00000000\"", "pan=\"0x000000002000000000000060\"");
	IS_AUDIO("a setting of its that moves in the clip", "decay=\"0xE6666654\"", "decay=\"0xE66666542000000000000060\"");
}

TEST(DelugeSynthRule, whatNobodyComparedIsAudio) {
	IS_AUDIO("a setting nobody has compared (newThing)", "maxVoices", "newThing=\"1\" maxVoices");
	IS_AUDIO("a setting nobody has compared (newKnob)", "volume=\"0x4C", "newKnob=\"0x00000000\" volume=\"0x4C");
	IS_AUDIO("a setting nobody has compared (newPart)", "<unison", "<newPart a=\"1\" b=\"2\" /><unison");
	IS_AUDIO("a setting nobody has compared (newWay)", "<osc2 ", "<osc2 newWay=\"1\" ");
	IS_AUDIO("a setting that is moved there (newPlace)", "destination=\"pitch\"", "destination=\"newPlace\"");
	IS_AUDIO("what moves its settings", "source=\"lfo1\"", "source=\"newSource\"");
}

TEST(DelugeSynthRule, anUnknownChildIsAudioEvenWhenIdle) {
	for (std::string const tag : {"osc1", "unison", "lfo1", "lfo2", "delay", "arpeggiator", "patchCable", "envelope1", "equalizer"}) {
		size_t const end = kSaw.find("/>", kSaw.find("<" + tag + " "));
		std::string const sound = std::string(kSaw).replace(end, 2, "><newPart /></" + tag + ">");
		STRCMP_EQUAL_TEXT("a setting nobody has compared (newPart)", whyNot(sound).c_str(), tag.c_str());
	}
	IS_AUDIO("a setting nobody has compared (newPart)", "<unison", "<sidechain><newPart /></sidechain><unison");
	IS_AUDIO("a setting nobody has compared (newPart)", "<unison", "<modKnobs><modKnob><newPart /></modKnob></modKnobs><unison");
	IS_AUDIO("a setting nobody has compared (newPart)", "<patchCables>", "<patchCables newPart=\"1\">");
	IS_AUDIO("a setting nobody has compared (newPart)", "amount=\"0x3FFFFFE8\" />", "amount=\"0\"><depthControlledBy newPart=\"1\" /></patchCable>");
}

TEST(DelugeSynthRule, aNameThatOnlyLooksFamiliarIsAudio) {
	IS_AUDIO("a setting nobody has compared (envelope5)", "<envelope1 ", "<envelope5 ");
	IS_AUDIO("a setting nobody has compared (lfo5)", "<lfo2 ", "<lfo5 ");
	IS_AUDIO("a setting nobody has compared (lastLockedNew)", kArpOff, kArpOff + " lastLockedNew=\"0\"");
	IS_AUDIO("a setting nobody has compared (hostedControl9)", "defaultParams ", "defaultParams hostedControl9=\"0x00000000\" ");
}

TEST(DelugeSynthRule, anUnknownValueIsAudioEvenWhenIdle) {
	IS_NOTES("polarity=\"bipolar\"", "polarity=\"unipolar\"");
	IS_AUDIO("a patch cable's polarity", "polarity=\"bipolar\" amount=\"0x3FFFFFE8\"", "polarity=\"new\" amount=\"0x00000000\"");
	IS_AUDIO("an LFO's shape", "<lfo2 type=\"triangle\"", "<lfo2 type=\"new\"");
	IS_AUDIO("a setting nobody has compared (syncType)", "syncType=\"0\"", "syncType=\"99\"");
	IS_AUDIO("a setting nobody has compared (detune)", "detune=\"8\"", "detune=\"new\"");
	IS_AUDIO("a setting nobody has compared (pan)", "pan=\"0x00000000\"", "pan=\"new\"");
	IS_AUDIO("a setting nobody has compared (analog)", "analog=\"0\"", "analog=\"2\"");
	IS_AUDIO("what moves its settings", "source=\"lfo1\" destination=\"pitch\" polarity=\"bipolar\" amount=\"0x08000000\"", "source=\"new\" destination=\"pitch\" amount=\"0x00000000\"");
	IS_AUDIO("its arpeggiator's velocity", kArpOff, kArpOff + " mpeVelocity=\"new\"");
	IS_AUDIO("its arpeggiator's chords", kArpOff, kArpOff + " chordType=\"new\"");
}

TEST(DelugeSynthRule, theWritersRangesAndKnobAssignmentsAreKnown) {
	IS_AUDIO("a setting nobody has compared (voicePriority)", "voicePriority=\"1\"", "voicePriority=\"3\"");
	IS_AUDIO("a setting nobody has compared (num)", "num=\"1\"", "num=\"9\"");
	IS_AUDIO("a setting nobody has compared (spread)", "spread=\"0\"", "spread=\"51\"");
	IS_AUDIO("a setting nobody has compared (warbleVersion)", "<lfo2 ", "<lfo2 warbleVersion=\"99\" ");
	IS_AUDIO("a setting nobody has compared (controlsParam)", "<unison", R"(<modKnobs><modKnob controlsParam="new" /></modKnobs><unison)");
	IS_AUDIO("a setting nobody has compared (patchAmountFromSource)", "<unison", R"(<modKnobs><modKnob controlsParam="pan" patchAmountFromSource="new" /></modKnobs><unison)");
}

TEST(DelugeSynthRule, theOtherDx7EngineAndLinearInterpolationAreAudio) {
	IS_NOTES("type=\"saw\"", "type=\"dx7\" dx7enginemode=\"0\"");
	IS_AUDIO("its DX7 engine's settings", "type=\"saw\"", "type=\"dx7\" dx7enginemode=\"1\"");
	IS_AUDIO("its sample's linear interpolation", "type=\"saw\"", "type=\"sample\" linearInterpolation=\"1\" fileName=\"A.WAV\"");
}

TEST(DelugeSynthRule, onlyThePlainArpeggiatorSettingsPass) {
	IS_NOTES(kArpOff, kArpOn + R"( stepRepeat="1" chordType="0" mpeVelocity="off")");
	IS_AUDIO("its arpeggiator's chords", kArpOff, kArpOn + " chordType=\"3\"");
	IS_AUDIO("its arpeggiator's repeated steps", kArpOff, kArpOn + " stepRepeat=\"3\"");
	IS_AUDIO("its arpeggiator's velocity", kArpOff, kArpOn + " mpeVelocity=\"y\"");
	std::string const arp = replaced(kSaw, kArpOff, kArpOn);
	for (std::string const name : {"rhythm", "sequenceLength"}) {
		char const* const why = name == "rhythm" ? "its arpeggiator's rhythm" : "its arpeggiator's sequence length";
		IS_AUDIO(why, kArpOff, kArpOn + " " + name + "=\"0xA0000000\"");
		STRCMP_EQUAL(why, whyNot(replaced(arp, "defaultParams ", "defaultParams " + name + "=\"0xA0000000\" ")).c_str());
	}
}

/// The firmware gives its synths cables from aftertouch and Y, which rest at nothing: the caller refuses the notes that move them.
TEST(DelugeSynthRule, cablesFromPressureAndYAtRestAreNotes) {
	IS_NOTES("source=\"lfo1\"", "source=\"aftertouch\"");
	IS_NOTES("source=\"lfo1\"", "source=\"y\"");
	IS_AUDIO("what moves its settings", "source=\"lfo1\"", "source=\"x\"");
}

TEST(DelugeSynthRule, everyReasonIsGivenOnce) {
	std::string const both = replaced(replaced(kSaw, "lpfMode=\"24dB\"", "lpfMode=\"LPG\""), "type=\"saw\"", "type=\"supersaw\"");
	STRCMP_EQUAL("its lowpass gate; its oscillator (supersaw)", whyNot(both).c_str());
	STRCMP_EQUAL("its oscillator (supersaw)", whyNot(replaced(replaced(kSaw, "type=\"saw\"", "type=\"supersaw\""), "type=\"square\"", "type=\"supersaw\"")).c_str());
}

TEST(DelugeSynthRule, aClipsOwnSettingsComeBeforeThePresets) {
	std::string const arp = R"(<arpeggiator mode="up" syncLevel="6" arpMode="arp" noteMode="random" octaveMode="up" />)";
	std::string const params = R"(<soundParams volume="0x4CCCCCA8" sampleRateReduction="0x00000000" noteProbability="0x7FFFFFFF" />)";
	STRCMP_EQUAL("the order of its arpeggiator's notes", whyNot(kSaw + arp).c_str());
	STRCMP_EQUAL("its lowered sample rate", whyNot(kSaw + params).c_str());
}

TEST(DelugeSynthRule, valuesInTagsOfTheirOwnAreReadAsAttributes) {
	IS_AUDIO("its lowpass gate", "lpfMode=\"24dB\" hpfMode=\"HPLadder\" filterRoute=\"H2L\" distortionMode=\"legacy\" maxVoices=\"8\">",
	         "maxVoices=\"8\">\n<lpfMode>LPG</lpfMode>\n<hpfMode>\nHPLadder\n</hpfMode>");
}

TEST(DelugeSynthRule, damagedTextIsAudio) {
	for (size_t length = 0; length < kSaw.size() - 9; length += 7) {
		CHECK_TEXT(!bounce::delugeSynthPlays(std::string_view(kSaw).substr(0, length)).asNotes(), kSaw.substr(0, length).c_str());
	}
	STRCMP_EQUAL("a sound that can't be read", whyNot("").c_str());
	STRCMP_EQUAL("a sound that can't be read", whyNot("<sound><osc1></sound>").c_str());
	STRCMP_EQUAL("a sound that can't be read", whyNot("<sound mode=\"subtractive\" />").c_str());
	IS_AUDIO("a sound that can't be read", "type=\"saw\"", "type=\"new\" type=\"saw\"");
	IS_AUDIO("a sound that can't be read", "type=\"saw\"", "type=\"\"");
	IS_AUDIO("a sound that can't be read", "<patchCables>", "<patchCables /><patchCables>");
	IS_AUDIO("a sound that can't be read", "<unison", "<osc1 type=\"saw\">new</osc1><unison");
	std::string deep;
	for (int i = 0; i < 100000; i++) {
		deep += "<a>";
	}
	STRCMP_EQUAL("a sound that can't be read", whyNot(deep).c_str());
}

/// A song that the bounce's own tests play: every setting that the firmware writes for a plain synth is one the rule knows.
TEST(DelugeSynthRule, aSongsSynthIsNotes) {
	std::ifstream file(BOUNCE_TEST_SOURCE_DIR "/BOUNCESAW.XML", std::ios::binary);
	std::string const song{std::istreambuf_iterator<char>(file), {}};
	auto const part = [&](char const* from, char const* to, size_t after) {
		size_t const at = song.find(from, after);
		size_t const end = song.find(to, at);
		CHECK_TEXT(at != std::string::npos && end != std::string::npos, from);
		return song.substr(at, end + std::string_view(to).size() - at);
	};
	size_t const clips = song.find("<sessionClips>");
	std::string const sound = part("<sound\n", "</sound>", 0) + part("<soundParams", "</soundParams>", clips) + part("<arpeggiator", "/>", clips);
	STRCMP_EQUAL("", whyNot(sound).c_str());
}

namespace {
std::string const kInstrument = R"(<sound presetName="0" presetFolder="SYNTHS" mode="subtractive" modFXType="none"><osc1 type="saw" /><osc2 type="square" /></sound>)";
std::string const kLayered = R"(<soundParams>
	<patchCables><patchCable source="velocity" destination="volume" polarity="bipolar" amountLayered="1:3FFFFFE8" /></patchCables>
	<layeredUnpatchedParams saturation="1:80000000" />
	<layeredPatchedParams oscAVolume="1:7FFFFFFF" volumePostFX="1:4CCCCCA8" pan="1:12345678" />
</soundParams>)";
} // namespace

TEST(DelugeSynthRule, layeredSettingsNeedThePresetWriter) {
	char const* const reason = "its layered song settings need the preset writer";
	STRCMP_EQUAL(reason, whyNot(kInstrument + kLayered).c_str());
	IS_AUDIO(reason, "amount=\"0x3FFFFFE8\"", "amountLayered=\"1:3FFFFFE8\"");
	IS_AUDIO(reason, "<envelope1 ", "<layeredPatchedParams pan=\"1:12345678\" /><envelope1 ");
	IS_AUDIO(reason, "<envelope1 ", "<layeredUnpatchedParams saturation=\"1:80000000\" /><envelope1 ");
}

#ifdef IN_UNIT_TESTS
TEST(DelugeSynthRule, thePresetWriterGivesThePluginTheClipsSound) {
	using sampled_song::SongFile;
	std::string const clip = R"(<instrumentClip instrumentPresetName="0" instrumentPresetFolder="SYNTHS" isPlaying="1" length="384" section="0">)"
	                         + kLayered + "<noteRows>" + SongFile::row(60, {{0, 48}}) + "</noteRows></instrumentClip>";
	char folder[] = "/tmp/synth-rule-XXXXXX";
	CHECK(mkdtemp(folder) != nullptr);
	std::string const path(folder);
	std::ofstream(path + "/SAW.XML") << SongFile().track(kInstrument, clip).text();
	auto const result = bounce::run({.card = bounceTestCard(), .songFile = path + "/SAW.XML", .out = path + "/SAW.WAV", .bars = 0.25});
	std::filesystem::remove_all(path);
	CHECK_TEXT(result.ok, result.error.c_str());
	LONGS_EQUAL(1, currentSong->sessionClips.getNumElements());
	auto* loaded = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
	struct Preset : XMLSerializer {
		std::string text;
		void write(char const* piece) override { text += piece; }
	} preset;
	preset.writeOpeningTagBeginning("sound");
	static_cast<SoundInstrument*>(loaded->output)->writeDataToFile(preset, loaded, currentSong);
	preset.writeClosingTag("sound");
	STRCMP_CONTAINS("<defaultParams", preset.text.c_str());
	STRCMP_CONTAINS("pan=\"0x12345678\"", preset.text.c_str());
	STRCMP_CONTAINS("amount=\"0x3FFFFFE8\"", preset.text.c_str());
	STRCMP_EQUAL("", whyNot(preset.text).c_str());
}
#endif
