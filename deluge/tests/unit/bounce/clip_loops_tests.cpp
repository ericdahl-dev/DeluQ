// A song's clips as loops (bounce.h, Options::clips), through the bounce's interface: a song in, a folder out, whose files are read back as
// another program would read them. What a loop has to be is read from the tracks' own files (track_files.h), which play the song for
// many bars: a loop is one of the later rounds.
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce.h"
#include "bounce_test_card.h"
#include "exported_audio.h"
#include "exported_songs.h"
#include "host_stop.h"
#include "master_record.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>
#include <tuple>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using exported::addClip;
using exported::addKit;
using exported::Audio;
using exported::kitClip;
using exported::note;
using exported::read;
using exported::replace;
using exported::row;
using exported::SmallDisk;
using sampled_song::SongFile;

constexpr uint64_t kBar = 88200; ///< At 120 BPM; 384 ticks
constexpr int32_t kSounds = 8388; ///< -60 dBFS of 24 bits
constexpr size_t kSeam = 221; ///< The last 5 ms of a loop, which fade into the round before

std::string const kSine = "type=\"sine\" retrigPhase=\"0\"";
void delay(std::string& song, char const* feedback) {
	replace(song, "delayFeedback=\"0x80000000\"", std::string("delayFeedback=\"") + feedback + "\"");
}
void cable(std::string& song, std::string const& source, std::string const& destination, size_t after = 0) {
	replace(song, "</soundParams>", "<patchCables>\n<patchCable source=\"" + source + "\" destination=\"" + destination
	                                    + "\" amount=\"0x3FFFFFE8\" />\n</patchCables>\n</soundParams>", after);
}

} // namespace

TEST_GROUP(ClipLoops) {
	fs::path share;
	void setup() override {
		char name[] = "/tmp/clip-loops-XXXXXX";
		share = mkdtemp(name);
	}
	void teardown() override {
		host_stop::reset();
		fs::remove_all(share);
	}
	bounce::Options options(std::string const& song, char const* folder = "SONG") {
		fs::remove_all(share / folder);
		std::ofstream(share / "SONG.XML", std::ios::binary) << song;
		return {.card = bounceTestCard(), .songFile = (share / "SONG.XML").string(), .tracks = (share / folder).string(), .clips = true, .bars = 0.25,
		        .tailSeconds = 0};
	}
	bounce::ClipLoops loops(std::string const& song) {
		auto const result = bounce::run(options(song));
		CHECK_TEXT(result.ok, result.error.c_str());
		CHECK(result.loops.has_value());
		return *result.loops;
	}
	/// The song's only clip.
	bounce::ClipLoop loop(std::string const& song) {
		auto const all = loops(song);
		LONGS_EQUAL(1, all.clips.size());
		return all.clips[0];
	}
	Audio audio(bounce::ClipLoop const& loop) {
		CHECK_TEXT(!loop.file.empty(), loop.track.c_str());
		return read(share / "SONG" / loop.file);
	}
	/// What a track plays of a song for this many bars.
	Audio played(std::string const& song, double bars, char const* file = "01 0.WAV") {
		auto wanted = options(song, "PLAYED");
		wanted.clips = false;
		wanted.bars = bars;
		auto const result = bounce::run(wanted);
		CHECK_TEXT(result.ok, result.error.c_str());
		return read(share / "PLAYED" / file);
	}
	/// How far, at most, the loop is from what was played from this frame on, but for the fade at its end.
	static int32_t off(Audio const& loop, Audio const& played, size_t from) {
		CHECK(from + loop.left.size() <= played.left.size());
		CHECK(loop.peak() > kSounds);
		int32_t most = 0;
		for (size_t i = 0; i + kSeam < loop.left.size(); i++) {
			most = std::max({most, std::abs(loop.left[i] - played.left[from + i]), std::abs(loop.right[i] - played.right[from + i])});
		}
		return most;
	}
	static void isPlayed(Audio const& loop, Audio const& played, size_t from, int32_t within = 0) {
		int32_t const most = off(loop, played, from);
		CHECK_TEXT(most <= within, ("off by up to " + std::to_string(most)).c_str());
	}
	/// The biggest step from one frame to the next, and the one where the loop's end meets its start.
	static std::pair<int32_t, int32_t> steps(Audio const& loop) {
		int32_t most = 0;
		for (size_t i = 1; i + kSeam < loop.left.size(); i++) {
			most = std::max(most, std::abs(loop.left[i] - loop.left[i - 1]));
		}
		return {most, std::abs(loop.left.front() - loop.left.back())};
	}
	static void tells(bounce::ClipLoop const& loop, char const* what) {
		bool const told = std::any_of(loop.notes.begin(), loop.notes.end(), [&](auto const& note) { return note.find(what) != std::string::npos; });
		CHECK_TEXT(told, (std::string(what) + ": not told of; told: " + (loop.notes.empty() ? "nothing" : loop.notes[0])).c_str());
	}
	static void tellsNothing(bounce::ClipLoop const& loop) { STRCMP_EQUAL("", loop.notes.empty() ? "" : loop.notes[0].c_str()); }
};

TEST(ClipLoops, EveryClipHasAFileNamedByItsTrackAndSection) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).synth(kSine, "", row(57, note(0, 48))).text();
	replace(song, "\"0\" presetFolder", "\"LEAD/1\" presetFolder");
	replace(song, "\"0\" instrumentPresetFolder", "\"LEAD/1\" instrumentPresetFolder");
	addClip(song, row(60, note(0, 48)), 768, 2, true);
	addClip(song, row(62, note(0, 48)), 384, 2);
	addClip(song, "", 384, 3);
	auto const all = loops(song);
	std::vector<std::string> files;
	for (auto const& entry : fs::recursive_directory_iterator(share / "SONG")) {
		files.push_back(fs::relative(entry.path(), share / "SONG").string());
	}
	std::sort(files.begin(), files.end());
	std::string names;
	for (auto const& file : files) {
		names += file + "\n";
	}
	// The song view's first column is the song's last track. The clip of section 4 has no notes. The set: live_set_tests.cpp.
	STRCMP_EQUAL("01 1.WAV\n02 LEAD_1.WAV\nAbleton Project Info\nCLIPS.JSON\nCLIPS.TXT\nClips\nClips/01 1 - SECTION 1.WAV\nClips/02 LEAD_1 - SECTION 1.WAV\n"
	             "Clips/02 LEAD_1 - SECTION 3 CLIP 2.WAV\nClips/02 LEAD_1 - SECTION 3.WAV\nREPORT.TXT\nSONG.als\n", names.c_str());
	UNSIGNED_LONGS_EQUAL(44100, audio(all.clips[2]).left.size()); // two bars at 480
	LONGS_EQUAL(5, all.clips.size());
	STRCMP_EQUAL("", all.clips[4].file.c_str());
	tells(all.clips[4], "no sound");
}

TEST(ClipLoops, TheListSaysWhatASetNeedsToKnow) {
	std::string song = SongFile(97).synth(kSine, "", row(69, note(0, 48))).text();
	replace(song, "presetName=\"0\"", "presetName=\"A\\B\"");
	replace(song, "instrumentPresetName=\"0\"", "instrumentPresetName=\"A\\B\" clipName=\"VERSE\"");
	addClip(song, row(60, note(0, 48, "00")), 288, 1);
	loops(song);
	std::ifstream in(share / "SONG" / "CLIPS.JSON");
	std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	// Not here: the colors, and how loud.
	for (std::string const until : {"\"color\": \"", "\"peakDb\": "}) {
		for (size_t at = 0; (at = text.find(until, at)) != std::string::npos;) {
			at += until.size();
			text.erase(at, text.find_first_of(",\"", at) - at);
		}
	}
	// A bar at 97 BPM is 109113.402 samples.
	STRCMP_EQUAL("{\n  \"song\": \"SONG\",\n  \"tempo\": 97,\n", text.substr(0, text.find("97") + 4).c_str());
	std::string const rest = text.substr(text.find("  \"timeSignature\""));
	STRCMP_EQUAL("  \"timeSignature\": [4, 4],\n  \"tracks\": [\n"
	             "    {\"track\": 1, \"name\": \"A\\\\B\", \"kind\": \"synth\", \"color\": \"\"}\n  ],\n  \"sections\": [\n"
	             "    {\"section\": 1, \"color\": \"\"},\n    {\"section\": 2, \"color\": \"\"}\n  ],\n  \"clips\": [\n"
	             "    {\"track\": 1, \"trackName\": \"A\\\\B\", \"section\": 1, \"clipInSection\": 1, \"name\": \"VERSE\", \"on\": true, \"clipBeats\": 4,\n"
	             "     \"file\": \"Clips/01 A_B - SECTION 1.WAV\", \"beats\": 4, \"frames\": 109113, \"exactFrames\": 109113.402",
	             rest.substr(0, rest.find("109113.402") + 10).c_str());
	CHECK(rest.find("\"channels\": 1, \"peakDb\": , \"exact\": true, \"notes\": []}") != std::string::npos);
	CHECK_TEXT(rest.find("\"section\": 2, \"clipInSection\": 1, \"name\": \"VERSE\", \"on\": false, \"clipBeats\": 3,\n     \"file\": null, \"exact\": false, "
	                "\"notes\": [\"it makes no sound: no file\"]}\n  ]\n}\n") != std::string::npos, rest.c_str());
}

// Its length is the nearest whole number of samples to the exact one, worked out by hand; the list has the exact one too.
TEST(ClipLoops, ALoopIsAsLongAsItsClipToTheNearestSample) {
	for (auto const& [bpm, ticks, exact] : std::vector<std::tuple<double, int, double>>{
	         {120, 384, 88200}, {97, 384, 109113.402}, {126.3, 384, 83800.475}, {126.3, 288, 62850.356}, {133.7, 1152, 237486.911}}) {
		auto const told = loop(SongFile(bpm).synth(kSine, "", row(69, note(0, 48) + note(96, 48)), ticks).text());
		CHECK_TEXT(std::abs(exact - told.exactFrames) < 0.05, std::to_string(told.exactFrames).c_str());
		DOUBLES_EQUAL(ticks / 96.0, told.beats, 0);
		UNSIGNED_LONGS_EQUAL(std::lround(exact), audio(told).left.size());
		UNSIGNED_LONGS_EQUAL(std::lround(exact), told.frames);
		CHECK(audio(told).starts() <= 20); // the first note, whole, and none ahead of it
	}
}

// An echo of the last note is heard in the start of the loop, as when the clip goes round.
TEST(ClipLoops, ALoopIsARoundThatAnotherWentBefore) {
	std::string song = SongFile(120).synth(kSine, "", row(81, note(336, 24))).text();
	delay(song, "0xD8000000");
	auto const told = loop(song);
	auto const heard = audio(told);
	auto const song8 = played(song, 8);
	CHECK(song8.peak(0, 336 * kBar / 384 - 100) == 0); // the first time round there's nothing yet
	CHECK(heard.peak(0, kBar / 8) > kSounds);
	isPlayed(heard, song8, 2 * kBar);
	isPlayed(heard, song8, 6 * kBar, 2100); // -72 dBFS: and so it goes on
	tellsNothing(told);
}

// The feedback is so high that the echo goes on for longer than the clip had played: it is rendered again.
TEST(ClipLoops, ALongTailIsWholeInTheLoop) {
	std::string song = SongFile(240).synth(kSine, "", row(81, note(0, 24))).text();
	delay(song, "0xF8000000");
	auto const told = loop(song);
	auto const steady = played(song, 40);
	isPlayed(audio(told), steady, 39 * kBar / 2, 2100);
	// Four seconds before it aren't enough for that.
	CHECK(off(audio(told), steady, 4 * kBar / 2) > 2100);
	tellsNothing(told);
}

TEST(ClipLoops, ASoundThatNeverDiesAwayIsToldOf) {
	std::string song = SongFile(240).synth(kSine, "", row(81, note(0, 24))).text();
	delay(song, "0x10000000");
	auto const told = loop(song);
	tells(told, "hadn't died away");
	CHECK(audio(told).peak() > kSounds);
}

// A note held all the way round, whose oscillator doesn't come round with the loop: its end wouldn't meet its start.
TEST(ClipLoops, TheSeamIsNoStep) {
	for (double const bpm : {120.0, 97.0, 126.3}) {
		for (int const pitch : {33, 45, 58}) {
			auto const heard = audio(loop(SongFile(bpm).synth(kSine, "", row(pitch, note(0, 384))).text()));
			CHECK(heard.peak() > kSounds);
			auto const [steepest, seam] = steps(heard);
			CHECK_TEXT(seam <= steepest * 1.1, (std::to_string(bpm) + " BPM, note " + std::to_string(pitch) + ": a step of " + std::to_string(seam)
			                                    + " where its own are " + std::to_string(steepest)).c_str());
		}
	}
}

TEST(ClipLoops, RowsOfTheirOwnLengthsPlayUntilTheyMeet) {
	std::string const song = SongFile(240).synth(kSine, "", row(69, note(0, 24)) + row(81, note(0, 24), "length=\"288\"")).text();
	auto const told = loop(song);
	DOUBLES_EQUAL(4, told.clipBeats, 0);
	DOUBLES_EQUAL(12, told.beats, 0);
	isPlayed(audio(told), played(song, 6), 3 * kBar / 2);
	tellsNothing(told);
	// 5, 7, 9 and 11 sixteenths meet after 216 bars.
	std::string rows;
	for (int const sixteenths : {5, 7, 9, 11}) {
		rows += row(60 + sixteenths, note(0, 12), "length=\"" + std::to_string(sixteenths * 24) + "\"");
	}
	tells(loop(SongFile(960).synth(kSine, "", rows).text()), "lengths of their own");
}

TEST(ClipLoops, AClipThatGoesThereAndBackIsInItsFileThereAndBack) {
	std::string song = SongFile(240).synth(kSine, "", row(69, note(0, 24)) + row(81, note(96, 24))).text();
	replace(song, "isPlaying=\"1\"", "isPlaying=\"1\" sequenceDirection=\"pingpong\"");
	auto const told = loop(song);
	DOUBLES_EQUAL(8, told.beats, 0);
	isPlayed(audio(told), played(song, 6), 4 * kBar / 2);
	tellsNothing(told);
}

// Its note is at the start, for a quarter of the bar: backward, it is the bar's last quarter.
TEST(ClipLoops, AReversedClipIsReversed) {
	std::string song = SongFile(240).synth(kSine, "", row(69, note(0, 96))).text();
	replace(song, "isPlaying=\"1\"", "isPlaying=\"1\" sequenceDirection=\"reverse\"");
	auto const told = loop(song);
	DOUBLES_EQUAL(4, told.beats, 0);
	auto const heard = audio(told);
	LONGS_EQUAL(0, heard.peak(2000, 3 * 11025 - 100));
	CHECK(heard.peak(3 * 11025 + 100, 44100 - kSeam) > kSounds);
}

// The high note plays the first time of two, the low one always.
TEST(ClipLoops, NotesOfEverySoManyRoundsAreInTheFileInTheirRounds) {
	std::string const song = SongFile(240).synth(kSine, "", row(69, note(0, 24)) + row(81, note(96, 24, "15"))).text();
	auto const told = loop(song);
	DOUBLES_EQUAL(8, told.beats, 0);
	auto const heard = audio(told);
	CHECK(heard.peak(11025 + 100, 11025 + 2000) > kSounds);
	LONGS_EQUAL(0, heard.peak(44100 + 11025 + 100, 44100 + 11025 + 2000));
	tellsNothing(told);
}

TEST(ClipLoops, WhatALoopCantHoldIsToldOf) {
	auto const with = [&](std::string const& condition) {
		return loop(SongFile(480).synth(kSine, "", row(69, note(0, 24)) + row(81, note(96, 24, condition.c_str()))).text());
	};
	tells(with("0A"), "by chance");
	tells(with("00"), "Fill");
	auto const once = [&](std::string const& iterance) {
		std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 24)) + "<noteRow y=\"81\" noteDataWithSplitProb=\"0x00000060000000186440140"
		                                                                         + iterance + "00\" />\n").text();
		return loop(song);
	};
	tells(once("001"), "first time round");
	tells(once("002"), "last time round");
	// The third of every eight rounds of nine bars: 72 bars.
	std::string song = SongFile(960).synth(kSine, "", row(69, note(0, 24)) + "<noteRow y=\"81\" noteDataWithSplitProb=\"0x000000600000001864401408"
	                                                                         "0400\" />\n", 9 * 384).text();
	auto const far = loop(song);
	tells(far, "every so many times round");
	DOUBLES_EQUAL(36, far.beats, 0);
}

TEST(ClipLoops, AClipShorterThanABeatIsInItsFileSeveralTimes) {
	auto const tick = loop(SongFile(97).synth(kSine, "", row(69, note(0, 1)), 1).text());
	DOUBLES_EQUAL(1 / 96.0, tick.clipBeats, 1e-9);
	DOUBLES_EQUAL(1, tick.beats, 0);
	UNSIGNED_LONGS_EQUAL(27278, audio(tick).left.size()); // 27278.35
	auto const third = loop(SongFile(120).synth(kSine, "", row(69, note(0, 12)), 36).text());
	DOUBLES_EQUAL(1.125, third.beats, 0);
}

TEST(ClipLoops, AClipOf64BarsIsWhole) {
	std::string const song = SongFile(960).synth(kSine, "", row(69, note(0, 24) + note(63 * 384, 384)), 64 * 384).text();
	auto const told = loop(song);
	DOUBLES_EQUAL(256, told.beats, 0);
	UNSIGNED_LONGS_EQUAL(64 * kBar / 8, told.frames);
	auto const heard = audio(told);
	CHECK(heard.peak(63 * kBar / 8 + 100, 64 * kBar / 8 - kSeam) > kSounds);
	LONGS_EQUAL(0, heard.peak(kBar / 8, 63 * kBar / 8 - 100));
}

// Three sixteenths with the second sixteenth of each eighth late: the clip starts in the middle of an eighth every other time.
TEST(ClipLoops, SwingComesRoundWithTheClip) {
	std::string song = SongFile(120).synth(kSine, "", row(69, note(0, 6)) + row(81, note(24, 6) + note(48, 6)), 72).text();
	replace(song, "swingAmount=\"0\" swingInterval=\"7\"", "swingAmount=\"20\" swingInterval=\"8\"");
	auto const told = loop(song);
	DOUBLES_EQUAL(1.5, told.beats, 0);
	isPlayed(audio(told), played(song, 6), 6 * kBar * 72 / 384 * 2); // 144 ticks a file: after four seconds, the sixth
	tellsNothing(told);
}

TEST(ClipLoops, AnLfoInTimeComesRoundAndAFreeOneIsToldOf) {
	auto const with = [&](std::string const& lfo, std::string const& source, std::string const& notes, char const* destination = "volume") {
		std::string song = SongFile(480).synth(kSine, "", row(69, notes)).text();
		replace(song, "<unison ", lfo + "\n<unison ");
		cable(song, source, destination);
		return song;
	};
	std::string const plain = note(0, 192);
	// A whole note at the song's resolution is two bars here.
	std::string const inTime = with("<lfo1 type=\"triangle\" syncLevel=\"1\" />", "lfo1", plain);
	auto const synced = loop(inTime);
	DOUBLES_EQUAL(8, synced.beats, 0);
	tellsNothing(synced);
	isPlayed(audio(synced), played(inTime, 12), 8 * kBar / 4, 2100);
	tells(loop(with("<lfo1 type=\"triangle\" syncLevel=\"0\" />", "lfo1", plain)), "LFO runs at a speed of its own");
	tells(loop(with("<lfo1 type=\"sah\" syncLevel=\"1\" />", "lfo1", plain)), "LFO moves by chance");
	// One that starts with each note is the same each time, unless the note is held for ever.
	tellsNothing(loop(with("<lfo2 type=\"triangle\" syncLevel=\"0\" />", "lfo2", plain)));
	tells(loop(with("<lfo2 type=\"triangle\" syncLevel=\"0\" />", "lfo2", note(0, 384))), "LFO runs at a speed of its own");
	// Not the volume: by chance the only note could be silent.
	tells(loop(with("", "random", plain, "pan")), "from note to note");
}

TEST(ClipLoops, EffectsAndArpeggiosThatDontComeRoundAreToldOf) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 192))).text();
	replace(song, "modFXType=\"none\" maxVoices", "modFXType=\"flanger\" maxVoices");
	tells(loop(song), "flanger");
	auto const arp = [&](std::string const& settings, int length) {
		std::string text = SongFile(480).synth(kSine, "", row(69, note(0, length)) + row(72, note(0, length))).text();
		replace(text, "<noteRows>", "<arpeggiator " + settings + " numOctaves=\"2\" syncLevel=\"6\" />\n<noteRows>");
		return loop(text);
	};
	tellsNothing(arp("arpMode=\"arp\" noteMode=\"up\" octaveMode=\"up\"", 192));
	tells(arp("arpMode=\"arp\" noteMode=\"up\" octaveMode=\"up\"", 384), "arpeggio runs on");
	tells(arp("arpMode=\"arp\" noteMode=\"random\" octaveMode=\"up\"", 192), "arpeggiator plays by chance");
}

// The clips can't sound together: each has a render of its own.
TEST(ClipLoops, TwoClipsOfATrackInASectionAreEachTheirOwn) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 24))).text();
	addClip(song, row(81, note(192, 24)), 384, 0, true);
	auto const all = loops(song);
	LONGS_EQUAL(2, all.clips.size());
	auto const first = audio(all.clips[0]);
	auto const second = audio(all.clips[1]);
	CHECK(first.peak(100, 2000) > kSounds);
	LONGS_EQUAL(0, first.peak(11025, 13000));
	LONGS_EQUAL(0, second.peak(100, 11000));
	CHECK(second.peak(11025 + 100, 13000) > kSounds);
}

// The first synth ducks the second. The ducker's clip in the second section is two bars long.
TEST(ClipLoops, ALoopIsDuckedByItsSectionsClips) {
	std::string song = SongFile(240).synth(kSine, "", row(45, note(0, 24))).synth(kSine, "", row(69, note(0, 384))).text();
	replace(song, "maxVoices=\"8\"", "maxVoices=\"8\" sideChainSend=\"2147483647\"");
	size_t const pad = song.find("instrumentPresetName=\"1\"");
	cable(song, "compressor", "volumePostReverbSend", pad);
	addClip(song, row(45, note(384, 24)), 768, 1);
	size_t const from = song.rfind("<instrumentClip ", song.find("instrumentPresetName=\"1\""));
	std::string clip = song.substr(from, song.find("</instrumentClip>\n", from) + 18 - from);
	for (int const section : {1, 2}) {
		std::string another = clip;
		replace(another, "section=\"0\"", "section=\"" + std::to_string(section) + "\"");
		song.insert(song.find("</sessionClips>"), another);
	}
	auto const all = loops(song);
	auto const& ducked = all.clips[0];
	STRCMP_EQUAL("Clips/01 1 - SECTION 1.WAV", ducked.file.c_str());
	auto const one = audio(ducked);
	CHECK(one.peak(600, 1200) < one.peak(20000, 22000) / 2);
	tellsNothing(ducked);
	auto const& two = all.clips[2];
	STRCMP_EQUAL("Clips/01 1 - SECTION 2.WAV", two.file.c_str());
	DOUBLES_EQUAL(8, two.beats, 0);
	auto const bars = audio(two);
	CHECK(bars.peak(600, 1200) > bars.peak(20000, 22000) / 2);
	CHECK(bars.peak(44100 + 600, 44100 + 1200) < bars.peak(20000, 22000) / 2);
	auto const& alone = all.clips[4];
	STRCMP_EQUAL("Clips/01 1 - SECTION 3.WAV", alone.file.c_str());
	tells(alone, "it isn't ducked: what ducks it (0) has no clip in its section");
	CHECK(audio(alone).peak(600, 1200) > one.peak(20000, 22000) / 2);
}

// The kit's clip in section 2 leaves the kick out, so nothing ducks the pad there in the song either. In section 3 the kit has no clip.
TEST(ClipLoops, AClipThatIsntDuckedBecauseTheDuckersClipLeavesItOutIsAsInTheSong) {
	std::string song = SongFile(240).synth(kSine, "", row(69, note(0, 384))).text();
	cable(song, "compressor", "volumePostReverbSend");
	size_t const from = song.find("<instrumentClip ");
	std::string const pad = song.substr(from, song.find("</instrumentClip>\n", from) + 18 - from);
	std::vector<exported::DrumOfAKit> drums{{"KICK", -24, note(0, 24), "polyphonic=\"poly\" sideChainSend=\"2147483647\""}, {"HAT", 24, note(96, 24)}};
	addKit(song, "BEAT", drums);
	drums[0].notes = "";
	for (int const section : {1, 2}) {
		std::string another = pad;
		replace(another, "section=\"0\"", "section=\"" + std::to_string(section) + "\"");
		song.insert(song.find("</sessionClips>"), another + (section == 1 ? kitClip("BEAT", drums, 384, 1, exported::kPlainKit) : ""));
	}
	auto const all = loops(song);
	auto const of = [&](int section) {
		return *std::find_if(all.clips.begin(), all.clips.end(), [&](auto const& clip) { return clip.track == "0" && clip.section == section; });
	};
	tellsNothing(of(1));
	tellsNothing(of(2));
	tells(of(3), "what ducks it (BEAT) has no clip in its section");
}

// The hat has no notes in section 2, the rim none at all.
TEST(ClipLoops, EachDrumOfAKitIsALoopOfItsOwn) {
	std::string song = SongFile(240).text();
	std::vector<exported::DrumOfAKit> drums{{"KICK/1", -24, note(0, 24)}, {"HAT", 24, note(96, 24) + note(192, 24, "0A")}, {"RIM", 12, ""}};
	addKit(song, "BEAT", drums);
	drums[1].notes = "";
	song.insert(song.find("</sessionClips>"), kitClip("BEAT", drums, 768, 1, exported::kPlainKit));
	auto const all = loops(song);
	std::vector<std::string> files;
	for (auto const& entry : fs::directory_iterator(share / "SONG" / "Clips")) {
		files.push_back(entry.path().filename().string());
	}
	std::sort(files.begin(), files.end());
	LONGS_EQUAL(3, files.size());
	STRCMP_EQUAL("01 BEAT 01 KICK_1 - SECTION 1.WAV", files[0].c_str());
	STRCMP_EQUAL("01 BEAT 01 KICK_1 - SECTION 2.WAV", files[1].c_str());
	STRCMP_EQUAL("01 BEAT 02 HAT - SECTION 1.WAV", files[2].c_str());
	auto const kick = read(share / "SONG" / "Clips" / files[0]);
	auto const hat = read(share / "SONG" / "Clips" / files[2]);
	UNSIGNED_LONGS_EQUAL(kBar / 2, kick.left.size());
	UNSIGNED_LONGS_EQUAL(kBar / 2, hat.left.size());
	UNSIGNED_LONGS_EQUAL(kBar, read(share / "SONG" / "Clips" / files[1]).left.size());
	LONGS_EQUAL(0, kick.peak(11025, 13000));
	// What is up to chance is told of the drum that has it.
	for (auto const& clip : all.clips) {
		if (clip.file.find("KICK") != std::string::npos) {
			tellsNothing(clip);
		}
		else if (!clip.file.empty()) {
			tells(clip, "by chance");
		}
	}
	std::string const text = bounce::loopsAsText(all);
	CHECK_TEXT(text.find("  BEAT, section 1: these drums make no sound, so they have no file: RIM\n") != std::string::npos, text.c_str());
	CHECK_TEXT(text.find("  BEAT, section 2: these drums make no sound, so they have no file: HAT, RIM\n") != std::string::npos, text.c_str());
}

// Off, soloed, playing once, saved in the arranger with an arrangement: each is there, whole.
TEST(ClipLoops, WhatIsOnInTheSongDoesntMatter) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).synth(kSine, "", row(57, note(0, 48)))
	                       .synth(kSine, "", row(81, note(0, 48))).text();
	replace(song, "isPlaying=\"1\"", "isPlaying=\"0\"");
	replace(song, "isPlaying=\"1\" isSoloing=\"0\"", "isPlaying=\"1\" isSoloing=\"1\"");
	replace(song, "isSoloing=\"0\"", "isSoloing=\"0\" launchStyle=\"once\"", song.find("instrumentPresetName=\"2\""));
	replace(song, "<sound presetName=\"0\"", "<sound clipInstances=\"0x000000000000030000000000\" presetName=\"0\"");
	replace(song, "<song ", "<song inArrangementView=\"1\" ");
	auto const all = loops(song);
	LONGS_EQUAL(3, all.clips.size());
	for (auto const& clip : all.clips) {
		auto const heard = audio(clip);
		CHECK_TEXT(heard.peak(100, 4000) > kSounds, clip.track.c_str());
		LONGS_EQUAL_TEXT(clip.track == "1", clip.on, clip.track.c_str());
	}
	tells(all.clips[0], "plays once when it is launched");
	tellsNothing(all.clips[1]);
}

// A file from its first frame, with opposite levels at the ends. Compare the join with the same restart in the song.
TEST(ClipLoops, AHardRestartAddsNoClick) {
	CHECK(bounce::run(options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text())).ok);
	f_mkdir("SAMPLES");
	auto const wav = sampled_song::wavFile(1, [](double t, int side) { return (side ? -0.3 : 0.4) * std::cos(2 * M_PI * 55.5 * t); }, {.channels = 2});
	sampled_song::writeCardFile("SAMPLES/RESTART.WAV", wav.data(), wav.size());
	std::string const song = SongFile(240).audioClip("SAMPLES/RESTART.WAV", 0, 44100, 384).text();
	auto const heard = audio(loop(song));
	auto const full = played(song, 6, "01 AUDIO1.WAV");
	UNSIGNED_LONGS_EQUAL(44100, heard.left.size());
	LONGS_EQUAL(2, heard.channels);
	auto const check = [&](auto const& loop, auto const& track) {
		size_t const start = 4 * loop.size();
		CHECK(loop.size() >= kSeam && track.size() >= start + kSeam);
		CHECK(std::abs(track[start] - track[start - 1]) > kSounds);
		for (size_t i = 0; i < kSeam; i++) {
			LONGS_EQUAL(track[start + i], loop[i]);
			LONGS_EQUAL(track[start - 1 - i], loop[loop.size() - 1 - i]);
		}
	};
	check(heard.left, full.left);
	check(heard.right, full.right);
}

TEST(ClipLoops, AudioClipsAndKitsLoopToo) {
	CHECK(bounce::run(options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text())).ok); // makes the card that the sample goes to
	f_mkdir("SAMPLES");
	auto const wav = sampled_song::wavFile(1, [](double t, int) { return 0.3 * std::sin(2 * M_PI * 330 * t); });
	sampled_song::writeCardFile("SAMPLES/SECOND.WAV", wav.data(), wav.size());
	std::string song = SongFile(240).audioClip("SAMPLES/SECOND.WAV", 0, 44100, 384).text();
	addKit(song, "BEAT", {{"KICK", -24, note(96, 24)}}, exported::kPlainKit, 192);
	auto const all = loops(song);
	LONGS_EQUAL(2, all.clips.size());
	STRCMP_EQUAL("Clips/01 BEAT 01 KICK - SECTION 1.WAV", all.clips[0].file.c_str());
	auto const kit = audio(all.clips[0]);
	UNSIGNED_LONGS_EQUAL(22050, kit.left.size());
	LONGS_EQUAL(0, kit.peak(0, 11000));
	CHECK(kit.peak(11025 + 200, 13000) > kSounds);
	auto const second = audio(all.clips[1]);
	UNSIGNED_LONGS_EQUAL(44100, second.left.size());
	CHECK(second.peak() > kSounds);
	auto const [steepest, seam] = steps(second);
	CHECK(seam <= steepest * 1.1); // 330 cycles, whole
	tellsNothing(all.clips[0]);
	tellsNothing(all.clips[1]);
}

// Samples that take turns, one to a note: a loud one, a quiet one and one in between.
TEST(ClipLoops, SamplesThatTakeTurnsComeRound) {
	CHECK(bounce::run(options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text())).ok); // makes the card that the samples go to
	f_mkdir("SAMPLES");
	// Names that no other test has: the engine keeps a file that it has loaded, whatever is written over it.
	for (auto const& [name, level] : std::vector<std::pair<std::string, double>>{{"TURNLOUD", 0.4}, {"TURNQUIET", 0.1}, {"TURNMIDDLE", 0.2}}) {
		auto const wav = sampled_song::wavFile(0.1, [level = level](double t, int) { return level * std::sin(2 * M_PI * 440 * t); });
		sampled_song::writeCardFile("SAMPLES/" + name + ".WAV", wav.data(), wav.size());
	}
	auto const turns = [](std::vector<std::string> const& others, std::string const& notes, int mode = 0, char const* bands = "", int ticks = 384) {
		std::string const zone = "<zone startSamplePos=\"0\" endSamplePos=\"4410\" />\n";
		std::string tags = zone + "<rrMode>" + std::to_string(mode) + "</rrMode>\n<roundRobinAlternates>\n";
		for (std::string const& other : others) {
			tags += "<alternate fileName=\"SAMPLES/" + other + ".WAV\" " + bands + ">\n" + zone + "</alternate>\n";
		}
		return SongFile(240).synth("type=\"sample\" loopMode=\"1\" fileName=\"SAMPLES/TURNLOUD.WAV\"", tags + "</roundRobinAlternates>\n", notes, ticks).text();
	};
	// A bar is a second here, of 4 beats. One note a bar, two samples: two bars, in which both are.
	auto const two = loop(turns({"TURNQUIET"}, row(60, note(96, 24))));
	DOUBLES_EQUAL(8, two.beats, 0);
	tellsNothing(two);
	auto const heard = audio(two);
	int32_t const first = heard.peak(11025, 11025 + 4000);
	int32_t const second = heard.peak(44100 + 11025, 44100 + 11025 + 4000);
	CHECK(std::min(first, second) > kSounds);
	DOUBLES_EQUAL(4, double(std::max(first, second)) / std::min(first, second), 0.1);
	// Two notes a bar are both samples in a bar. Three samples need three bars for them.
	DOUBLES_EQUAL(4, loop(turns({"TURNQUIET"}, row(60, note(0, 24) + note(96, 24)))).beats, 0);
	DOUBLES_EQUAL(12, loop(turns({"TURNQUIET", "TURNMIDDLE"}, row(60, note(0, 24) + note(96, 24)))).beats, 0);
	// A note of every second round: the samples have had their turns after four.
	DOUBLES_EQUAL(16, loop(turns({"TURNQUIET"}, row(60, note(96, 24, "15")))).beats, 0);
	// Picked by chance; and by velocity, where the second sample is for softer notes than these.
	tells(loop(turns({"TURNQUIET"}, row(60, note(0, 24)), 1)), "samples are picked by chance");
	auto const byVelocity = loop(turns({"TURNQUIET"}, row(60, note(0, 24)), 3, "velocityRangeMin=\"1\" velocityRangeMax=\"40\""));
	DOUBLES_EQUAL(4, byVelocity.beats, 0);
	tellsNothing(byVelocity);
	DOUBLES_EQUAL(8, loop(turns({"TURNQUIET"}, row(60, note(0, 24)), 3)).beats, 0);
	// Two rounds of 33 bars are too many.
	auto const tooLong = loop(turns({"TURNQUIET"}, row(60, note(0, 24)), 0, "", 33 * 384));
	DOUBLES_EQUAL(33 * 4, tooLong.beats, 0);
	tells(tooLong, "take turns don't come round");
}

TEST(ClipLoops, ASongWithNothingOnHasLoopsAndNoTracks) {
	std::string song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).text();
	replace(song, "isPlaying=\"1\"", "isPlaying=\"0\"");
	auto wanted = options(song);
	wanted.bars = 0;
	auto const result = bounce::run(wanted);
	CHECK_TEXT(result.ok, result.error.c_str());
	CHECK_TEXT(result.noTracks.find("nothing is on") != std::string::npos, result.noTracks.c_str());
	LONGS_EQUAL(0, result.tracks.size());
	CHECK(audio(result.loops->clips[0]).peak() > kSounds);
}

TEST(ClipLoops, AClipThatCantBeWrittenIsToldOfAndTheOthersAreThere) {
	std::string const song = SongFile(480).synth(kSine, "", row(69, note(0, 48))).synth(kSine, "", row(57, note(0, 48))).text();
	auto wanted = options(song);
	SmallDisk disk("Clips/01 1");
	wanted.files = &disk;
	auto const result = bounce::run(wanted);
	CHECK_FALSE(result.ok);
	STRCMP_EQUAL("missing: 1 section 1 (the file couldn't be made)", result.error.c_str());
	STRCMP_EQUAL("", result.loops->clips[0].file.c_str());
	CHECK(audio(result.loops->clips[1]).peak() > kSounds);
	std::string const words = bounce::loopsAsText(*result.loops);
	CHECK_TEXT(words.find("  1, section 1: MISSING, the file couldn't be made\n") != std::string::npos, words.c_str());
}

TEST(ClipLoops, AnExportThatIsStoppedLeavesNothing) {
	auto wanted = options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	SmallDisk disk("nothing");
	disk.stopAtTheClips = true;
	wanted.files = &disk;
	auto const result = bounce::run(wanted);
	host_stop::reset();
	CHECK_FALSE(result.ok);
	CHECK(!result.error.empty());
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(share), {})); // the song's file
}

// The disk is full once the WAVs are on it: they stay, in a folder whose name says that it isn't all.
TEST(ClipLoops, AnExportWithoutItsListsKeepsItsWavs) {
	auto wanted = options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	SmallDisk disk("CLIPS.");
	wanted.files = &disk;
	auto const result = bounce::run(wanted);
	CHECK_FALSE(result.ok);
	STRCMP_EQUAL(("INCOMPLETE: no CLIPS.JSON, CLIPS.TXT (the disk is full, or a write failed). The rest is in " + wanted.tracks + " INCOMPLETE").c_str(),
	             result.error.c_str());
	CHECK_FALSE(fs::exists(wanted.tracks));
	fs::path const kept = wanted.tracks + " INCOMPLETE";
	CHECK(read(kept / "01 0.WAV").peak() > kSounds);
	CHECK(read(kept / result.loops->clips[0].file).peak() > kSounds);
	CHECK(fs::exists(kept / "REPORT.TXT"));
	CHECK_FALSE(fs::exists(kept / ".unfinished"));
	// The next one that is incomplete leaves it alone.
	auto const next = bounce::run(wanted);
	CHECK_TEXT(next.error.ends_with(" INCOMPLETE 2"), next.error.c_str());
	CHECK(fs::exists(kept / "01 0.WAV"));
	CHECK(fs::exists(fs::path(wanted.tracks + " INCOMPLETE 2") / "01 0.WAV"));
}

// Full before the first loop: the tracks' files are whole.
TEST(ClipLoops, AnExportWithoutRoomForItsLoopsKeepsItsTracks) {
	auto wanted = options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	SmallDisk disk("nothing");
	disk.refusesFolder = "Clips";
	wanted.files = &disk;
	auto const result = bounce::run(wanted);
	CHECK_FALSE(result.ok);
	CHECK_TEXT(result.error.starts_with("INCOMPLETE: no Clips, CLIPS.JSON, CLIPS.TXT, SONG.als, REPORT.TXT ("), result.error.c_str());
	CHECK(read(fs::path(wanted.tracks + " INCOMPLETE") / "01 0.WAV").peak() > kSounds);
}

TEST(ClipLoops, LoopsWithoutATracksFolderAreRefused) {
	auto wanted = options(SongFile(480).synth(kSine, "", row(69, note(0, 48))).text());
	wanted.out = (share / "mix.wav").string();
	wanted.tracks.clear();
	CHECK_FALSE(bounce::run(wanted).ok);
}
