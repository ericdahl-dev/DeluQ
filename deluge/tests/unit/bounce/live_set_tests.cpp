// A song's set for Ableton Live (live_set.h, Options::clips), through the bounce's interface: a song in, a folder out, whose set and report are
// read back as another program would read them. Live itself isn't here: live_set_opened.xml is a set that Live 12.4.16 opened and played on a Mac
// (2026-12-30), and the writer is held to that one's form.
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include "exported_audio.h"
#include "exported_set.h"
#include "exported_songs.h"
#include "live_set.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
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

std::string const kSine = "type=\"sine\" retrigPhase=\"0\"";

/// The clip in this slot of a track, or null.
Tag const* clipIn(Tag const& track, size_t scene) {
	Tag const& slot = track.at("DeviceChain/MainSequencer/ClipSlotList").inside.at(scene).at("ClipSlot");
	return slot.inside.empty() ? nullptr : &slot.at("Value/AudioClip");
}
bool stopsIn(Tag const& track, size_t scene) {
	return track.at("DeviceChain/MainSequencer/ClipSlotList").inside.at(scene).value("HasStop") == "true";
}
bool isTarget(Tag const& tag) {
	return tag.name == "Pointee" || tag.name.ends_with("AutomationTarget") || tag.name.ends_with("ModulationTarget");
}
/// What Live is strict about, whatever the set.
void isSound(Tag const& set) {
	Tag const& live = set.at("LiveSet");
	size_t const scenes = live.at("Scenes").inside.size();
	std::set<int> ids;
	int const next = std::atoi(live.value("NextPointeeId").c_str());
	set.each([&](Tag const& tag) {
		if (isTarget(tag)) {
			int const id = std::atoi(tag.attribute("Id").c_str());
			CHECK_TEXT(ids.insert(id).second, "two targets with one id");
			CHECK(id > 0 && id < next);
		}
		if (tag.name == "ClipSlotList") {
			UNSIGNED_LONGS_EQUAL_TEXT(scenes, tag.inside.size(), "a track without a slot for every scene");
		}
		// In a list, each its own.
		std::set<std::string> here;
		for (Tag const& one : tag.inside) {
			if (!one.attributes.empty() && one.attributes[0].first == "Id") {
				CHECK_TEXT(here.insert(one.name + one.attributes[0].second).second, (tag.name + ": two of one id").c_str());
			}
		}
	});
	// The tempo and the time signature: each envelope is its own knob's.
	auto const& envelopes = live.at("MainTrack/AutomationEnvelopes/Envelopes").inside;
	LONGS_EQUAL(2, envelopes.size());
	STRCMP_EQUAL(live.at("MainTrack/DeviceChain/Mixer/TimeSignature/AutomationTarget").attribute("Id").c_str(), envelopes[0].value("EnvelopeTarget/PointeeId").c_str());
	STRCMP_EQUAL(live.at("MainTrack/DeviceChain/Mixer/Tempo/AutomationTarget").attribute("Id").c_str(), envelopes[1].value("EnvelopeTarget/PointeeId").c_str());
	STRCMP_EQUAL(live.value("MainTrack/DeviceChain/Mixer/TimeSignature/Manual").c_str(), envelopes[0].at("Automation/Events/EnumEvent").attribute("Value").c_str());
	STRCMP_EQUAL(live.value("MainTrack/DeviceChain/Mixer/Tempo/Manual").c_str(), envelopes[1].at("Automation/Events/FloatEvent").attribute("Value").c_str());
}
/// The same tags with the same attributes in the same order. Only the targets' ids may differ.
void isTheSame(Tag const& expected, Tag const& actual, std::string const& in = "") {
	std::string const path = in + "/" + expected.name;
	STRCMP_EQUAL_TEXT(expected.name.c_str(), actual.name.c_str(), in.c_str());
	UNSIGNED_LONGS_EQUAL_TEXT(expected.attributes.size(), actual.attributes.size(), path.c_str());
	for (size_t i = 0; i < expected.attributes.size(); i++) {
		STRCMP_EQUAL_TEXT(expected.attributes[i].first.c_str(), actual.attributes[i].first.c_str(), path.c_str());
		if (!isTarget(expected) && expected.name != "PointeeId") {
			STRCMP_EQUAL_TEXT(expected.attributes[i].second.c_str(), actual.attributes[i].second.c_str(), path.c_str());
		}
	}
	UNSIGNED_LONGS_EQUAL_TEXT(expected.inside.size(), actual.inside.size(), path.c_str());
	for (size_t i = 0; i < expected.inside.size(); i++) {
		isTheSame(expected.inside[i], actual.inside[i], path);
	}
}
bounce::ClipLoops oneLoop(double tempo, int beats, int unit) {
	return {.song = "S", .tempo = tempo, .beatsInABar = beats, .beatUnit = unit, .tracks = {{1, "A", "synth", "#ff0000"}}, .sections = {{.section = 1, .color = "#ff0000"}},
	        .clips = {{.column = 1, .track = "A", .section = 1, .file = "Clips/A.WAV", .clipBeats = 4, .beats = 4, .frames = 88200}}};
}
} // namespace

TEST_GROUP(LiveSet) {
	fs::path share;
	void setup() override {
		char name[] = "/tmp/live-set-XXXXXX";
		share = mkdtemp(name);
	}
	void teardown() override { fs::remove_all(share); }
	bounce::Options options(std::string const& song, std::string const& name = "SONG") {
		fs::remove_all(share / "OUT");
		std::ofstream(share / (name + ".XML"), std::ios::binary) << song;
		return {.card = bounceTestCard(), .songFile = (share / (name + ".XML")).string(), .tracks = (share / "OUT").string(), .clips = true, .bars = 0.25, .tailSeconds = 0};
	}
	/// The song's set, which is sound, and names only files that are in the folder, each as long as its loop.
	Tag setOf(std::string const& song, std::string const& name = "SONG") {
		auto const result = bounce::run(options(song, name));
		CHECK_TEXT(result.ok, result.error.c_str());
		CHECK(fs::is_directory(share / "OUT" / "Ableton Project Info"));
		Tag set = exported::readSet(share / "OUT" / (name + ".als"));
		isSound(set);
		std::set<std::string> named;
		for (Tag const* clip : set.all("AudioClip")) {
			Tag const& file = clip->at("SampleRef/FileRef");
			std::string const path = file.value("RelativePath");
			CHECK_TEXT(fs::path(path).is_relative() && path.find("..") == std::string::npos, path.c_str());
			STRCMP_EQUAL("3", file.value("RelativePathType").c_str());
			STRCMP_EQUAL("", file.value("Path").c_str());
			CHECK_TEXT(named.insert(path).second, path.c_str());
			auto const audio = exported::read(share / "OUT" / path);
			STRCMP_EQUAL(std::to_string(fs::file_size(share / "OUT" / path)).c_str(), file.value("OriginalFileSize").c_str());
			STRCMP_EQUAL(std::to_string(audio.left.size()).c_str(), clip->value("SampleRef/DefaultDuration").c_str());
			// From the file's start, at beat 0, to its end, at the loop's end.
			auto const& markers = clip->at("WarpMarkers").inside;
			LONGS_EQUAL(2, markers.size());
			STRCMP_EQUAL("0", markers[0].attribute("SecTime").c_str());
			STRCMP_EQUAL("0", markers[0].attribute("BeatTime").c_str());
			DOUBLES_EQUAL(audio.left.size() / 44100.0, std::atof(markers[1].attribute("SecTime").c_str()), 1e-9);
			STRCMP_EQUAL(clip->value("Loop/LoopEnd").c_str(), markers[1].attribute("BeatTime").c_str());
			STRCMP_EQUAL("0", clip->value("Loop/LoopStart").c_str());
			STRCMP_EQUAL("true", clip->value("Loop/LoopOn").c_str());
			STRCMP_EQUAL("true", clip->value("IsWarped").c_str());
		}
		// And every loop there is, is in the set.
		if (fs::exists(share / "OUT" / "Clips")) {
			UNSIGNED_LONGS_EQUAL(std::distance(fs::directory_iterator(share / "OUT" / "Clips"), {}), named.size());
		}
		return set;
	}
	std::string report() { return exported::bytesOf(share / "OUT" / "REPORT.TXT"); }
	void reports(std::string const& what) {
		std::string const text = report();
		CHECK_TEXT(text.find(what) != std::string::npos, (what + "\nisn't in:\n" + text).c_str());
	}
};

// Synth 1 is the song view's first column. Synth 0 has clips in sections 1, 2 and 4, of a bar, two bars and three beats.
TEST(LiveSet, ATrackPerTrackASceneForEachSectionAndALoopWhereTheyCross) {
	std::string song = SongFile(97).synth(kSine, "", row(69, note(0, 48))).synth(kSine, "", row(57, note(0, 48))).text();
	replace(song, "instrumentPresetName=\"0\"", "instrumentPresetName=\"0\" clipName=\"VERSE\"");
	addClip(song, row(60, note(0, 48)), 768, 1);
	addClip(song, row(62, note(0, 48)), 288, 3);
	Tag const set = setOf(song);
	Tag const& live = set.at("LiveSet");
	auto const& scenes = live.at("Scenes").inside;
	LONGS_EQUAL(3, scenes.size());
	STRCMP_EQUAL("SECTION 1", scenes[0].value("Name").c_str());
	STRCMP_EQUAL("SECTION 2", scenes[1].value("Name").c_str());
	STRCMP_EQUAL("SECTION 4", scenes[2].value("Name").c_str());
	auto const& tracks = live.at("Tracks").inside;
	LONGS_EQUAL(2, tracks.size());
	STRCMP_EQUAL("1", tracks[0].value("Name/UserName").c_str());
	STRCMP_EQUAL("0", tracks[1].value("Name/UserName").c_str());

	auto const holds = [&](size_t track, size_t scene, char const* file, char const* beats) {
		Tag const* clip = clipIn(tracks[track], scene);
		CHECK_TEXT(clip != nullptr, file);
		STRCMP_EQUAL(file, clip->value("SampleRef/FileRef/RelativePath").c_str());
		STRCMP_EQUAL(beats, clip->value("Loop/LoopEnd").c_str());
	};
	holds(0, 0, "Clips/01 1 - SECTION 1.WAV", "4");
	holds(1, 0, "Clips/02 0 - SECTION 1.WAV", "4");
	holds(1, 1, "Clips/02 0 - SECTION 2.WAV", "8");
	holds(1, 2, "Clips/02 0 - SECTION 4.WAV", "3");
	// Launching a section stops what isn't in it, as on DeluQ.
	CHECK(clipIn(tracks[0], 1) == nullptr && stopsIn(tracks[0], 1));
	CHECK(clipIn(tracks[0], 2) == nullptr && stopsIn(tracks[0], 2));
	STRCMP_EQUAL("VERSE", clipIn(tracks[1], 0)->value("Name").c_str());
	STRCMP_EQUAL("SECTION 1", clipIn(tracks[0], 0)->value("Name").c_str());

	Tag const& mixer = live.at("MainTrack/DeviceChain/Mixer");
	STRCMP_EQUAL("97", mixer.value("Tempo/Manual").c_str());
	STRCMP_EQUAL("201", mixer.value("TimeSignature/Manual").c_str()); // Live's number for 4/4
	for (Tag const& track : tracks) {
		STRCMP_EQUAL("1", track.value("DeviceChain/Mixer/Volume/Manual").c_str());
		STRCMP_EQUAL("0", track.value("DeviceChain/Mixer/Pan/Manual").c_str());
	}
	// A bar at 97 BPM is 109113.402 samples, and the file has 109113.
	STRCMP_EQUAL("2.474217687075", clipIn(tracks[0], 0)->at("WarpMarkers").inside[1].attribute("SecTime").c_str());
	reports("SONG.als: 2 tracks, 3 scenes, 97 BPM, 4/4.");
	reports("\nTRACKS\n  1 1: audio, 1 looping clip\n  2 0: audio, 3 looping clips\n\nSCENES\n  SECTION 1: 2 clips\n  SECTION 2: 1 clip\n  SECTION 4: 1 clip\n");
	reports("    01 1.WAV\n    02 0.WAV\n");
}

TEST(LiveSet, ASecondClipOfATrackInASectionHasASceneOfItsOwn) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 24))).synth(kSine, "", row(57, note(0, 48))).text();
	addClip(song, row(81, note(192, 24)), 384, 0);
	addClip(song, row(60, note(0, 48)), 384, 1);
	Tag const set = setOf(song);
	auto const& scenes = set.at("LiveSet/Scenes").inside;
	LONGS_EQUAL(3, scenes.size());
	STRCMP_EQUAL("SECTION 1", scenes[0].value("Name").c_str());
	STRCMP_EQUAL("SECTION 1 CLIP 2", scenes[1].value("Name").c_str());
	STRCMP_EQUAL("SECTION 2", scenes[2].value("Name").c_str());
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	STRCMP_EQUAL("Clips/02 0 - SECTION 1 CLIP 2.WAV", clipIn(tracks[1], 1)->value("SampleRef/FileRef/RelativePath").c_str());
	// The section's other clip goes on when that scene is launched, and stops for the next section.
	CHECK(clipIn(tracks[0], 1) == nullptr);
	CHECK_FALSE(stopsIn(tracks[0], 1));
	CHECK(stopsIn(tracks[0], 2));
	CHECK(stopsIn(tracks[1], 1)); // as in every slot with a clip
	reports("  SECTION 1 CLIP 2: 1 clip, in place of the same track's in the scene of the section; the section's other clips play on\n");
}

TEST(LiveSet, NamesAreWhatTheSongHasWhateverIsInThem) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).synth(kSine, "", row(57, note(0, 48))).text();
	for (std::string const attribute : {"presetName=\"0\"", "instrumentPresetName=\"0\""}) {
		std::string named = attribute;
		replace(named, "\"0\"", "\"B&S <'\xC3\xBC'>\"");
		replace(song, attribute, named);
	}
	for (std::string const attribute : {"presetName=\"1\"", "instrumentPresetName=\"1\""}) {
		std::string named = attribute;
		replace(named, "\"1\"", "\"A\xFFZ\"");
		replace(song, attribute, named);
	}
	Tag const set = setOf(song, "R&B 'N'");
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	STRCMP_EQUAL("A_Z", tracks[0].value("Name/UserName").c_str()); // not UTF-8
	STRCMP_EQUAL("B&S <'\xC3\xBC'>", tracks[1].value("Name/UserName").c_str());
}

TEST(LiveSet, TracksAreColoredAsOnThePads) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).synth(kSine, "", row(57, note(0, 48))).text();
	replace(song, "<sound presetName=\"0\"", "<sound colour=\"64\" presetName=\"0\"");
	auto const result = bounce::run(options(song));
	auto const& tracks = result.loops->tracks;
	Tag const set = setOf(song);
	for (size_t i = 0; i < 2; i++) {
		std::string const color = std::to_string(bounce::liveColor(tracks[i].color));
		STRCMP_EQUAL(color.c_str(), set.at("LiveSet/Tracks").inside[i].value("Color").c_str());
		STRCMP_EQUAL(color.c_str(), clipIn(set.at("LiveSet/Tracks").inside[i], 0)->value("Color").c_str());
	}
	CHECK(tracks[0].color != tracks[1].color);
	LONGS_EQUAL(14, bounce::liveColor("#ff0000"));
	LONGS_EQUAL(5, bounce::liveColor("#00ff00"));
	LONGS_EQUAL(22, bounce::liveColor("#005aa5")); // a pad's blue between two lights, not Live's navy
	LONGS_EQUAL(13, bounce::liveColor("#ffffff"));
	LONGS_EQUAL(69, bounce::liveColor("#000000"));
}

// A MIDI and a CV track, a synth that makes no sound, one without a clip in the song view.
TEST(LiveSet, ATrackWithoutALoopIsThereEmptyAndTheReportSaysWhy) {
	std::string song = SongFile(480).synth(kSine, "", "").synth(kSine, "", row(69, note(0, 48))).text();
	replace(song, "</instruments>", "<sound presetName=\"SPARE\" clipInstances=\"0x000000000000018080000000\" presetFolder=\"SYNTHS\"><osc1 type=\"sine\" /></sound>\n<midiChannel channel=\"0\" />\n<cvChannel channel=\"0\" />\n</instruments>");
	for (std::string const kind : {"midiChannel", "cvChannel"}) {
		song.insert(song.find("</sessionClips>"), "<instrumentClip inKeyMode=\"1\" yScroll=\"35\" " + kind + "=\"0\" isPlaying=\"1\" isSoloing=\"0\" "
		                                          "length=\"384\" section=\"2\">\n<noteRows>\n" + SongFile::row(60, {{0, 24}}) + "</noteRows>\n</instrumentClip>\n");
	}
	// One that is only in the arrangement.
	replace(song, "</song>", "<arrangementOnlyTracks>\n<instrumentClip inKeyMode=\"1\" yScroll=\"35\" instrumentPresetName=\"SPARE\" instrumentPresetFolder=\"SYNTHS\" isPlaying=\"0\" "
	                          "length=\"384\" section=\"0\">\n<noteRows>\n" + row(69, note(0, 48)) + "</noteRows>\n</instrumentClip>\n</arrangementOnlyTracks>\n</song>");
	Tag const set = setOf(song);
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	std::string const text = report();
	std::string names;
	for (Tag const& track : tracks) {
		names += track.value("Name/UserName") + ", ";
		// The report and the set agree.
		size_t const clips = track.all("AudioClip").size();
		std::string const said = " " + track.value("Name/UserName") + ": " + (clips > 0 ? "audio, " + std::to_string(clips) + " looping clip" : "an empty track");
		CHECK_TEXT(text.find(said) != std::string::npos, (said + "\n" + text).c_str());
	}
	STRCMP_EQUAL("CV 1, MIDI 2, SPARE, 1, 0, ", names.c_str());
	LONGS_EQUAL(1, set.all("AudioClip").size());
	reports("  1 CV 1: an empty track: it plays another instrument over MIDI or CV\n  2 MIDI 2: an empty track: it plays another instrument over MIDI or CV\n");
	reports("  3 SPARE: an empty track: it has no clip in the song view\n  4 1: audio, 1 looping clip\n  5 0: an empty track\n    - no clip for SECTION 1: it makes no sound\n");
	reports("  SECTION 3: 0 clips\n");
}

TEST(LiveSet, TheReportSaysWhatAClipDoesntHave) {
	setOf(SongFile(480).synth(kSine, "", row(69, note(0, 24)) + row(81, note(96, 24, "0A"))).text());
	std::string const text = report();
	size_t const track = text.find("  1 0: audio, 1 looping clip\n    - SECTION 1: ");
	CHECK_TEXT(track != std::string::npos && text.find("by chance", track) < text.find("SCENES"), text.c_str());
}

TEST(LiveSet, ASectionsOwnTimeSignatureIsItsScenes) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 24))).text();
	addClip(song, row(81, note(0, 24)), 336, 1);
	replace(song, "<song ", "<song timeSignature=\"3/4\" ");
	replace(song, "<instruments>", "<sections>\n<section id=\"1\" numRepeats=\"0\" colour=\"1\" timeSignature=\"7/8\" />\n</sections>\n<instruments>");
	Tag const set = setOf(song);
	Tag const& live = set.at("LiveSet");
	STRCMP_EQUAL("200", live.value("MainTrack/DeviceChain/Mixer/TimeSignature/Manual").c_str()); // 3/4
	auto const& scenes = live.at("Scenes").inside;
	STRCMP_EQUAL("200", scenes[0].value("TimeSignatureId").c_str());
	STRCMP_EQUAL("303", scenes[1].value("TimeSignatureId").c_str()); // 7/8
	// The first one sets its own too, or 7/8 would go on there.
	STRCMP_EQUAL("true", scenes[0].value("IsTimeSignatureEnabled").c_str());
	STRCMP_EQUAL("true", scenes[1].value("IsTimeSignatureEnabled").c_str());
	Tag const& clip = *clipIn(live.at("Tracks").inside[0], 1);
	STRCMP_EQUAL("7", clip.value("TimeSignature/TimeSignatures/RemoteableTimeSignature/Numerator").c_str());
	STRCMP_EQUAL("8", clip.value("TimeSignature/TimeSignatures/RemoteableTimeSignature/Denominator").c_str());
	STRCMP_EQUAL("3.5", clip.value("Loop/LoopEnd").c_str());
	reports("  SECTION 1: 1 clip, 3/4\n  SECTION 2: 1 clip, 7/8\n");
	CHECK(exported::bytesOf(share / "OUT" / "CLIPS.JSON").find("\"timeSignature\": [7, 8]}") != std::string::npos);
}

// One track, one clip: what Eric opened, but for the targets' ids. Whoever changes the form has to try the new one in Live, and put that here.
TEST(LiveSet, TheFormIsTheOneThatLiveOpened) {
	bounce::LiveSet set;
	set.tempo = 124;
	set.scenes = {{"SECTION 1", -1}};
	set.tracks = {{"DRUM KIT", 19, {{bounce::AudioLoop{.name = "BEAT", .file = "Clips/01 DRUM KIT - SECTION 1.WAV", .bytes = 512174, .frames = 170710, .beats = 8}, true}}}};
	Tag const opened = exported::readXml(exported::bytesOf(fs::path(BOUNCE_TEST_SOURCE_DIR) / "live_set_opened.xml"));
	isSound(opened);
	isTheSame(opened, exported::readXml(bounce::liveSetXml(set)));
}

TEST(LiveSet, WhatLiveCantHaveIsAsNearAsItGetsAndToldOf) {
	auto const said = [](bounce::LiveSet const& set) { return set.notes.empty() ? std::string() : set.notes[0]; };
	auto const slow = bounce::liveSetOf(oneLoop(12.5, 4, 4));
	DOUBLES_EQUAL(20, slow.tempo, 0);
	STRCMP_EQUAL("The song's tempo is 12.5 BPM. Live goes from 20 to 999, so the set is at 20.", said(slow).c_str());
	DOUBLES_EQUAL(999, bounce::liveSetOf(oneLoop(1500, 4, 4)).tempo, 0);
	auto const odd = bounce::liveSetOf(oneLoop(120, 5, 32));
	LONGS_EQUAL(4, odd.signature.unit);
	STRCMP_EQUAL("Live has no 5/32 time, so the set is in 4/4.", said(odd).c_str());
	STRCMP_EQUAL("", said(bounce::liveSetOf(oneLoop(120, 99, 16))).c_str());
}

TEST(LiveSet, AGzipFileHoldsWhatWasPutInIt) {
	for (size_t const size : {0, 1, 65535, 65536, 200000}) {
		std::string bytes(size, '\0');
		for (size_t i = 0; i < size; i++) {
			bytes[i] = char((i * 2654435761U) >> 13);
		}
		CHECK(exported::unzipped(bounce::gzipped(bytes)) == bytes);
	}
	// The known check: "123456789" has the CRC-32 CBF43926.
	std::string const known = bounce::gzipped("123456789");
	STRCMP_EQUAL("\x26\x39\xF4\xCB\x09", known.substr(known.size() - 8, 5).c_str());
}

TEST(LiveSet, WithoutALoopThereIsAReportAndNoSet) {
	std::string const song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).text();
	std::string arranged = song;
	replace(arranged, "<sound presetName=\"0\"", "<sound clipInstances=\"0x000000000000018000000000\" presetName=\"0\"");
	auto wanted = options(arranged);
	wanted.bars = 0;
	exported::SmallDisk disk("Clips/01");
	wanted.files = &disk;
	CHECK_FALSE(bounce::run(wanted).ok);
	CHECK_FALSE(fs::exists(share / "OUT" / "SONG.als"));
	reports("There is no set: no clip of the song view has a loop.\n");
	reports("  1 0: an empty track\n    - no clip for SECTION 1: MISSING, the file couldn't be made\n");
}

TEST(LiveSet, AnExportWhoseSetCantBeWrittenLeavesNothing) {
	std::string const song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).text();
	for (std::string const refused : {"SONG.als", "REPORT.TXT"}) {
		auto wanted = options(song);
		exported::SmallDisk disk(refused);
		wanted.files = &disk;
		auto const result = bounce::run(wanted);
		CHECK_FALSE(result.ok);
		CHECK_TEXT(result.error.find("couldn't be written") != std::string::npos, result.error.c_str());
		LONGS_EQUAL(1, std::distance(fs::directory_iterator(share), {})); // the song's file
	}
}

TEST(LiveSet, TheTracksAloneHaveNoSet) {
	auto wanted = options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	wanted.clips = false;
	CHECK(bounce::run(wanted).ok);
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(share / "OUT"), {}));
}
