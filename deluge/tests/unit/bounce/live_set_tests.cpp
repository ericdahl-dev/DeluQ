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
#include <tuple>
#include <unistd.h>
#include <vector>

namespace {
namespace fs = std::filesystem;
using exported::addClip;
using exported::addKit;
using exported::kitClip;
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
		// A group has its slots by another name, and none in its freeze sequencer: with some there Live refuses the set.
		if (tag.name == "GroupTrack") {
			UNSIGNED_LONGS_EQUAL_TEXT(scenes, tag.at("Slots").inside.size(), "a group without a slot for every scene");
			UNSIGNED_LONGS_EQUAL_TEXT(0, tag.at("DeviceChain/FreezeSequencer/ClipSlotList").inside.size(), "a group with slots to freeze");
		}
		else {
			for (Tag const* list : tag.name == "AudioTrack" || tag.name == "MainTrack" ? tag.all("ClipSlotList") : std::vector<Tag const*>{}) {
				UNSIGNED_LONGS_EQUAL_TEXT(scenes, list->inside.size(), "a track without a slot for every scene");
			}
		}
		// In a list, each its own.
		std::set<std::string> here;
		for (Tag const& one : tag.inside) {
			if (!one.attributes.empty() && one.attributes[0].first == "Id") {
				CHECK_TEXT(here.insert(one.name + one.attributes[0].second).second, (tag.name + ": two of one id").c_str());
			}
		}
	});
	// A track in a group comes after it, with nothing else between them but the group's other tracks, and plays through it. No other track does.
	std::string group = "-1";
	for (Tag const& track : live.at("Tracks").inside) {
		std::string const in = track.value("TrackGroupId");
		CHECK_TEXT(in == "-1" || in == group, "a track away from its group");
		STRCMP_EQUAL(in == "-1" ? "AudioOut/Main" : "AudioOut/GroupTrack", track.value("DeviceChain/AudioOutputRouting/Target").c_str());
		group = track.name == "GroupTrack" ? track.attribute("Id") : in;
	}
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
	reports("\nTRACKS\n  1 1: audio, 1 looping clip\n  2 0: audio, 3 looping clips\n  No track for the reverb and HAZE: nothing in the song view sends to them.\n\nSCENES\n  SECTION 1: 2 clips\n  SECTION 2: 1 clip\n  SECTION 4: 1 clip\n");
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
	CHECK(report().find("ducking") == std::string::npos);
	reports("  SECTION 1 CLIP 2: 1 clip, in place of the same track's in the scene of the section; the section's other clips play on\n");
}

TEST(LiveSet, ASecondKickDoesntChangeTheDuckingOfALoopThatPlaysOn) {
	std::string song = SongFile(240).synth(kSine, "", row(45, note(0, 384))).text();
	replace(song, "</soundParams>", "<patchCables><patchCable source=\"compressor\" destination=\"volumePostReverbSend\" amount=\"0x3FFFFFE8\" /></patchCables></soundParams>");
	std::vector<exported::DrumOfAKit> drums{{"KICK", -24, note(0, 24), "sideChainSend=\"2147483647\""}};
	addKit(song, "BEAT", drums);
	drums[0].notes = note(192, 24);
	song.insert(song.find("</sessionClips>"), kitClip("BEAT", drums, 384, 0, exported::kPlainKit));
	Tag const set = setOf(song);
	auto const& bass = set.at("LiveSet/Tracks").inside.back();
	CHECK(clipIn(bass, 1) == nullptr);
	CHECK_FALSE(stopsIn(bass, 1));
	auto const heard = exported::read(share / "OUT" / clipIn(bass, 0)->value("SampleRef/FileRef/RelativePath"));
	CHECK(heard.peak(600, 1200) < heard.peak(22650, 23250) / 2);
	reports("SECTION 1 CLIP 2: 0 plays on with the ducking of SECTION 1. It can't follow the new clip on BEAT.");
}

// Section 1 has the kick, the hat and a snare in another clip of its own; section 2 the kick. The rim never sounds.
TEST(LiveSet, AKitIsAGroupWithATrackForEachOfItsDrumsThatSounds) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).text();
	std::vector<exported::DrumOfAKit> drums{{"KICK", -24, note(0, 24)}, {"HAT", 24, note(96, 24)}, {"SNARE", 0, ""}, {"RIM", 12, ""}};
	addKit(song, "BEAT", drums);
	replace(song, "</soundSources>", "<midiOutput channel=\"3\" note=\"40\" />\n</soundSources>");
	drums[1].notes = "";
	std::string const second = kitClip("BEAT", drums, 384, 1, exported::kPlainKit);
	drums[0].notes = "";
	drums[2].notes = note(0, 48);
	song.insert(song.find("</sessionClips>"), kitClip("BEAT", drums, 384, 0, exported::kPlainKit) + second);
	Tag const set = setOf(song);
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	std::string names;
	for (Tag const& track : tracks) {
		names += track.name + " " + track.value("Name/UserName") + (track.value("TrackGroupId") == "-1" ? "" : " in " + track.value("TrackGroupId")) + "\n";
		STRCMP_EQUAL("true", track.value("DeviceChain/Mixer/Speaker/Manual").c_str());
	}
	std::string const id = tracks[0].attribute("Id");
	STRCMP_EQUAL(("GroupTrack BEAT\nAudioTrack KICK in " + id + "\nAudioTrack HAT in " + id + "\nAudioTrack SNARE in " + id + "\nAudioTrack 0\n").c_str(), names.c_str());
	// Scenes: section 1, its second clip, section 2.
	STRCMP_EQUAL("Clips/01 BEAT 01 KICK - SECTION 1.WAV", clipIn(tracks[1], 0)->value("SampleRef/FileRef/RelativePath").c_str());
	STRCMP_EQUAL("Clips/01 BEAT 03 SNARE - SECTION 1 CLIP 2.WAV", clipIn(tracks[3], 1)->value("SampleRef/FileRef/RelativePath").c_str());
	CHECK(clipIn(tracks[1], 2) != nullptr);
	// The kit's second clip takes the place of the first, so what only the first has stops. The synth plays on.
	CHECK(clipIn(tracks[1], 1) == nullptr && stopsIn(tracks[1], 1));
	CHECK(clipIn(tracks[2], 1) == nullptr && stopsIn(tracks[2], 1));
	CHECK_FALSE(stopsIn(tracks[4], 1));
	reports("  1 BEAT: a kit, as a group of 3 audio tracks, 4 looping clips\n");
	reports("    - no track for RIM: it makes no sound\n    - no track for 1 drum that plays another instrument over MIDI or a gate\n");
}

TEST(LiveSet, AKitWithEffectsOfItsOwnIsInItsGroupAsAWholeTooMuted) {
	std::string song = SongFile(480).text();
	std::vector<exported::DrumOfAKit> const drums{{"KICK", -24, note(0, 24)}, {"HAT", 24, note(96, 24)}};
	addKit(song, "BEAT", drums);
	song.insert(song.find("</sessionClips>"), kitClip("BEAT", drums, 384, 1, exported::kPlainKit));
	replace(song, std::string(exported::kPlainKit) + " />", std::string(exported::kPlainKit) + ">\n<lpf frequency=\"0x10000000\" resonance=\"0x80000000\" />\n</kitParams>");
	Tag const set = setOf(song);
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	LONGS_EQUAL(4, tracks.size());
	STRCMP_EQUAL("WHOLE KIT", tracks[3].value("Name/UserName").c_str());
	STRCMP_EQUAL(tracks[0].attribute("Id").c_str(), tracks[3].value("TrackGroupId").c_str());
	STRCMP_EQUAL("false", tracks[3].value("DeviceChain/Mixer/Speaker/Manual").c_str());
	STRCMP_EQUAL("true", tracks[1].value("DeviceChain/Mixer/Speaker/Manual").c_str());
	STRCMP_EQUAL("Clips/01 BEAT - SECTION 1.WAV", clipIn(tracks[3], 0)->value("SampleRef/FileRef/RelativePath").c_str());
	STRCMP_EQUAL("Clips/01 BEAT - SECTION 2.WAV", clipIn(tracks[3], 1)->value("SampleRef/FileRef/RelativePath").c_str()); // so that it can take the drums' place everywhere
	reports("    - The kit has effects over all of its drums together, which can't be split: the drums are without them.");
	reports("WHOLE KIT");
}

// As kKitsAreGroups has it when it is off: ordinary tracks side by side, in the form that Live has opened.
TEST(LiveSet, WithoutGroupsAKitsDrumsAreTracksNamedByTheirKitToo) {
	bounce::ClipLoops loops{.song = "S", .tempo = 120, .tracks = {{1, "BEAT", "kit", "#ff0000", true}, {2, "BASS", "synth", "#00ff00"}}, .sections = {{.section = 1, .color = "#ff0000"}}};
	for (auto const& [column, drum, name] : std::vector<std::tuple<int, int, std::string>>{{1, 0, ""}, {1, 2, "KICK"}, {1, 5, "HAT"}, {2, 0, ""}}) {
		loops.clips.push_back({.column = column, .track = "T", .drum = drum, .drumName = name, .wholeKit = column == 1 && drum == 0, .section = 1, .file = "Clips/" + name + ".WAV",
		                       .beats = 4, .frames = 88200});
	}
	bounce::LiveSet const flat = bounce::liveSetOf(loops, false);
	Tag const set = exported::readXml(bounce::liveSetXml(flat));
	isSound(set);
	std::string names;
	for (Tag const& track : set.at("LiveSet/Tracks").inside) {
		names += track.name + " " + track.value("Name/UserName") + " " + track.value("DeviceChain/Mixer/Speaker/Manual") + "\n";
	}
	STRCMP_EQUAL("AudioTrack BEAT KICK true\nAudioTrack BEAT HAT true\nAudioTrack BEAT WHOLE KIT false\nAudioTrack BASS true\n", names.c_str());
	Tag const grouped = exported::readXml(bounce::liveSetXml(bounce::liveSetOf(loops, true)));
	isSound(grouped);
	// What a group has, in order, as notes on Live 12's form have it.
	Tag const& group = grouped.at("LiveSet/Tracks").inside[0];
	std::string parts;
	for (Tag const& part : group.inside) {
		parts += part.name + " ";
	}
	CHECK_TEXT(parts.ends_with(" TakeLanes LinkedTrackGroupId Slots Freeze NeedArrangerRefreeze DeviceChain "), parts.c_str());
	parts.clear();
	for (Tag const& part : group.at("DeviceChain").inside) {
		parts += part.name + " ";
	}
	STRCMP_EQUAL("AutomationLanes ClipEnvelopeChooserViewState AudioInputRouting MidiInputRouting AudioOutputRouting MidiOutputRouting Mixer DeviceChain FreezeSequencer ", parts.c_str());
}

TEST(LiveSet, WhatTheReverbAndHazeAddIsATrackWithALoopForEachScene) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48)), 288).synth(kSine, "", row(57, note(0, 48))).text();
	replace(song, "reverbAmount=\"0x80000000\"", "reverbAmount=\"0x20000000\"", song.find("instrumentPresetName=\"0\""));
	addClip(song, row(81, note(0, 24)), 384, 1);
	addClip(song, row(76, note(0, 24)), 384, 0);
	size_t const dry = song.find("instrumentPresetName=\"1\"");
	std::string clip = song.substr(song.rfind("<instrumentClip ", dry));
	clip = clip.substr(0, clip.find("</instrumentClip>") + 18);
	replace(clip, "section=\"0\"", "section=\"2\"");
	song.insert(song.find("</sessionClips>"), clip);
	Tag const set = setOf(song);
	auto const& tracks = set.at("LiveSet/Tracks").inside;
	LONGS_EQUAL(3, tracks.size());
	Tag const& returns = tracks[2];
	STRCMP_EQUAL("REVERB AND HAZE", returns.value("Name/UserName").c_str());
	auto const loop = [&](size_t scene, char const* file, char const* beats) {
		CHECK_TEXT(clipIn(returns, scene) != nullptr, file);
		STRCMP_EQUAL(file, clipIn(returns, scene)->value("SampleRef/FileRef/RelativePath").c_str());
		STRCMP_EQUAL(beats, clipIn(returns, scene)->value("Loop/LoopEnd").c_str());
	};
	loop(0, "Clips/REVERB AND HAZE - SECTION 1.WAV", "12"); // three beats against four
	loop(1, "Clips/REVERB AND HAZE - SECTION 1 CLIP 2.WAV", "4");
	loop(2, "Clips/REVERB AND HAZE - SECTION 2.WAV", "4");
	CHECK(clipIn(returns, 3) == nullptr && stopsIn(returns, 3)); // nothing there sends
	// It rings into the start of its loop.
	auto const audio = exported::read(share / "OUT" / "Clips" / "REVERB AND HAZE - SECTION 2.WAV");
	CHECK(audio.peak(0, 200) > 1000);
	reports("  REVERB AND HAZE: audio, 3 looping clips, one for each scene that sends to them\n");
	reports("It is what the scene as a whole sends");
}

TEST(LiveSet, TheReportSeparatesMissingAndUnplayedSamplesFromThosePlayed) {
	CHECK(bounce::run(options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text())).ok);
	f_mkdir("SAMPLES");
	auto const wav = sampled_song::wavFile(16.0 / 44100, sampled_song::sine(440)); // ends within one render
	for (char const* file : {"SAMPLES/LOW.WAV", "SAMPLES/HIGH.WAV", "SAMPLES/RIM.WAV"}) {
		sampled_song::writeCardFile(file, wav.data(), wav.size());
	}
	std::string const ranges = "<sampleRanges>\n<sampleRange rangeTopNote=\"60\" fileName=\"SAMPLES/LOW.WAV\" />\n"
	                           "<sampleRange fileName=\"SAMPLES/HIGH.WAV\" />\n</sampleRanges>\n";
	std::string song = SongFile(240).synth("type=\"sample\" loopMode=\"1\"", ranges, row(60, note(0, 24)))
	                       .audioClip("SAMPLES/MISSING.WAV", 0, 44100, 384).text();
	addKit(song, "BEAT", {{"KICK", -24, note(0, 24)}, {"RIM", 0, ""}});
	replace(song, "<osc1 type=\"sine\"", "<osc1 type=\"sample\" fileName=\"SAMPLES/RIM.WAV\"", song.find("<sound name=\"RIM\""));
	auto const result = bounce::run(options(song));
	CHECK_FALSE(result.ok);
	LONGS_EQUAL(1, result.lostSamples.size());
	reports("SAMPLES/MISSING.WAV: column 2 AUDIO2 (missing or can't be played)");
	reports("SAMPLES/RIM.WAV: column 1 BEAT, RIM (not played)");
	reports("SAMPLES/HIGH.WAV: column 3 0 (not played)");
	reports("SAMPLES/LOW.WAV: column 3 0 (played)");
}

// Two tracks named alike. Only the arrangement plays the sample on the audio track.
TEST(LiveSet, AFileIsCountedSeparatelyForTracksOfTheSameName) {
	CHECK(bounce::run(options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text())).ok);
	f_mkdir("SAMPLES");
	auto const wav = sampled_song::wavFile(0.5, sampled_song::sine(220));
	sampled_song::writeCardFile("SAMPLES/BOTH.WAV", wav.data(), wav.size());
	std::string song = SongFile(480).synth("type=\"sample\" fileName=\"SAMPLES/BOTH.WAV\"", "", "")
	                       .synth(kSine, "", row(69, note(0, 48))).audioClip("SAMPLES/BOTH.WAV", 0, 22050, 384).text();
	replace(song, "presetName=\"0\"", "presetName=\"AUDIO3\"");
	replace(song, "instrumentPresetName=\"0\"", "instrumentPresetName=\"AUDIO3\"");
	replace(song, "<audioTrack ", "<audioTrack clipInstances=\"0x000000000000018080000000\" ");
	replace(song, "</sessionClips>", "</arrangementOnlyClips>");
	replace(song, "<audioClip ", "</sessionClips>\n<arrangementOnlyClips>\n<audioClip ");
	for (auto const of : {bounce::Of::arrangement, bounce::Of::nothing}) {
		auto wanted = options(song);
		wanted.bars = 0;
		wanted.tracksOf = of;
		auto const result = bounce::run(wanted);
		CHECK_TEXT(result.ok, result.error.c_str());
		reports("SAMPLES/BOTH.WAV: column 3 AUDIO3 (not played)");
		reports(of == bounce::Of::arrangement ? "SAMPLES/BOTH.WAV: column 1 AUDIO3 (played)" : "SAMPLES/BOTH.WAV: column 1 AUDIO3 (not played)");
	}
}

TEST(LiveSet, TheReportNamesSamplesThatMayNotBeYours) {
	CHECK(bounce::run(options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text())).ok); // makes the card that the samples go to
	auto const wav = sampled_song::wavFile(0.5, [](double t, int) { return 0.3 * std::sin(2 * M_PI * 330 * t); });
	for (char const* folder : {"SAMPLES", "SAMPLES/PACK", "SAMPLES/RECORD"}) {
		f_mkdir(folder);
	}
	for (char const* file : {"SAMPLES/PACK/SNARE.WAV", "SAMPLES/PACK/LOOP.WAV", "SAMPLES/RECORD/REC00001.WAV"}) {
		sampled_song::writeCardFile(file, wav.data(), wav.size());
	}
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).audioClip("SAMPLES/PACK/LOOP.WAV", 0, 22050, 384)
	                       .audioClip("SAMPLES/RECORD/REC00001.WAV", 0, 22050, 384).text();
	addKit(song, "BEAT", {{"SNARE", 0, note(0, 48)}, {"KICK", -24, note(0, 24)}});
	replace(song, "<osc1 type=\"sine\" transpose=\"0\"", "<osc1 type=\"sample\" fileName=\"SAMPLES/PACK/SNARE.WAV\" transpose=\"0\"", song.find("<sound name=\"SNARE\""));
	setOf(song);
	reports("\nBEFORE YOU PASS IT ON\n");
	reports("    SAMPLES/PACK/SNARE.WAV: column 1 BEAT, SNARE (played)\n");
	reports("    SAMPLES/PACK/LOOP.WAV: column 3 AUDIO2 (played)\n");
	reports("    SAMPLES/RECORD/REC00001.WAV: column 2 AUDIO3 (played)\n");
	std::string const text = report();
	CHECK_TEXT(text.find("PACK/LOOP") < text.find("recorded on DeluQ") && text.find("recorded on DeluQ") < text.find("REC00001"), text.c_str());
	setOf(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	reports("\nBEFORE YOU PASS IT ON\n  No track plays a sample or a wavetable from a file.\n");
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
	size_t const track = text.find("\n    - SECTION 1: ");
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

TEST(LiveSet, AnExportWhoseSetCantBeWrittenKeepsItsWavs) {
	std::string const song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).text();
	for (std::string const refused : {"SONG.als", "REPORT.TXT"}) {
		auto wanted = options(song);
		exported::SmallDisk disk(refused);
		wanted.files = &disk;
		auto const result = bounce::run(wanted);
		CHECK_FALSE(result.ok);
		CHECK_TEXT(result.error.starts_with("INCOMPLETE: no ") && result.error.find(refused) != std::string::npos, result.error.c_str());
		CHECK_FALSE(fs::exists(wanted.tracks));
		fs::path const kept = wanted.tracks + " INCOMPLETE";
		CHECK(fs::exists(kept / result.loops->clips[0].file));
		CHECK_FALSE(fs::exists(kept / refused));
		CHECK(fs::exists(kept / "CLIPS.JSON"));
		fs::remove_all(kept);
	}
}

TEST(LiveSet, TheTracksAloneHaveNoSet) {
	auto wanted = options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	wanted.clips = false;
	CHECK(bounce::run(wanted).ok);
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(share / "OUT"), {}));
}
