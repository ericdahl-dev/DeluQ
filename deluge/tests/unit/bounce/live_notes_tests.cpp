// A synth track as notes for a plugin in the set for Live (track_notes.h, plugin_sound.h), DeluQ's own or DelugeSynth, through the bounce's interface: a song in, a folder
// out, whose set and report are read back. The plugins and Live aren't here: the form is that of a set that Live 12.4.16 saved itself, with another
// VST3 instrument on its tracks.
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include "drum/drum_hosted.h"
#include "exported_audio.h"
#include "exported_set.h"
#include "exported_songs.h"
#include "hosted_slot.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
namespace fs = std::filesystem;
using exported::addClip;
using exported::note;
using exported::replace;
using exported::row;
using exported::Tag;
using sampled_song::SongFile;

constexpr char const* k303 = "hostedEngine=\"303\" hostedRecord=\"4f333033014050502d5a00406000017f07\" hostedSoundRevision=\"1\" hostedVoices=\"1\"";
constexpr char const* kDrum = "hostedEngine=\"drum\"";

/// A song of one track with DeluQ's own 303, at 480 BPM so that it is soon rendered.
std::string acid(std::string const& rows, int ticks = 384, char const* synth = k303) {
	return SongFile(480).hosted(synth, rows, ticks).text();
}

/// One of the Deluge's own synths, a sine.
std::string sine(std::string const& rows, std::string const& mode = "subtractive") {
	return SongFile(480).synth("type=\"sine\" retrigPhase=\"0\"", "", rows, 384, "mode=\"" + mode + "\"").text();
}

/// With these cables in the clip's sound, each as cable() makes it.
std::string withCables(std::string song, std::string const& cables) {
	replace(song, "</soundParams>", "<patchCables>\n" + cables + "</patchCables>\n</soundParams>");
	return song;
}
/// `inside`: the cables that set how deep it goes
std::string cable(std::string const& source, std::string const& destination, std::string const& more = "", std::string const& inside = "") {
	return "<patchCable source=\"" + source + "\"" + (destination.empty() ? "" : " destination=\"" + destination + "\"") + " " + more
	       + (more.find("amount=") == std::string::npos && more.find("absent=") == std::string::npos ? " amount=\"0x20000000\"" : "")
	       + (inside.empty() ? " />\n" : ">\n<depthControlledBy>\n" + inside + "</depthControlledBy>\n</patchCable>\n");
}
/// The song's first synth with more attributes, or other values of those it has.
std::string withSound(std::string song, std::string const& attributes) {
	replace(song, "<sound ", "<sound " + attributes + " ");
	return song;
}
std::string withParams(std::string song, std::string const& attributes) {
	replace(song, "<soundParams ", "<soundParams " + attributes + " ");
	return song;
}
constexpr char const* kMoves = "0x0000000010000000000000C020000000000000C0"; ///< A parameter that moves in the clip

std::string drumRecord(hosted::Drum::Param param, int value) {
	hosted::Slot drum;
	drum.set(hosted::Kind::DRUM);
	drum->setParam(param, value);
	char record[hosted::Slot::kMaxRecordText];
	CHECK(drum.recordText(record) != 0);
	return record;
}

std::string drumSong(std::string const& record) {
	return SongFile(480).hosted(std::string(kDrum) + " hostedRecord=\"" + record + "\"", row(60, note(0, 24))).text();
}

/// "at length key velocity; " for each, in quarter notes, by key and time as the set has them.
std::string notesIn(Tag const& clip) {
	std::string all;
	for (Tag const& key : clip.at("Notes/KeyTracks").inside) {
		for (Tag const& one : key.at("Notes").inside) {
			all += one.attribute("Time") + " " + one.attribute("Duration") + " " + key.value("MidiKey") + " " + one.attribute("Velocity") + "; ";
		}
	}
	return all;
}
Tag const* midiClipIn(Tag const& track, size_t scene) {
	Tag const& slot = track.at("DeviceChain/MainSequencer/ClipSlotList").inside.at(scene).at("ClipSlot");
	return slot.inside.empty() ? nullptr : &slot.at("Value/MidiClip");
}
} // namespace

TEST_GROUP(LiveNotes) {
	fs::path share;
	std::string text; ///< The set's, with the plugin's state taken out of it: that is text in a tag, which the reader refuses
	std::vector<std::string> states;
	void setup() override {
		char name[] = "/tmp/live-notes-XXXXXX";
		share = mkdtemp(name);
	}
	void teardown() override { fs::remove_all(share); }

	Tag setOf(std::string const& song, bool withNotes = true) {
		fs::remove_all(share / "OUT");
		std::ofstream(share / "SONG.XML", std::ios::binary) << song;
		auto const result = bounce::run({.card = bounceTestCard(), .songFile = (share / "SONG.XML").string(), .tracks = (share / "OUT").string(), .clips = true,
		                                 .withNotes = withNotes, .bars = 0.25, .tailSeconds = 0});
		CHECK_TEXT(result.ok, result.error.c_str());
		text = exported::unzipped(exported::bytesOf(share / "OUT" / "SONG.als"));
		states.clear();
		std::string const open = "<ProcessorState>";
		for (size_t at = 0; (at = text.find(open, at)) != std::string::npos;) {
			at += open.size();
			size_t const end = text.find("</ProcessorState>", at);
			std::string digits;
			for (char const c : text.substr(at, end - at)) {
				digits += std::isxdigit(uint8_t(c)) != 0 ? std::string(1, c) : "";
			}
			std::string state;
			for (size_t i = 0; i + 1 < digits.size(); i += 2) {
				state += char(std::strtoul(digits.substr(i, 2).c_str(), nullptr, 16));
			}
			states.push_back(state);
			text.erase(at, end - at);
		}
		return exported::readXml(text);
	}
	std::string report() { return exported::bytesOf(share / "OUT" / "REPORT.TXT"); }
	void reports(std::string const& what) {
		std::string const all = report();
		CHECK_TEXT(all.find(what) != std::string::npos, (what + "\nisn't in:\n" + all).c_str());
	}
	/// The song's one track is audio, and the report says why.
	void isAudioSince(std::string const& why, std::string const& song) {
		Tag const set = setOf(song);
		STRCMP_EQUAL_TEXT("AudioTrack", set.at("LiveSet/Tracks").inside.at(0).name.c_str(), why.c_str());
		CHECK_TEXT(states.empty(), why.c_str());
		reports("    - audio, since " + why + "\n");
	}
	void isNotes(std::string const& what, std::string const& song) {
		Tag const set = setOf(song);
		STRCMP_EQUAL_TEXT("MidiTrack", set.at("LiveSet/Tracks").inside.at(0).name.c_str(), (what + "\n" + report()).c_str());
	}
	/// The song's one track is audio, since this moves in its clip.
	void isAudioSinceItMoves(std::string const& name, std::string const& song) {
		Tag const set = setOf(song);
		STRCMP_EQUAL_TEXT("AudioTrack", set.at("LiveSet/Tracks").inside.at(0).name.c_str(), name.c_str());
		reports("    - audio, since " + name + " moves in the clip, and the plugin takes a knob's place only now and then\n");
	}
	void drumIsAudioWith(hosted::Drum::Param param) {
		std::string const record = drumRecord(param, 90);
		STRNCMP_EQUAL("4452554d03", record.c_str(), 10);
		isAudioSince("the plugin doesn't play its newer DRUM noise or EQ settings as DeluQ does", drumSong(record));
	}
	Tag const& stateRead(Tag& into) {
		LONGS_EQUAL(1, states.size());
		into = exported::readXml(states[0]);
		return into;
	}
};

TEST(LiveNotes, ATrackWithASynthOfOursIsItsNotesAndThePluginWithItsSound) {
	std::string song = acid(row(33, note(0, 48) + note(96, 24)) + row(45, note(48, 60)));
	addClip(song, row(36, note(192, 96)), 768, 1);
	Tag const set = setOf(song);
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	LONGS_EQUAL(1, tracks.size());
	Tag const& track = tracks[0];
	STRCMP_EQUAL_TEXT("MidiTrack", track.name.c_str(), report().c_str());
	STRCMP_EQUAL("AudioOut/Main", track.value("DeviceChain/AudioOutputRouting/Target").c_str());
	STRCMP_EQUAL("1", track.value("DeviceChain/Mixer/Volume/Manual").c_str());

	Tag const* const first = midiClipIn(track, 0);
	CHECK(first != nullptr);
	STRCMP_EQUAL("0 0.5 33 100; 1 0.25 33 100; 0.5 0.625 45 100; ", notesIn(*first).c_str());
	STRCMP_EQUAL("4", first->value("Loop/LoopEnd").c_str());
	STRCMP_EQUAL("true", first->value("Loop/LoopOn").c_str());
	Tag const* const second = midiClipIn(track, 1);
	CHECK(second != nullptr);
	STRCMP_EQUAL("2 1 36 100; ", notesIn(*second).c_str());
	STRCMP_EQUAL("8", second->value("Loop/LoopEnd").c_str());

	// The plugin, by its class ID ABCDEF01 9182FAEB 446C7571 446C7131, and its knobs by the numbers that JUCE makes of 10001 to 10008.
	Tag const& device = track.at("DeviceChain/DeviceChain/Devices/PluginDevice");
	Tag const& info = device.at("PluginDesc/Vst3PluginInfo");
	for (Tag const* uid : {&info.at("Uid"), &info.at("Preset/Vst3Preset/Uid")}) {
		STRCMP_EQUAL("-1412567295", uid->value("Fields.0").c_str());
		STRCMP_EQUAL("-1853687061", uid->value("Fields.1").c_str());
		STRCMP_EQUAL("1147958641", uid->value("Fields.2").c_str());
		STRCMP_EQUAL("1147957553", uid->value("Fields.3").c_str());
	}
	auto const& parameters = device.at("ParameterList").inside;
	LONGS_EQUAL(128, parameters.size());
	STRCMP_EQUAL("46730162", parameters[0].value("ParameterId").c_str());
	STRCMP_EQUAL("46730169", parameters[7].value("ParameterId").c_str());
	STRCMP_EQUAL("-1", parameters[8].value("ParameterId").c_str());

	Tag state;
	stateRead(state);
	STRCMP_EQUAL("delugeVstState", state.name.c_str());
	STRCMP_EQUAL("0", state.attribute("patchName").c_str()); // the track's name
	STRCMP_EQUAL("303", state.at("sound").attribute("hostedEngine").c_str());
	STRCMP_EQUAL("4f333033014050502d5a00406000017f07", state.at("sound").attribute("hostedRecord").c_str());

	// The audio is there all the same.
	CHECK(fs::exists(share / "OUT" / "Clips" / "01 0 - SECTION 1.WAV"));
	CHECK(fs::exists(share / "OUT" / "Clips" / "01 0 - SECTION 2.WAV"));
	reports("  1 0: notes for the DeluQ plugin (303), 2 looping clips\n");
	reports("Tracks with notes need the DeluQ plugin");
	reports("  SECTION 1: 1 clip\n  SECTION 2: 1 clip\n");
}

TEST(LiveNotes, EveryTargetInTheSetHasANumberOfItsOwn) {
	Tag const set = setOf(SongFile(480).hosted(k303, row(33, note(0, 48))).hosted(kDrum, row(60, note(0, 24))).text());
	LONGS_EQUAL(2, states.size());
	std::set<int> ids;
	int const next = std::atoi(set.value("LiveSet/NextPointeeId").c_str());
	set.each([&](Tag const& tag) {
		if (tag.name == "Pointee" || tag.name.ends_with("AutomationTarget") || tag.name.ends_with("ModulationTarget") || tag.name.starts_with("ControllerTargets.")) {
			int const id = std::atoi(tag.attribute("Id").c_str());
			CHECK_TEXT(ids.insert(id).second && id > 0 && id < next, tag.name.c_str());
		}
	});
}

TEST(LiveNotes, NotAskedForThereAreNoNotes) {
	CHECK_FALSE(bounce::Options{}.withNotes);
	Tag const set = setOf(acid(row(33, note(0, 48))), false);
	STRCMP_EQUAL("AudioTrack", set.at("LiveSet/Tracks").inside.at(0).name.c_str());
	CHECK(states.empty());
	reports("  1 0: audio, 1 looping clip\n");
	CHECK(report().find("plugin") == std::string::npos);
}

// A row of three beats and one of four come round after twelve; a note in one round of two after two bars.
TEST(LiveNotes, RowsWithLengthsOfTheirOwnAndRoundsAreWrittenOut) {
	Tag const own = setOf(acid(row(33, note(0, 24), "length=\"288\"") + row(45, note(96, 24))));
	Tag const* clip = midiClipIn(own.at("LiveSet/Tracks").inside.at(0), 0);
	STRCMP_EQUAL("0 0.25 33 100; 3 0.25 33 100; 6 0.25 33 100; 9 0.25 33 100; 1 0.25 45 100; 5 0.25 45 100; 9 0.25 45 100; ", notesIn(*clip).c_str());
	STRCMP_EQUAL("12", clip->value("Loop/LoopEnd").c_str());

	Tag const rounds = setOf(acid(row(33, note(0, 24) + note(192, 24, "15"))));
	clip = midiClipIn(rounds.at("LiveSet/Tracks").inside.at(0), 0);
	STRCMP_EQUAL("0 0.25 33 100; 2 0.25 33 100; 4 0.25 33 100; ", notesIn(*clip).c_str());
	STRCMP_EQUAL("8", clip->value("Loop/LoopEnd").c_str());
}

// 70 percent on 16ths: the second of a pair of 24 ticks each begins at 33.6 of the 48.
TEST(LiveNotes, SwingIsInThePlacesOfTheNotes) {
	std::string song = acid(row(33, note(0, 24) + note(24, 24)));
	replace(song, "swingAmount=\"0\" swingInterval=\"7\"", "swingAmount=\"20\" swingInterval=\"7\"");
	Tag const set = setOf(song);
	STRCMP_EQUAL("0 0.35 33 100; 0.35 0.15 33 100; ", notesIn(*midiClipIn(set.at("LiveSet/Tracks").inside.at(0), 0)).c_str());
}

// What a clip sends to the reverb is in a track of its own in the set.
TEST(LiveNotes, ThePluginAddsNoReverb) {
	std::string song = acid(row(33, note(0, 48)));
	size_t const params = song.find("<soundParams ");
	replace(song, "reverbAmount=\"0x80000000\"", "reverbAmount=\"0x20000000\"", params);
	replace(song, "</soundParams>", "<patchCables>\n<patchCable source=\"velocity\" destination=\"reverbAmount\" amount=\"0x20000000\" />\n"
	                                "<patchCable source=\"velocity\" destination=\"volume\" amount=\"0x3FFFFFE8\" />\n</patchCables>\n</soundParams>");
	setOf(song);
	Tag state;
	Tag const& sound = stateRead(state).at("sound/defaultParams");
	STRCMP_EQUAL("0x80000000", sound.attribute("reverbAmount").c_str());
	auto const& cables = sound.at("patchCables").inside;
	LONGS_EQUAL(1, cables.size());
	STRCMP_EQUAL("volume", cables[0].attribute("destination").c_str());
	CHECK(fs::exists(share / "OUT" / "Clips" / "REVERB AND HAZE - SECTION 1.WAV"));
}

// The same sixteenths are 5 in a clip of a song with 96 ticks a beat, and 6 in a preset.
TEST(LiveNotes, AnArpeggiatorKeepsItsSpeed) {
	std::string song = acid(row(33, note(0, 192)));
	replace(song, "<soundParams ", "<arpeggiator mode=\"arp\" arpMode=\"arp\" noteMode=\"up\" octaveMode=\"up\" numOctaves=\"2\" syncLevel=\"5\" />\n<soundParams ");
	setOf(song);
	Tag state;
	STRCMP_EQUAL("6", stateRead(state).at("sound/arpeggiator").attribute("syncLevel").c_str());
	STRCMP_EQUAL("arp", state.at("sound/arpeggiator").attribute("arpMode").c_str());
}

TEST(LiveNotes, WhatAMidiClipCantHoldIsAudioWithTheReason) {
	isAudioSince("some of its notes play by chance", acid(row(33, note(0, 48) + note(96, 48, "0A"))));
	isAudioSince("some of its notes heed Fill", acid(row(33, note(0, 48) + note(96, 48, "00"))));
	isAudioSince("it has a note that sounds on over the end of the loop, where Live would end it", acid(row(33, note(360, 48))));
	std::string backwards = acid(row(33, note(0, 48)));
	replace(backwards, "<instrumentClip ", "<instrumentClip sequenceDirection=\"reverse\" ");
	isAudioSince("it plays backwards, or there and back", backwards);
}

TEST(LiveNotes, WhatThePluginDoesntPlayAsDeluQDoesIsAudioWithTheReason) {
	std::string const plain = acid(row(33, note(0, 48)));
	std::string song = plain;
	replace(song, "modFXType=\"none\"", "modFXType=\"chorus\"", song.find("<sound "));
	isAudioSince("the plugin doesn't play its modulation effect as DeluQ does", song);

	song = plain;
	replace(song, "pan=\"0x00000000\"", "pan=\"0x40000000\"", song.find("<soundParams "));
	isAudioSince("the plugin doesn't play its pan as DeluQ does", song);

	song = plain;
	replace(song, "<soundParams ", "<soundParams compressorThreshold=\"0x20000000\" ");
	isAudioSince("the plugin doesn't play its compressor as DeluQ does", song);

	song = plain;
	replace(song, "lpfFrequency=\"0x7FFFFFFF\"", "lpfFrequency=\"0x7FFFFFFF10000000000000C020000000000000C0\"", song.find("<soundParams "));
	std::string const moves = setOf(song).at("LiveSet/Tracks").inside.at(0).name;
	STRCMP_EQUAL("AudioTrack", moves.c_str());
	reports(" moves in the clip, and the plugin takes a knob's place only now and then\n");
}

// Each of the six as it comes, and with the cables that a new synth has or an old file brings: none of those reaches it.
TEST(LiveNotes, EachSynthAtItsDefaultsIsNotes) {
	for (std::string const synth : {"fm1-8p", "303", "mini", "drum", "rxl", "m24"}) {
		std::string const plain = acid(row(33, note(0, 48)), 384, ("hostedEngine=\"" + synth + "\"").c_str());
		isNotes(synth, plain);
		isNotes(synth + " with a new synth's cables",
		        withCables(plain, cable("velocity", "volume", "polarity=\"bipolar\"") + cable("aftertouch", "volume", "polarity=\"unipolar\"")
		                              + cable("y", "lpfFrequency")));
		isNotes(synth + " with its settings written out at their defaults",
		        withSound(withParams(plain, "portamento=\"0x80000000\" compressorThreshold=\"0x00000000\" saturation=\"0x80000000\" "
		                                    "modulator1PulseWidth=\"0x00000000\" modulator2PulseWidth=\"0x00000000\""),
		                  "stereoWidth=\"0\" distortionMode=\"smooth\""));
	}
}

TEST(LiveNotes, APanThatIsModulatedIsAudio) {
	std::string const plain = acid(row(33, note(0, 48)));
	for (std::string const source : {"velocity", "lfo1", "lfo2"}) {
		isAudioSince("the plugin doesn't play its pan as DeluQ does", withCables(plain, cable(source, "pan")));
	}
	isNotes("a cable to pan turned down to nothing", withCables(plain, cable("velocity", "pan", "amount=\"0x00000000\"")));
}

// The plugin reads the polarity that DeluQ writes, "unipolar2", as bipolar.
TEST(LiveNotes, AUnipolarModulationThatIsHeardIsAudio) {
	std::string const plain = acid(row(33, note(0, 48)));
	for (std::string const polarity : {"unipolar2", "unipolar"}) { // the second from an older file, loaded as the first
		isAudioSince("the plugin doesn't play a unipolar modulation as DeluQ does",
		             withCables(plain, cable("lfo1", "delayRate", "polarity=\"" + polarity + "\"")));
	}
	isNotes("a bipolar one", withCables(plain, cable("lfo1", "delayRate", "polarity=\"bipolar\"")));
	isNotes("one turned down to nothing", withCables(plain, cable("lfo1", "delayRate", "polarity=\"unipolar2\" amount=\"0x00000000\"")));
	isNotes("one to the Deluge's own filter", withCables(plain, cable("lfo1", "lpfFrequency", "polarity=\"unipolar2\"")));
	isNotes("one to an effect that is off", withCables(plain, cable("lfo1", "modFXRate", "polarity=\"unipolar2\"")));
	isNotes("one to the reverb", withCables(plain, cable("lfo1", "reverbAmount", "polarity=\"unipolar2\"")));
}

TEST(LiveNotes, AModulationWhoseDepthIsModulatedIsAudioIfItIsHeard) {
	std::string const plain = acid(row(33, note(0, 48)));
	std::string const depth = cable("lfo3", "");
	isAudioSince("the plugin doesn't play a modulation whose depth is modulated as DeluQ does", withCables(plain, cable("lfo1", "delayRate", "", depth)));
	isNotes("one to the Deluge's own pitch", withCables(plain, cable("lfo1", "pitch", "", depth)));
	isNotes("one that the clip doesn't have", withCables(plain, cable("lfo1", "delayRate", "absent=\"1\"", depth)));
	isNotes("a depth turned down to nothing", withCables(plain, cable("lfo1", "delayRate", "", cable("lfo3", "", "amount=\"0x00000000\""))));
}

// DeluQ never lets such a note go, and Live does. DRUM and RXL don't heed it.
TEST(LiveNotes, NotesWithoutASustainAreAudioOnASynthThatHoldsThem) {
	std::string const rows = row(33, note(0, 48));
	auto const unheld = [](std::string song) {
		replace(song, "sustain=\"0x7FFFFFFF\" release=\"0x80000000\"", "sustain=\"0x80000000\" release=\"0x7FFFFFFF\"");
		return song;
	};
	for (std::string const synth : {"fm1-8p", "303", "mini", "m24"}) {
		isAudioSince("the plugin doesn't play an envelope 1 without a sustain as DeluQ does", unheld(acid(rows, 384, ("hostedEngine=\"" + synth + "\"").c_str())));
	}
	for (std::string const synth : {"drum", "rxl"}) {
		isNotes(synth, unheld(acid(rows, 384, ("hostedEngine=\"" + synth + "\"").c_str())));
	}
	std::string arpeggio = unheld(acid(rows));
	replace(arpeggio, "<soundParams ", "<arpeggiator mode=\"arp\" arpMode=\"arp\" noteMode=\"up\" octaveMode=\"up\" numOctaves=\"2\" syncLevel=\"5\" />\n<soundParams ");
	isNotes("an arpeggio, whose notes are let go", arpeggio);
}

TEST(LiveNotes, EachOtherSettingThatThePluginIgnoresIsAudio) {
	std::string const plain = acid(row(33, note(0, 48)));
	isAudioSince("the plugin doesn't play its stereo width as DeluQ does", withSound(plain, "stereoWidth=\"25\""));
	for (std::string const crush : {"bitCrush", "sampleRateReduction"}) {
		std::string crushed = withSound(plain, "distortionMode=\"smooth\"");
		replace(crushed, crush + "=\"0x80000000\"", crush + "=\"0x10000000\"", crushed.find("<soundParams "));
		isAudioSince("the plugin doesn't play its distortion as DeluQ does", crushed);
		replace(crushed, "distortionMode=\"smooth\"", "distortionMode=\"legacy\"");
		isNotes("the Deluge's old distortion", crushed);
	}
	std::string const ahd = "<envelope1Settings mode=\"ahd\" curve=\"20\" />\n</sound>";
	std::string held = plain;
	replace(held, "</sound>", ahd);
	isAudioSince("the plugin doesn't play the form of its envelopes as DeluQ does", held);
	std::string trio = plain;
	replace(trio, "modFXType=\"none\"", "modFXType=\"trio\"", trio.find("<sound "));
	isAudioSince("the plugin doesn't play its modulation effect as DeluQ does", trio);
	for (std::string const lfo : {"lfo1", "lfo3"}) {
		std::string warbles = plain;
		replace(warbles, "</sound>", "<" + lfo + " type=\"warbler\" syncLevel=\"0\" warbleVersion=\"2\" />\n</sound>");
		isNotes("an LFO to nothing", warbles);
		isAudioSince("the plugin doesn't play its warbling LFO as DeluQ does", withCables(warbles, cable(lfo, "delayRate")));
	}
}

TEST(LiveNotes, ASettingThatOnlyMovesIsAudio) {
	std::string const plain = acid(row(33, note(0, 48)));
	std::string pans = plain;
	replace(pans, "pan=\"0x00000000\"", std::string("pan=\"") + kMoves + "\"", pans.find("<soundParams "));
	isAudioSinceItMoves("Master Pan", pans);
	for (std::string const name : {"compressorThreshold", "portamento", "saturation"}) {
		Tag const set = setOf(withParams(plain, name + "=\"" + kMoves + "\""));
		STRCMP_EQUAL_TEXT("AudioTrack", set.at("LiveSet/Tracks").inside.at(0).name.c_str(), name.c_str());
		reports(" moves in the clip, and the plugin takes a knob's place only now and then\n");
	}
	isAudioSinceItMoves("a modulation's depth", withCables(plain, cable("lfo1", "delayRate", std::string("amount=\"") + kMoves + "\"")));
}

// What the plugin ignores too, but only the Deluge's own voices have: a track isn't audio for it, and it isn't heard.
TEST(LiveNotes, WhatOnlyTheDelugesOwnVoicesHaveIsNotesAndNotHeard) {
	std::string const plain = acid(row(33, note(0, 48)));
	isNotes("without", plain);
	std::string const loop = "01 0 - SECTION 1.WAV";
	std::string const asItWas = exported::bytesOf(share / "OUT" / "Clips" / loop);
	CHECK(asItWas.size() > 1000);
	std::string const ranges = "loopCrossfadeMs=\"20\" rrMode=\"1\" variantVolume=\"10\" velocityRangeMin=\"20\" velocityRangeMax=\"90\"";
	std::string song = withParams(plain, "modulator1PulseWidth=\"0x20000000\" modulator2PulseWidth=\"0x20000000\"");
	replace(song, "<osc1 type=\"sine\"", "<osc1 type=\"supersaw\" " + ranges);
	replace(song, "</osc1>", "<roundRobinAlternates>\n<alternate fileName=\"\" variantVolume=\"10\" velocityRangeMin=\"20\" velocityRangeMax=\"90\">\n"
	                         "<zone startSamplePos=\"0\" endSamplePos=\"9\" />\n</alternate>\n</roundRobinAlternates>\n</osc1>");
	replace(song, "</sound>", "<modulator1 transpose=\"7\" warp=\"bar\" ratio=\"150\" detune=\"10\" />\n"
	                          "<modulator2 transpose=\"7\" warp=\"bell\" ratio=\"150\" detune=\"10\" routing=\"chain\" />\n</sound>");
	isNotes("with them", song);
	CHECK(asItWas == exported::bytesOf(share / "OUT" / "Clips" / loop));
}

TEST(LiveNotes, DrumWithOrWithoutClickStaysNotes) {
	for (int click : {0, 90}) {
		std::string const record = drumRecord(hosted::Drum::kClick, click);
		STRNCMP_EQUAL(click ? "4452554d02" : "4452554d01", record.c_str(), 10);
		Tag const set = setOf(drumSong(record));
		STRCMP_EQUAL_TEXT("MidiTrack", set.at("LiveSet/Tracks").inside.at(0).name.c_str(), report().c_str());
		Tag state;
		STRCMP_EQUAL(record.c_str(), stateRead(state).at("sound").attribute("hostedRecord").c_str());
	}
}

TEST(LiveNotes, DrumWithNoiseSlopeIsAudio) {
	drumIsAudioWith(hosted::Drum::kNoiseSlope);
}

TEST(LiveNotes, DrumWithEqFrequencyButNoGainIsAudio) {
	drumIsAudioWith(hosted::Drum::kEqFreq);
}

TEST(LiveNotes, DrumWithEqGainIsAudio) {
	drumIsAudioWith(hosted::Drum::kEqGain);
}

TEST(LiveNotes, DrumWithNoiseWidthIsAudio) {
	drumIsAudioWith(hosted::Drum::kNoiseWidth);
}

TEST(LiveNotes, ATrackWhoseClipsSoundDifferentIsAudio) {
	std::string song = acid(row(33, note(0, 48)));
	addClip(song, row(36, note(0, 48)), 384, 1);
	replace(song, "lpfFrequency=\"0x7FFFFFFF\"", "lpfFrequency=\"0x10000000\"", song.rfind("<soundParams "));
	isAudioSince("its clips have different sounds, and the one plugin on the track holds one", song);
}

// The drum synth ducks the bass, which heeds it. The drum itself is notes.
TEST(LiveNotes, ATrackThatAnotherDucksIsAudio) {
	std::string song = SongFile(480).hosted(k303, row(33, note(0, 48))).hosted(kDrum, row(60, note(0, 24))).text();
	replace(song, "<sound ", "<sound sideChainSend=\"2147483647\" ", song.find("<sound ") + 1);
	replace(song, "</soundParams>", "<patchCables>\n<patchCable source=\"compressor\" destination=\"volumePostReverbSend\" amount=\"0x3FFFFFE8\" />\n</patchCables>\n</soundParams>");
	Tag const set = setOf(song);
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	STRCMP_EQUAL("MidiTrack", tracks.at(0).name.c_str());
	STRCMP_EQUAL("AudioTrack", tracks.at(1).name.c_str());
	reports("  2 0: audio, 1 looping clip\n    - audio, since another track ducks it\n");
}

// The plugin, by its class ID ABCDEF01 9182FAEB 446C7567 446C7379. It has more parameters than Live has places for, and then Live has them all blank.
TEST(LiveNotes, ATrackWithOneOfTheDelugesOwnSynthsIsNotesForDelugeSynth) {
	std::string song = sine(row(57, note(0, 48) + note(96, 24)));
	addClip(song, row(60, note(192, 96)), 768, 1);
	Tag const set = setOf(song);
	Tag const& track = set.at("LiveSet/Tracks").inside.at(0);
	STRCMP_EQUAL_TEXT("MidiTrack", track.name.c_str(), report().c_str());
	STRCMP_EQUAL("0 0.5 57 100; 1 0.25 57 100; ", notesIn(*midiClipIn(track, 0)).c_str());
	STRCMP_EQUAL("2 1 60 100; ", notesIn(*midiClipIn(track, 1)).c_str());

	Tag const& device = track.at("DeviceChain/DeviceChain/Devices/PluginDevice");
	Tag const& info = device.at("PluginDesc/Vst3PluginInfo");
	STRCMP_EQUAL("DelugeSynth", info.value("Name").c_str());
	for (Tag const* uid : {&info.at("Uid"), &info.at("Preset/Vst3Preset/Uid")}) {
		STRCMP_EQUAL("-1412567295", uid->value("Fields.0").c_str());
		STRCMP_EQUAL("-1853687061", uid->value("Fields.1").c_str());
		STRCMP_EQUAL("1147958631", uid->value("Fields.2").c_str());
		STRCMP_EQUAL("1147958137", uid->value("Fields.3").c_str());
	}
	auto const& parameters = device.at("ParameterList").inside;
	LONGS_EQUAL(128, parameters.size());
	for (Tag const& parameter : parameters) {
		STRCMP_EQUAL("-1", parameter.value("ParameterId").c_str());
		STRCMP_EQUAL("", parameter.value("ParameterName").c_str());
	}

	Tag state;
	stateRead(state);
	STRCMP_EQUAL("delugeVstState", state.name.c_str());
	STRCMP_EQUAL("1", state.attribute("version").c_str());
	Tag const& sound = state.at("sound");
	STRCMP_EQUAL("c1.3.0", sound.attribute("firmwareVersion").c_str());
	STRCMP_EQUAL("subtractive", sound.attribute("mode").c_str());
	CHECK(states[0].find("hosted") == std::string::npos);
	STRCMP_EQUAL("sine", sound.at("osc1").attribute("type").c_str());
	STRCMP_EQUAL("0x4CCCCCA8", sound.at("defaultParams").attribute("volume").c_str());

	CHECK(fs::exists(share / "OUT" / "Clips" / "01 0 - SECTION 1.WAV"));
	reports("  1 0: notes for the DelugeSynth plugin (subtractive), 2 looping clips\n");
	reports("Tracks with notes need the DelugeSynth plugin, 0.3.0 or later, as VST3 on the computer.");
	CHECK(report().find("DeluQ plugin") == std::string::npos);
}

TEST(LiveNotes, EachTrackHasThePluginForItsSynthAndTheReportNamesBoth) {
	Tag const set = setOf(SongFile(480).hosted(k303, row(33, note(0, 48))).synth("type=\"sine\" retrigPhase=\"0\"", "", row(69, note(0, 48)), 384, "mode=\"fm\"").text());
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	LONGS_EQUAL(2, states.size());
	STRCMP_EQUAL("DelugeSynth", tracks.at(0).value("DeviceChain/DeviceChain/Devices/PluginDevice/PluginDesc/Vst3PluginInfo/Name").c_str());
	STRCMP_EQUAL("DeluQ", tracks.at(1).value("DeviceChain/DeviceChain/Devices/PluginDevice/PluginDesc/Vst3PluginInfo/Name").c_str());
	reports("  1 1: notes for the DelugeSynth plugin (FM), 1 looping clip\n");
	reports("  2 0: notes for the DeluQ plugin (303), 1 looping clip\n");
	reports("Tracks with notes need the DeluQ plugin, 0.1.82 or later, and the DelugeSynth plugin, 0.3.0 or later, as VST3 on the computer.");
}

TEST(LiveNotes, WhatDelugeSynthMayPlayOtherwiseIsAudioWithTheReason) {
	std::string const plain = sine(row(57, note(0, 48)));
	isNotes("without", plain);
	auto const isRefused = [&](std::string const& what, std::string const& song) { isAudioSince("DelugeSynth may not play " + what + " as DeluQ does", song); };
	isRefused("its stereo width", withSound(plain, "stereoWidth=\"25\""));
	isRefused("a unipolar modulation", withCables(plain, cable("lfo2", "pitch", "polarity=\"unipolar\"")));
	isRefused("a modulation whose depth is modulated", withCables(plain, cable("lfo2", "pitch", "", cable("envelope2", ""))));
	isRefused("a modulation of a filter's morph alone", withCables(plain, cable("lfo2", "hpfMorph")));
	for (std::string const mode : {"va", "physical"}) {
		std::string const song = sine(row(57, note(0, 48)), mode);
		STRCMP_EQUAL_TEXT("AudioTrack", setOf(song).at("LiveSet/Tracks").inside.at(0).name.c_str(), mode.c_str());
		reports("    - audio, since DelugeSynth may not play its synth mode as DeluQ does\n");
	}
	std::string effect = plain;
	replace(effect, "modFXType=\"none\"", "modFXType=\"dimension\"", effect.find("<sound "));
	replace(effect, "modFXDepth=\"0x80000000\"", "modFXDepth=\"0x20000000\"", effect.find("<soundParams "));
	isRefused("its modulation effect", effect);
}

// DeluQ never lets go of such a note, and Live does: as for DeluQ's own synths.
TEST(LiveNotes, AnEnvelopeWithoutASustainIsAudioOnTheDelugesOwnSynths) {
	std::string song = sine(row(57, note(0, 48)));
	replace(song, "sustain=\"0x7FFFFFFF\" release=\"0x80000000\"", "sustain=\"0x80000000\" release=\"0x7FFFFFFF\"");
	isAudioSince("DelugeSynth may not play an envelope 1 without a sustain as DeluQ does", song);
	replace(song, "<soundParams ", "<arpeggiator mode=\"arp\" arpMode=\"arp\" noteMode=\"up\" octaveMode=\"up\" numOctaves=\"2\" syncLevel=\"5\" />\n<soundParams ");
	isNotes("an arpeggio, whose notes are let go", song);
}

// A synth of the Deluge's comes with these. At rest neither engine hears anything of them, if the plugin reads the first as what it is: taken
// for bipolar it would turn the sound down.
TEST(LiveNotes, CablesFromPressureAndYAreNotesAndTheirPolarityIsOneThePluginKnows) {
	std::string song = withCables(sine(row(57, note(0, 48))), cable("velocity", "volume", "polarity=\"bipolar\"") + cable("aftertouch", "volume", "polarity=\"unipolar\"")
	                                                              + cable("y", "lpfFrequency", "polarity=\"bipolar\""));
	replace(song, "lpfFrequency=\"0x7FFFFFFF\"", "lpfFrequency=\"0x10000000\"", song.find("<soundParams "));
	setOf(song);
	Tag state;
	stateRead(state);
	auto const& cables = state.at("sound/defaultParams/patchCables").inside;
	LONGS_EQUAL(3, cables.size());
	for (Tag const& cable : cables) {
		STRCMP_EQUAL_TEXT(cable.attribute("source") == "aftertouch" ? "unipolar" : "bipolar", cable.attribute("polarity").c_str(), cable.attribute("source").c_str());
	}
}

// The older engine would run the filter for such a cable, and DeluQ passes the sound by it.
TEST(LiveNotes, ACableFromYToAWideOpenLowPassIsLeftOut) {
	std::string const plain = sine(row(57, note(0, 48)));
	auto const cablesIn = [&](std::string const& song) {
		setOf(song);
		Tag state;
		return stateRead(state).at("sound/defaultParams/patchCables").inside.size();
	};
	std::string const both = cable("velocity", "volume") + cable("y", "lpfFrequency");
	LONGS_EQUAL(1, cablesIn(withCables(plain, both)));
	std::string drive = withCables(plain, both);
	replace(drive, "lpfMode=\"24dB\"", "lpfMode=\"24dBDrive\"", drive.find("<sound "));
	LONGS_EQUAL(2, cablesIn(drive)); // runs always, in both
	isAudioSince("DelugeSynth may not play a modulated low-pass filter that opens all the way as DeluQ does", withCables(plain, both + cable("envelope2", "lpfFrequency")));
}

TEST(LiveNotes, WhatAClipHoldsGoesForTheDelugesOwnSynthsToo) {
	std::string const plain = sine(row(57, note(0, 48)));
	isAudioSince("some of its notes play by chance", sine(row(57, note(0, 48) + note(96, 48, "0A"))));
	std::string pans = plain;
	replace(pans, "pan=\"0x00000000\"", std::string("pan=\"") + kMoves + "\"", pans.find("<soundParams "));
	isAudioSinceItMoves("Master Pan", pans);
	std::string swings = plain;
	replace(swings, "swingAmount=\"0\" swingInterval=\"7\"", "swingAmount=\"20\" swingInterval=\"7\"");
	isNotes("swing is in the places of the notes", swings);
	replace(swings, "<soundParams ", "<arpeggiator mode=\"arp\" arpMode=\"arp\" noteMode=\"up\" octaveMode=\"up\" numOctaves=\"2\" syncLevel=\"5\" />\n<soundParams ");
	isAudioSince("its arpeggiator swings, and the plugin's doesn't", swings);
	std::string pressed = plain;
	replace(pressed, "</soundParams>", "</soundParams>\n<expressionData pressure=\"0x20000000\" />");
	isAudioSince("it has bends or pressure", pressed);
}

// Its files would have to go into the plugin's state.
TEST(LiveNotes, ASynthThatPlaysSamplesIsAudio) {
	setOf(sine(row(57, note(0, 48)))); // brings the card in
	f_mkdir("SAMPLES");
	auto const wav = sampled_song::wavFile(1, sampled_song::sine(440));
	sampled_song::writeCardFile("SAMPLES/NOTES.WAV", wav.data(), wav.size());
	isAudioSince("it plays samples or wavetables from files, which this export can't put into DelugeSynth",
	             SongFile(480).synth("type=\"sample\" loopMode=\"2\" fileName=\"SAMPLES/NOTES.WAV\"", "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", row(60, note(0, 48))).text());
}
