// Whether a song or preset file was damaged in the middle (deluge/hosted/damaged_text.h), from the text alone: what is
// certain, and refused; what looks so, and is only told; and what gives no message. In the running engine:
// ../headless/damaged_in_the_middle_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "damaged_text.h"
#include <string>
#include <utility>
#include <vector>

namespace {
using hosted::Look;

Look lookAt(std::string const& text, size_t piece = 4096) {
	hosted::DamagedText look;
	for (size_t at = 0; at < text.size() && !look.over(); at += piece) {
		look.feed(std::string_view(text).substr(at, piece));
	}
	return look.look();
}
bool whole(std::string const& text) {
	return lookAt(text) == Look::whole;
}
bool suspect(std::string const& text) {
	return lookAt(text) == Look::suspect;
}
bool damaged(std::string const& text) {
	return lookAt(text) == Look::damaged;
}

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
TEST(DamagedText, AZeroIsCertainWhereverItIs) {
	std::string const text = song();
	size_t const begin = text.find("<song") + 6;
	size_t const end = text.find("</song>"); // without its < the file is one cut off (cut_off.h)
	for (size_t at = 0; at < text.size(); at++) {
		std::string changed = text;
		changed[at] = '\0';
		if (at >= begin && at < end) {
			CHECK_TEXT(damaged(changed), std::to_string(at).c_str());
		}
		else {
			CHECK_TEXT(!damaged(changed), std::to_string(at).c_str());
		}
	}
	for (std::string const root : {"kit", "sound", "synth", "midi"}) {
		CHECK_TEXT(damaged("<" + root + ">\n<a b=\"" + std::string(9, '\0') + "\" />\n</" + root + ">\n"), root.c_str());
	}
}

// Zeros that harm nothing: padding behind the end or before the start, however the end is written, and in comments.
TEST(DamagedText, NoGoodFileWithZerosIsRefused) {
	std::string const zeros(600, '\0');
	std::string const text = song();
	for (std::string const& good :
	     {zeros + text, text + zeros, with(text, "<instruments>", "<!-- " + zeros + " --><instruments>"),
	      with(text, "<instruments>", "<?note " + zeros + " ?><instruments>"), "<kit />" + zeros, "<midi/>\n" + zeros,
	      "<midi></midi>" + zeros + "junk </a>", with(text, "presetName=\"0\"", "presetName=\"a\"><b\"") + zeros,
	      with(text, "presetName=\"0\"", "presetName=\"a\"='b\"") + zeros,
	      with(text, "presetName=\"0\"", "presetName=\"<!--\"") + zeros, "{\"song\": {\"a\": [1, 2}]}" + zeros}) {
		CHECK_TEXT(!damaged(good), good.substr(0, 60).c_str());
	}
}

TEST(DamagedText, WhatLooksDamagedIsSuspectAndNoMore) {
	std::string const text = song();
	for (auto const& [what, by] : std::vector<std::pair<std::string, std::string>>{
	         {"</sound>", ""},
	         {"</sound>", "</sound></sound>"},
	         {"</sound>", "</kit>"},
	         {"</sound>", "</so pan=\"0\" />"},
	         {"</instruments>", ""},
	         {"<osc1", "<os <osc1"},
	         {"<osc1", "< osc1"},
	         {"loopMode=\"0\"", "loopMode=\"0\" 5\" y=\"0\""},
	         {"loopMode=\"0\"", "loopMode=0"},
	         {"loopMode=\"0\"", "loopMode"},
	         {"loopMode=\"0\"", "loopMode=\"<osc1 \""},
	         {"00C0000000306414", "00C0y=60 length="}}) {
		CHECK_TEXT(suspect(with(text, what, by)), by.c_str());
	}
	CHECK(suspect(text.substr(0, text.find("</song>"))));
	CHECK(suspect("<midi>\n<modKnobs>\n</modKnobs>\n"));
}

// Any of a song's closing tags, blanked out: what follows it is read as part of what it closed. Without the one of
// <instruments> no clip is loaded. However the text is laid out.
TEST(DamagedText, AClosingTagThatIsMissingIsTold) {
	std::string compact;
	for (char const c : song()) {
		compact += c == '\n' || c == '\t' ? ' ' : c;
	}
	for (std::string const& text : {song(), compact}) {
		int tags = 0;
		for (size_t at = text.find("</"); at != std::string::npos; at = text.find("</", at + 1)) {
			size_t const size = text.find('>', at) + 1 - at;
			std::string without = text;
			CHECK_TEXT(!whole(without.replace(at, size, size, ' ')), text.substr(at, size).c_str());
			tags++;
		}
		CHECK_EQUAL(21, tags);
	}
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
	CHECK(whole(kHeader + kOldVersions + "<synth>\n<osc1>\n</osc1>\n</synth>\n"));
	// A kit on the card that Deluges came with lacks one closing tag, that of a drum's knobs
	std::string const drum = "<sound>\n<modKnobs>\n<modKnob>\n</modKnob>\n</modKnobs>\n</sound>\n";
	std::string const kit = "<kit>\n<soundSources>\n" + drum + drum + "</soundSources>\n</kit>\n";
	CHECK(whole(with(kit, "</modKnobs>\n", "")));
	CHECK(suspect(with(with(kit, "</modKnobs>\n", ""), "</modKnobs>\n", "")));
}

// No message for what is well written, however odd, or for ordinary names.
TEST(DamagedText, WhatAPersonOrAnotherProgramMayWriteIsWhole) {
	std::string const text = song();
	CHECK(whole(with(text, "<unison num=\"1\" detune=\"8\" />", "<unison  num = '1'\r\n\tdetune=\"8\"/ >")));
	CHECK(whole(with(text, "<unison num=\"1\" detune", "<unison num=\"1\"detune")));
	CHECK(whole(with(text, "</sound>", "</sound  >")));
	CHECK(whole(with(text, "<song", "<!DOCTYPE song>\n<song")));
	CHECK(whole(with(text, "noteData=\"0x0000", "noteData=\"0x\n\t0000"))); // wrapped
	std::string const x(600, 'x');
	for (std::string const& more :
	     {"<!-- <sound -- name=\"a </song> -->" + std::string(), std::string("<!---->"), "<" + x + " " + x + "=\"" + x + "\" />",
	      "<lyrics by=\"\">la la<b>la</b> &amp; so on" + x + "</lyrics>", std::string("<meta rootNote=\"C=60\"/>"),
	      std::string("<meta><pan>0xG</pan></meta>"), std::string(5000, ' ') + std::string(5000, '\n')}) {
		CHECK_TEXT(whole(with(text, "<instruments>", more + "<instruments>")), more.c_str());
	}
	for (std::string const& name : {std::string("it's"), std::string("A > B = C & D"), std::string("12 / 4"), std::string("Ex") + x,
	                                std::string(700, '-'), std::string("\xC3\xA9t\xC3\xA9"), std::string("&quot;a&quot;")}) {
		CHECK_TEXT(whole(with(text, "presetName=\"0\"", "presetName=\"" + name + "\"")), name.c_str());
	}
	CHECK(whole("<kit />\n"));
	CHECK(whole("<midi presetName='A' channel='1'/>")); // and no line end
	CHECK(whole("<midi /><!-- </midi> -->"));
	CHECK(whole(text + "<!-- </song> -->"));
	CHECK(whole(text + "0\" />\n</sound>\n</song>\n")); // the end of a longer file that it was written over
}

// The firmware writes a name as it is, with the quotes in it, and reads it back cut short. It may be told, not refused.
TEST(DamagedText, NoNameIsRefused) {
	for (std::string const name :
	     {"a\"b", "\"a\" \"b\"", "7\"", "a\"='b", "a\" x=\"b", "a\" /> b", "a\"><b", "a\" </song> b", "</song>", "a\" <!-- b",
	      "A\" y=\"=", "A\" pan=\"0xG", "A\" y=\"0\"z", "0x12 g"}) {
		CHECK_TEXT(!damaged(with(song(), "presetName=\"0\"", "presetName=\"" + name + "\"")), name.c_str());
	}
}

TEST(DamagedText, Json) {
	std::string const text = "{\"song\": {\n\t\"preview\": \"" + std::string(2592, '0')
	                         + "\",\n\t\"name\": \"a \\\"b\\\" {[\",\n\t\"loopMode\": 0,\n\tnotePattern:\"" + std::string(128, '0')
	                         + "\",\n\t\"swing\" : -1.5e3, \"on\": true,\n"
	                           "\t\"clips\": [\n\t{\"y\": 1, \"noteData\": \"0x"
	                         + std::string(1200, '0') + "\"} {\"y\": 2,}, {\"row\": {}}, 3 ]}}\n";
	CHECK(whole(text));
	CHECK(whole(" \n" + text + "\n"));
	CHECK(whole(text + std::string(600, '\0')));
	for (size_t at = 1; at < text.size() - 3; at++) {
		std::string changed = text;
		changed[at] = '\0';
		CHECK_TEXT(damaged(changed), std::to_string(at).c_str());
	}
	CHECK(whole(with(text, "\"name\"", "\"version\": \"1\"\"name\""))); // no comma between two fields
	CHECK(whole(with(text, "\"name\"", "\"lyrics\": \"Ex" + std::string(600, 'x') + "\", \"name\"")));
	CHECK(suspect(with(text, "\"} {\"y\"", "\"]} {\"y\"")));
	CHECK(suspect(with(text, "\"swing\"", "\"swing")));
	CHECK(suspect(with(text, "0x00000000", "0x0000y000")));
	CHECK(suspect(with(text, " 3 ]", " 3 ")));
	CHECK(suspect(text.substr(0, text.size() - 2)));
}

// How the file is cut into pieces doesn't matter.
TEST(DamagedText, PiecesOfAnyLengthTellTheSame) {
	std::string const text = song();
	for (std::string const& t : {text, with(text, "</instruments>", "</x>"), with(text, "306414", "3064\x01\x01"),
	                             with(text, "</instruments>", std::string(3, '\0')), text + std::string(9, '\0')}) {
		for (size_t const piece : {size_t{1}, size_t{3}, size_t{512}, t.size()}) {
			CHECK(lookAt(t) == lookAt(t, piece));
		}
	}
}

TEST(DamagedText, WhatIsNoneOfTheseIsNotTold) {
	CHECK(whole(kHeader + "<midiDevices>\n<device name=\"a\" />\n</midiDevices>\n"));
	CHECK(whole(""));
	CHECK(whole("not a song"));
}
