// Which of the Deluge's own sounds go into a set for Live as notes with the DelugeSynth plugin (deluge_synth_rule.h). The rule reads text, so no engine runs here.
// What each case is held against is in the pull request of 2026-12-31: both engines' renders of one sound a feature.
// CppUTest makes "new" a macro, which the headers of containers don't stand: they come first.
#include "deluge_synth_rule.h"
#include <fstream>
#include <iterator>
#include <string>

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
	IS_AUDIO("its lowpass gate", "lpfMode=\"24dB\"", "lpfMode=\"LPG\"");
	IS_AUDIO("its modulation effect", "modFXType=\"none\"", "modFXType=\"trio\"");
	IS_AUDIO("its stereo width", "maxVoices", "stereoWidth=\"25\" maxVoices");
	IS_AUDIO("the form of its envelopes", "<unison", "<envelope1Settings mode=\"ahd\" curve=\"32\" /><unison");
	IS_AUDIO("it is one of DeluQ's own synths", "maxVoices", "hostedEngine=\"303\" maxVoices");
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

TEST(DelugeSynthRule, anLfoThatOnlySetsACablesDepthCounts) {
	std::string const depth = replaced(kSaw, "destination=\"volume\" polarity=\"bipolar\" amount=\"0x3FFFFFE8\" />",
	                                   "destination=\"volume\" polarity=\"bipolar\" amount=\"0x3FFFFFE8\"><depthControlledBy><patchCable source=\"lfo2\" polarity=\"bipolar\" amount=\"0x10000000\" />"
	                                   "</depthControlledBy></patchCable>");
	STRCMP_EQUAL("", whyNot(depth).c_str());
	STRCMP_EQUAL("an LFO that moves by chance", whyNot(replaced(depth, "<lfo2 type=\"triangle\"", "<lfo2 type=\"rwalk\"")).c_str());
}

TEST(DelugeSynthRule, theSmoothDistortionCountsOnlyWhereItDistorts) {
	std::string const smooth = replaced(kSaw, "distortionMode=\"legacy\"", "distortionMode=\"smooth\"");
	STRCMP_EQUAL("", whyNot(smooth).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(smooth, "maxVoices", "clippingAmount=\"6\" maxVoices")).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(smooth, "volume=\"0x4C", "saturation=\"0x20000000\" volume=\"0x4C")).c_str());
	STRCMP_EQUAL("its smooth distortion", whyNot(replaced(smooth, "bitCrush=\"0x80000000\"", "bitCrush=\"0x00000000\"")).c_str());
	IS_NOTES("maxVoices", "clippingAmount=\"6\" maxVoices");
}

TEST(DelugeSynthRule, anArpeggiatorIsNotesUnlessItPlaysByChance) {
	std::string const arp = replaced(kSaw, kArpOff, R"(arpeggiator mode="up" syncLevel="7" arpMode="arp" noteMode="up")");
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
}

TEST(DelugeSynthRule, whatComesFromOutsideOrMovesIsAudio) {
	std::string const duckable = replaced(kSaw, "source=\"lfo1\" destination=\"pitch\"", "source=\"compressor\" destination=\"volumePostReverbSend\"");
	STRCMP_EQUAL("", whyNot(duckable).c_str());
	STRCMP_EQUAL("other tracks duck it", whyNot(duckable, true).c_str());
	STRCMP_EQUAL("", whyNot(kSaw, true).c_str());
	// Its own notes duck it: the plugin has hits in time with the song there, which DeluQ hasn't.
	STRCMP_EQUAL("it ducks itself", whyNot(replaced(duckable, "maxVoices", "sideChainSend=\"2147483647\" maxVoices")).c_str());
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
	STRCMP_EQUAL("its sound can't be read", whyNot("").c_str());
	STRCMP_EQUAL("its sound can't be read", whyNot("<sound><osc1></sound>").c_str());
	STRCMP_EQUAL("its sound can't be read", whyNot("<sound mode=\"subtractive\" />").c_str());
	std::string deep;
	for (int i = 0; i < 100000; i++) {
		deep += "<a>";
	}
	STRCMP_EQUAL("its sound can't be read", whyNot(deep).c_str());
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
	STRCMP_EQUAL("", whyNot(part("<sound\n", "</sound>", 0) + part("<soundParams", "</soundParams>", clips) + part("<arpeggiator", "/>", clips)).c_str());
}
