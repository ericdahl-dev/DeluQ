// Whether a song or preset file was damaged in the middle (deluge/hosted/damaged_text.h), from the text alone. What comes
// first: nothing that the firmware writes, or reads soundly, is told as damaged. In the
// running engine: ../headless/damaged_in_the_middle_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "damaged_text.h"
#include <string>
#include <vector>

namespace {
using hosted::DamagedText;
using Fault = DamagedText::Fault;

Fault faultOf(std::string const& text, size_t piece = 4096) {
	DamagedText look;
	for (size_t at = 0; at < text.size() && !look.over(); at += piece) {
		look.feed(std::string_view(text).substr(at, piece));
	}
	return look.fault();
}
bool whole(std::string const& text) {
	return faultOf(text) == Fault::none;
}

constexpr size_t kSector = 512;
std::string const kHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
std::string const kOldVersions = "<firmwareVersion>1.2.0</firmwareVersion>\n<earliestCompatibleFirmware>1.2.0"
                                 "</earliestCompatibleFirmware>\n";

/// As the firmware writes one: attributes, elements that close themselves, and notes longer than two sectors.
std::string song() {
	std::string text = kHeader + "<song\n\tfirmwareVersion=\"c1.4.0\"\n\tpreview=\"" + std::string(2592, '0')
	                   + "\"\n\txZoom=\"24\">\n\t<instruments>\n";
	for (int i = 0; i < 6; i++) {
		text += "\t\t<sound\n\t\t\tpresetName=\"" + std::to_string(i)
		        + "\"\n\t\t\tpolyphonic=\"poly\">\n\t\t\t<osc1\n\t\t\t\ttype=\"sine\"\n\t\t\t\tloopMode=\"0\" />\n\t\t\t<unison num=\"1\" detune=\"8\" />\n"
		          "\t\t</sound>\n";
	}
	text += "\t</instruments>\n\t<sessionClips>\n";
	for (int i = 0; i < 6; i++) {
		text += "\t\t<instrumentClip\n\t\t\tisPlaying=\"1\"\n\t\t\tlength=\"384\">\n\t\t\t<noteRows>\n\t\t\t\t<noteRow\n"
		        "\t\t\t\t\ty=\"60\"\n\t\t\t\t\tnoteData=\"0x";
		for (int note = 0; note < 70; note++) {
			text += "000000C0000000306414";
		}
		text += "\" />\n\t\t\t</noteRows>\n\t\t</instrumentClip>\n";
	}
	return text + "\t</sessionClips>\n</song>\n";
}
std::string with(std::string text, std::string const& what, std::string const& by) {
	size_t const at = text.find(what);
	CHECK_TEXT(at != std::string::npos, what.c_str());
	return text.replace(at, what.size(), by);
}
} // namespace

TEST_GROUP(DamagedText){};

TEST(DamagedText, AWholeSongIsWhole) {
	CHECK(whole(song()));
}

// But for what follows the song, and what comes before it.
TEST(DamagedText, AZeroIsToldWhereverItIs) {
	std::string const text = song();
	size_t const begin = text.find("<song") + 6;
	size_t const end = text.find("</song>") + 6;
	for (size_t at = 0; at < text.size(); at++) {
		std::string damaged = text;
		damaged[at] = '\0';
		CHECK_TEXT(whole(damaged) == (at < begin || at > end), std::to_string(at).c_str());
	}
}

// Another part of the same song where a sector was: nothing in it is odd but how it joins.
TEST(DamagedText, ASectorThatDoesNotFitIsTold) {
	std::string const text = song();
	auto const moved = [&text](std::string const& from, std::string const& to) {
		std::string damaged = text;
		return damaged.replace(damaged.find(to), kSector, text.substr(text.find(from), kSector));
	};
	CHECK(!whole(moved("presetName=\"1", "noteData=\"0x")));
	CHECK(!whole(moved("<sessionClips>", "<sound")));
	CHECK(!whole(moved("</noteRows>", "polyphonic")));
}

TEST(DamagedText, EachKindOfFaultByItself) {
	std::string const text = song();
	CHECK(faultOf(with(text, "loopMode=\"0\"", "loopMode=\"0\" 5\" y=\"0\"")) == Fault::attribute);
	CHECK(faultOf(with(text, "noteData=\"0x", "volume=\"0x7F\" 0\" y=\"0x")) == Fault::attribute);
	CHECK(faultOf(with(text, "loopMode=\"0\"", "loopMode=\"<osc1 >\"")) == Fault::plainValue);
	CHECK(faultOf(with(text, "<unison num=\"1\"", "<unison num=\"1 = detune\"")) == Fault::plainValue);
	CHECK(faultOf(with(text, "00C0000000306414", "00C0y60 length__")) == Fault::hexValue);
	CHECK(faultOf(with(text, "</sound>", "</sound></sound>")) == Fault::outOfStep);
	CHECK(faultOf(with(text, "<song\n\tfirmwareVersion=\"c1.4.0\"", "<song />")) == Fault::outOfStep);
	CHECK(faultOf(text.substr(0, text.find("</song>"))) == Fault::notClosed);
}

// Any of a song's closing tags, blanked out: what follows it would be read as part of what it closed. Without the one of
// <instruments> no clip was loaded.
TEST(DamagedText, AClosingTagThatIsMissingIsTold) {
	std::string const text = song();
	int tags = 0;
	for (size_t at = text.find("</"); at != std::string::npos; at = text.find("</", at + 1)) {
		size_t const size = text.find('>', at) + 1 - at;
		std::string damaged = text;
		CHECK_TEXT(!whole(damaged.replace(at, size, size, ' ')), text.substr(at, size).c_str());
		tags++;
	}
	CHECK_EQUAL(21, tags);
}

// Songs, kits and synths of old firmware have elements where new ones have attributes, and their versions first.
TEST(DamagedText, OldFirmwaresFilesAreWhole) {
	std::string const old = kHeader + kOldVersions + "<song>\n<preview>" + std::string(600, 'A')
	                        + "</preview>\n<tracks>\n<track>\n<name>BASS & 'TOM' > 2</name>\n<noteData>0x"
	                        + std::string(1200, '0') + "</noteData>\n</track>\n</tracks>\n</song>";
	CHECK(whole(old));
	CHECK(whole("\xEF\xBB\xBF" + old));
	std::string windows;
	for (char const c : old) {
		windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
	}
	CHECK(whole(windows));
	CHECK(faultOf(with(old, "0x0000", "0x00y0")) == Fault::hexValue);
	CHECK(whole(kHeader + kOldVersions + "<synth>\n<osc1>\n</osc1>\n</synth>\n"));
}

namespace {
/// As a kit of the oldest firmware: two drums of 16 knobs each, the first perhaps without the closing tag of its knobs.
std::string oldKit(std::string const& version, bool lacksOne, int knobs = 16) {
	std::string text = kHeader + version + "<kit>\n<soundSources>\n";
	for (bool const first : {true, false}) {
		text += "<sound>\n<name>DRUM</name>\n<modKnobs>\n";
		for (int i = 0; i < knobs; i++) {
			text += "<modKnob>\n<controlsParam>pan</controlsParam>\n</modKnob>\n";
		}
		text += first && lacksOne ? "</sound>\n" : "</modKnobs>\n</sound>\n";
	}
	return text + "</soundSources>\n</kit>\n";
}
} // namespace

// A kit on the card that Deluges came with lacks one closing tag, </modKnobs>, and loads. That very fault passes, once.
TEST(DamagedText, TheFactorysKitThatLacksAClosingTagIsWhole) {
	CHECK(whole(oldKit("", false)));
	CHECK(whole(oldKit("", true)));
	CHECK(!whole(oldKit(kOldVersions, true)));
	CHECK(!whole(oldKit("", true, 15)));
	CHECK(!whole(with(oldKit("", true), "</modKnobs>\n", "")));
	CHECK(!whole(with(oldKit("", false), "</sound>\n", "")));
	CHECK(!whole(with(oldKit("", false), "</modKnob>\n", "")));
}

TEST(DamagedText, WhatAPersonOrAnotherProgramMayWriteIsWhole) {
	std::string const text = song();
	CHECK(whole(with(text, "<unison num=\"1\" detune=\"8\" />", "<unison  num = '1'\r\n\tdetune=\"8\"/ >")));
	CHECK(whole(with(text, "<unison num=\"1\" detune", "<unison num=\"1\"detune")));
	CHECK(whole(with(text, "</sound>", "</sound  >")));
	CHECK(whole(with(text, "</sound>", "</sonud>"))); // the reader doesn't look at the name
	CHECK(whole(with(text, "<song", "<!DOCTYPE song>\n<song")));
	CHECK(whole(with(text, "<song", "<?note a > b ?><?short><song")));
	CHECK(whole(std::string(600, '\0') + text));
	CHECK(whole(with(text, "presetName=\"0\"", "presetName=\"&quot;a&quot; &lt;b> 'c' = d\"")));
	CHECK(whole(with(text, "noteData=\"0x0000", "noteData=\"0x\n\t0000"))); // wrapped
	std::string const x(600, 'x');
	for (std::string const& more :
	     {"<!-- <sound -- name=\"a </song> -->" + std::string(), "<!-- " + std::string(2000, '-') + " -->", std::string("<!---->"),
	      "<!-- " + std::string(600, '\0') + " -->", std::string("<![CDATA[ a > b </c> ]]>"), "<" + x + " " + x + "=\"" + x + "\" />",
	      "<lyrics by=\"\">la la<b>la</b> &amp; so on" + x + "</lyrics>", "<lyrics a=\"Ex" + x + "\" b=\"0x" + x + "\" />",
	      std::string("<lyrics>a < b</lyrics>"), std::string("<lyrics by=me hidden />\n"), std::string("<lyrics></b>"),
	      std::string("<lyrics type=\"a = <b>\" y=\"12\" z\" x=\"\" />\n"),
	      std::string(5000, ' ') + std::string(5000, '\n')}) {
		CHECK_TEXT(whole(with(text, "<instruments>", more + "<instruments>")), more.c_str());
	}
	CHECK(whole(kHeader + "<kit />\n"));
	CHECK(whole("<sound name=\"a > b\"/>"));
	std::string deep = "<song>";
	for (int i = 0; i < 100; i++) {
		deep += "<a>";
	}
	for (int i = 0; i < 100; i++) {
		deep += "</a>";
	}
	CHECK(whole(deep + "</song>"));
}

// A longer file's end after it, say, where a program wrote over the file and didn't cut it.
TEST(DamagedText, WhatFollowsTheEndIsNoMatter) {
	for (std::string const& more : {std::string(3000, '\0'), std::string("0\" />\n</sound>\n</sound>\n"), std::string(3000, 'x')}) {
		CHECK(whole(song() + more));
		CHECK(whole("<song />" + more));
		CHECK(whole("<midi></midi>\n" + more));
		CHECK(whole("<midi/>" + more));
	}
	CHECK(faultOf(kHeader + "<midi>\n<modKnobs>\n</modKnobs>\n") == Fault::notClosed);
}

// The firmware writes a name as it is, with the quotes in it, and reads it back cut short: names from a file of another
// program, a DX7 voice's, a MIDI device's, the labels of a MIDI device's controllers. Whatever is in it, the song it was
// saved in passes, damaged or not further on where the end of its tag isn't sure.
TEST(DamagedText, ANameWithAnythingInItIsWhole) {
	for (std::string const& name :
	     {std::string("a\"b"), std::string("\"a\" \"b\""), std::string("12\" Delay"), std::string("7\""), std::string("\""),
	      std::string("a\"='b"), std::string("a\" x=\"b"), std::string("a\" / b"), std::string("a\" /> b"), std::string("a\" > b"),
	      std::string("a\"><b"), std::string("a\"<b"), std::string("a\" </song> b"), std::string("a\" <!-- b"), std::string("<b>\"c"),
	      std::string("0x12\"34 5"), "Ex" + std::string(600, 'g'), std::string(600, '-'), std::string(300, '\xC3') + std::string(300, '\xA9'),
	      std::string("a\" = = b"), std::string("a\" x="), std::string("a\" x='")}) {
		CHECK_TEXT(whole(with(song(), "presetName=\"0\"", "presetName=\"" + name + "\"")), name.c_str());
		std::string const preset = "<sound name=\"" + name + "\" polyphonic=\"poly\">\n<osc1 loopMode=\"0\" />\n</sound>\n";
		CHECK_TEXT(whole(preset), name.c_str());
		std::string const labels = "<ccLabels\n\t1=\"\"\n\t2=\"" + name + "\"\n\t3=\"\" />\n";
		CHECK_TEXT(whole(with(song(), "<instruments>", labels + "<instruments>")), name.c_str());
		std::string const track = "<audioTrack name=\"" + name + "\">\n<a b=\"c\" />\n<a b='c'>\n</a>\n</audioTrack>\n";
		CHECK_TEXT(whole(with(song(), "<instruments>", track + "<instruments>")), name.c_str());
		std::string const device = "<device name=\"" + name + "\" vendorId=\"0x1234\" productId=\"0x0001\" />\n";
		CHECK_TEXT(whole(with(song(), "<instruments>", device + "<instruments>")), name.c_str());
	}
	// With an ordinary one, damage after it is still told
	std::string const text = with(song(), "presetName=\"0\"", "presetName=\"12\" Delay\"");
	CHECK(!whole(with(text, "</instruments>", "")));
	CHECK(!whole(with(text, "00C0000000306414", std::string(16, '\0'))));
}

TEST(DamagedText, Json) {
	std::string const text = "{\"song\": {\n\t\"preview\": \"" + std::string(2592, '0')
	                         + "\",\n\t\"name\": \"a \\\"b\\\" {[\",\n\t\"loopMode\": 0,\n\tnotePattern:\"" + std::string(128, '0')
	                         + "\",\n\t\"swing\" : -1.5e3, \"on\": true,\n"
	                           "\t\"clips\": [\n\t{\"y\": 1, \"noteData\": \"0x"
	                         + std::string(1200, '0') + "\"} {\"y\": 2,}, {\"row\": {}}, 3 ]}}\n";
	LONGS_EQUAL(Fault::none, faultOf(text));
	CHECK(whole(" \n" + text + "\n"));
	CHECK(whole(text + std::string(600, '\0')));
	for (size_t at = 1; at < text.size() - 1; at++) {
		std::string damaged = text;
		damaged[at] = '\0';
		CHECK_TEXT(!whole(damaged), std::to_string(at).c_str());
	}
	CHECK(whole(with(text, "\"name\"", "\"version\": \"1\"\"name\""))); // no comma between two fields
	CHECK(whole(with(text, "\"name\"", "\"lyrics\": \"Ex" + std::string(600, 'x') + "\", \"name\"")));
	CHECK(faultOf(with(text, "\"} {\"y\"", "\"]} {\"y\"")) == Fault::bracket);
	CHECK(faultOf(with(text, "\"swing\"", "\"swing")) == Fault::bracket);
	CHECK(faultOf(with(text, "0x00000000", "0x0000y000")) == Fault::hexValue);
	CHECK(faultOf(with(text, " 3 ]", " 3 ")) == Fault::bracket);
	CHECK(faultOf(text.substr(0, text.size() - 2)) == Fault::notClosed);
}

// How the file is cut into pieces doesn't matter.
TEST(DamagedText, PiecesOfAnyLengthTellTheSame) {
	std::string const text = song();
	std::vector<std::string> texts = {text, with(text, "</instruments>", "</x>"), with(text, "00C0000000306414", "00C0y=60 length=")};
	texts.push_back(text.substr(0, 9000) + std::string(kSector, 'x') + text.substr(9000 + kSector));
	for (std::string const& t : texts) {
		for (size_t const piece : {size_t{1}, size_t{3}, size_t{512}, t.size()}) {
			CHECK(faultOf(t) == faultOf(t, piece));
		}
	}
}

TEST(DamagedText, WhatIsNoneOfTheseIsNotTold) {
	CHECK(whole(kHeader + "<midiDevices>\n<device"));
	CHECK(whole(""));
	CHECK(whole("not a song"));
	CHECK(whole(kHeader + "<midi>\n<device name=\"a\" />\n</midi>\n"));
}
