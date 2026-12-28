// Whether a song, kit or synth file was damaged in the middle (deluge/hosted/damaged_text.h), from the text alone: what
// nobody can have meant is told, and nothing that a Deluge, another program or a person wrote is taken for it. In the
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
		        + "\"\n\t\t\tpolyphonic=\"poly\">\n\t\t\t<osc1\n\t\t\t\ttype=\"sine\" />\n\t\t\t<unison num=\"1\" detune=\"8\" />\n"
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

// But for what follows the song.
TEST(DamagedText, AZeroIsToldWhereverItIs) {
	std::string const text = song();
	size_t const end = text.find("</song>") + 6;
	for (size_t at = 1; at < text.size(); at++) {
		std::string damaged = text;
		damaged[at] = '\0';
		CHECK_TEXT(whole(damaged) == (at > end), std::to_string(at).c_str());
	}
}

TEST(DamagedText, ASectorOfOneCharacterIsToldWhereverItIs) {
	std::string const text = song();
	for (char const c : {'x', '\xFF', '-', '"', '<', '>'}) {
		for (size_t at = 0; at + kSector < text.size(); at += 7) {
			std::string damaged = text;
			damaged.replace(at, kSector, std::string(kSector, c));
			CHECK_TEXT(!whole(damaged), (std::to_string(at) + " " + std::to_string(c)).c_str());
		}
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
	CHECK(!whole(moved("sine\" />", "presetName=\"3")));
}

TEST(DamagedText, EachKindOfFaultByItself) {
	std::string const text = song();
	CHECK(faultOf(with(text, "<unison ", "<" + std::string(300, 'u') + std::string(300, 'n') + " ")) == Fault::name);
	// A sector lost so that what is left of the outermost element closes itself
	CHECK(faultOf(with(text, "xZoom=\"24\">", "xZoom=\"24\" />")) == Fault::closedByAnother);
	CHECK(faultOf(with(text, "<unison num=\"1\" ", "<unison num=1\" ")) == Fault::attribute);
	CHECK(faultOf(with(text, "<unison num=\"1\" ", "<unison num ")) == Fault::attribute);
	CHECK(faultOf(with(text, "<unison num=\"1\" ", "<unison <num=\"1\" ")) == Fault::attribute);
	CHECK(faultOf(with(with(text, "</sound>", ""), "</sound>", "")) == Fault::closedByAnother);
	CHECK(faultOf(with(text, "</sound>", "</sound></sound>")) == Fault::closedByAnother);
	CHECK(faultOf(with(text, "</instruments>", "</instrumentClip>")) == Fault::closedByAnother);
	std::string const notes = "00C0000000306414";
	CHECK(faultOf(with(text, notes, "00C0y=60 length=")) == Fault::hexValue);
	CHECK(faultOf(text.substr(0, text.find("</song>"))) == Fault::notClosed);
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

// A kit on the card that Deluges came with lacks a closing tag, and loads.
TEST(DamagedText, OneClosingTagMayBeMissing) {
	std::string const kit = kHeader + kOldVersions + "<kit>\n<soundSources>\n<sound>\n<name>LO</name>\n<modKnobs>\n<modKnob>\n"
	                        "</modKnob>\n</sound>\n<sound>\n<name>HI</name>\n</sound>\n</soundSources>\n</kit>\n";
	CHECK(whole(kit));
	CHECK(!whole(with(kit, "</modKnob>", "")));
}

TEST(DamagedText, WhatAPersonOrAnotherProgramMayWriteIsWhole) {
	std::string const text = song();
	CHECK(whole(with(text, "<unison num=\"1\" detune=\"8\" />", "<unison  num = '1'\r\n\tdetune=\"8\"/ >")));
	CHECK(whole(with(text, "<unison num=\"1\" detune", "<unison num=\"1\"detune")));
	CHECK(whole(with(text, "</sound>", "</sound  >")));
	CHECK(whole(with(text, "<instruments>", "<!-- <sound -- name=\"a </song> --> <instruments>")));
	CHECK(whole(with(text, "<instruments>", "<!-- " + std::string(2000, '-') + " --><instruments>")));
	CHECK(whole(with(text, "<instruments>", "<!----><instruments>")));
	CHECK(whole(with(text, "<instruments>", "<![CDATA[ a > b </c> ]]><instruments>")));
	CHECK(whole(with(text, "<song", "<!DOCTYPE song>\n<song")));
	CHECK(whole(with(text, "<instruments>", "<lyrics by=\"\">la la<b>la</b> &amp; so on</lyrics><instruments>")));
	CHECK(whole(with(text, "presetName=\"0\"", "presetName=\"&quot;a&quot; &lt;b> 'c' = d\"")));
	CHECK(whole(with(text, "presetName=\"0\"", "presetName=\"0x is no number\"")));
	CHECK(whole(with(text, "<instruments>", std::string(5000, ' ') + std::string(5000, '\n') + "<instruments>")));
	CHECK(whole(with(text, "noteData=\"0x0000", "noteData=\"0x\n\t0000"))); // wrapped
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
	for (std::string const& more : {std::string(3000, '\0'), std::string("0\" />\n</sound>\n</song>\n"), std::string(3000, 'x')}) {
		CHECK(whole(song() + more));
	}
}

// The firmware writes a USB MIDI device's name as the device gives it.
TEST(DamagedText, ADevicesNameMayHaveQuotesInIt) {
	for (char const* element : {"device", "inputMidiDevice", "midiCommandDevice"}) {
		std::string const device =
		    std::string("<") + element + " name=\"Keys 25\" \"mini\"\" vendorId=\"0x1234\" productId=\"0x0001\" /><instruments>";
		CHECK_TEXT(whole(with(song(), "<instruments>", device)), element);
	}
	std::string const open = "<device name=\"25\" keys\" port=\"1\"><mpeLowerZone numMemberChannels=\"5\" /></device><instruments>";
	CHECK(whole(with(song(), "<instruments>", open)));
	CHECK(!whole(with(song(), "<instruments>", "<sound name=\"25\" keys\" /><instruments>")));
}

TEST(DamagedText, Json) {
	std::string const text = "{\"song\": {\n\t\"preview\": \"" + std::string(2592, '0')
	                         + "\",\n\t\"name\": \"a \\\"b\\\" {[\",\n\tnotePattern:\"00\",\n\t\"swing\" : -1.5e3, \"on\": true,\n"
	                           "\t\"clips\": [\n\t{\"y\": 1, \"noteData\": \"0x"
	                         + std::string(1200, '0') + "\"} {\"y\": 2,}, {\"row\": {}}, 3 ]}}\n";
	LONGS_EQUAL(Fault::none, faultOf(text));
	CHECK(whole(" \n" + text + "\n"));
	for (size_t at = 0; at < text.size() - 1; at++) {
		std::string damaged = text;
		damaged[at] = '\0';
		CHECK_TEXT(!whole(damaged), std::to_string(at).c_str());
	}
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
	CHECK(whole(""));
	CHECK(whole("not a song"));
	CHECK(whole(kHeader + "<midi>\n<device name=\"a\" />\n</midi>\n"));
}
