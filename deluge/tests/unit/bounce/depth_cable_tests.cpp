// What a song with a note's source (velocity, an envelope) controlling the depth of a cable to the whole track sounds like
// in a bounce. Proof of a fault, not yet cured (Dex 702eqr0e; ../instruments/depth_cable_tests.cpp has the patching):
// AnLfoNothingIsPatchedFromIsNotHeard is red.
//
// BOUNCESAW.XML with its delay turned up, LFO 1 on the delay's rate, its oscillators starting at the same place for each note,
// and quieter, so that nothing clips. Even so, two bounces of one song aren't the same to the bit, so what is heard is what
// is well over the difference between two (kFloor).
#include "CppUTest/TestHarness.h"
#include "bounce_test_card.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
using Samples = std::vector<double>; // full scale 1, left and right in turn

std::string tempPath(char const* name) {
	return std::string(std::getenv("TMPDIR") != nullptr ? std::getenv("TMPDIR") : "/tmp") + "/depth-cables-"
	       + std::to_string(getpid()) + "-" + name;
}
std::string bytesOf(std::string const& path) {
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
void replaceAll(std::string& text, std::string const& from, std::string const& to) {
	int32_t found = 0;
	for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size(), found++) {
		text.replace(at, from.size(), to);
	}
	CHECK(found > 0);
}

// The bounce with the source given controlling the depth (none: no such cable), and LFO 3, which is patched to nothing,
// free or in time to dotted quarter notes.
Samples bounced(char const* depth, bool lfo3InTime, char const* amount = "0x3FFFFFE8") {
	std::string song = bytesOf(std::string(BOUNCE_TEST_SOURCE_DIR) + "/BOUNCESAW.XML");
	replaceAll(song, "delayFeedback=\"0x80000000\"", "delayFeedback=\"0xD0000000\"");
	replaceAll(song, "retrigPhase=\"-1\"", "retrigPhase=\"0\"");
	replaceAll(song, "\tvolume=\"0x4CCCCCA8\"", "\tvolume=\"0xE0000000\"");
	std::string cable = R"(<patchCables><patchCable source="lfo1" destination="delayRate" polarity="bipolar" amount="0x18000000")";
	cable += depth == nullptr ? " />"
	                          : std::string("><depthControlledBy><patchCable source=\"") + depth + "\" polarity=\"bipolar\" amount=\""
	                                + amount + "\" /></depthControlledBy></patchCable>";
	replaceAll(song, "<patchCables>", cable);
	if (lfo3InTime) {
		replaceAll(song, "<lfo3 type=\"triangle\" syncLevel=\"0\" syncType=\"0\" />",
		           "<lfo3 type=\"triangle\" syncLevel=\"3\" syncType=\"19\" />");
	}
	std::string const songFile = tempPath("song.XML");
	std::string const out = tempPath("out.wav");
	std::ofstream(songFile, std::ios::binary) << song;
	// A process for each, as the DeluQ's own bounces are: LFO 1 starts a second song in one process somewhere else.
	std::string const command = std::string("\"") + DELUQ_BOUNCE + "\" --card \"" + bounceTestCard() + "\" --song-file \"" + songFile
	                            + "\" --out \"" + out + "\" --tail 2 > /dev/null";
	int const status = std::system(command.c_str());
	std::remove(songFile.c_str());
	LONGS_EQUAL(0, status);
	std::string const wav = bytesOf(out);
	std::remove(out.c_str());
	size_t const data = wav.find("data");
	CHECK(data != std::string::npos);
	Samples samples;
	for (size_t at = data + 8; at + 3 <= wav.size(); at += 3) {
		uint32_t const bits = (uint32_t)(uint8_t)wav[at] << 8 | (uint32_t)(uint8_t)wav[at + 1] << 16 | (uint32_t)(uint8_t)wav[at + 2] << 24;
		samples.push_back((int32_t)bits / 2147483648.0);
	}
	return samples;
}

// Two bounces of one song differ by -67 to -68 dBFS RMS (a PC, 2027-01-01).
constexpr double kFloor = -62;

struct Level {
	double peak = -200;
	double rms = -200;
};
double dB(double x) {
	return x > 1e-10 ? 20 * std::log10(x) : -200;
}
Level levelOf(Samples const& a, Samples const* minus = nullptr) {
	double peak = 0, sum = 0;
	for (size_t i = 0; i < a.size(); i++) {
		double const x = a[i] - (minus != nullptr ? minus->at(i) : 0);
		peak = std::max(peak, std::abs(x));
		sum += x * x;
	}
	return {dB(peak), dB(std::sqrt(sum / std::max<size_t>(a.size(), 1)))};
}
Level difference(Samples const& a, Samples const& b) {
	LONGS_EQUAL(a.size(), b.size());
	return levelOf(a, &b);
}
void tell(char const* what, Level level) {
	std::printf("\n  %s: peak %.1f dBFS, RMS %.1f dBFS", what, level.peak, level.rms);
}
} // namespace

TEST_GROUP(DepthCableBounce){};

// The control: without a depth cable, and with one from LFO 3, which the track has, the song is the same each time; and LFO 3,
// patched to nothing, isn't heard.
TEST(DepthCableBounce, WithoutANotesDepthCableTheSongIsTheSameEachTime) {
	Samples const song = bounced(nullptr, false);
	tell("the song", levelOf(song));
	Level const again = difference(song, bounced(nullptr, false));
	tell("again", again);
	CHECK(again.rms < kFloor);
	CHECK(difference(song, bounced(nullptr, true)).rms < kFloor);
	CHECK(difference(bounced("lfo3", false), bounced("lfo3", false)).rms < kFloor);
}

// Red: with velocity controlling the depth, a setting of LFO 3 changes the song.
TEST(DepthCableBounce, AnLfoNothingIsPatchedFromIsNotHeard) {
	Level const heard = difference(bounced("velocity", false), bounced("velocity", true));
	tell("velocity, LFO 3 free against in time", heard);
	CHECK(heard.rms < kFloor);
}

// What each source does to the song, against the song without the depth cable, and that it does the same in another bounce.
TEST(DepthCableBounce, ASongWithADepthFromANoteBouncesTheSameTwice) {
	Samples const without = bounced(nullptr, false);
	for (char const* source : {"velocity", "note", "random", "aftertouch", "x", "y", "envelope1", "envelope2", "envelope3", "envelope4",
	                           "lfo2", "lfo4"}) {
		Samples const one = bounced(source, false);
		tell(source, difference(one, without));
		CHECK_TEXT(difference(one, bounced(source, false)).rms < kFloor, source);
	}
}
