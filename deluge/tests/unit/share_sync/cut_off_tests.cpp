// Whether a song, kit or synth file was cut off (deluge/hosted/cut_off.h), from the text alone: every cut of a file is
// told, and nothing whole is taken for one, however odd its start and end.
#include "CppUTest/TestHarness.h"
#include "cut_off.h"
#include <algorithm>
#include <string>

namespace {
int reads = 0;

bool cut(std::string const& text) {
	return hosted::cutOff(text.size(), [&text](uint64_t offset, char* to, size_t size) {
		reads++;
		CHECK(offset + size <= text.size());
		std::copy_n(text.data() + offset, size, to);
		return true;
	});
}

std::string const kHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
/// As the firmware writes one, longer than the pieces read.
std::string file(std::string const& element) {
	std::string text = kHeader + "<" + element + "\n\tfirmwareVersion=\"c1.4.0\"\n\tearliestCompatibleFirmware=\"4.1.0\">\n";
	for (int i = 0; i < 80; i++) {
		text += "\t<soundParams volume=\"0x4CCCCCA8\">\n\t\t<lpf frequency=\"0x7FFFFFFF\" />\n\t</soundParams>\n";
	}
	return text + "</" + element + ">\n";
}
} // namespace

TEST_GROUP(CutOff) {
	void setup() override { reads = 0; }
};

TEST(CutOff, EveryCutOfAFileIsToldOnceItsOutermostElementHasBegun) {
	for (char const* element : {"song", "kit", "sound", "synth"}) {
		std::string const whole = file(element);
		CHECK_FALSE(cut(whole));
		CHECK_FALSE(cut(whole.substr(0, whole.size() - 1))); // only the last line end is missing
		size_t const begun = whole.find(element) + std::string(element).size();
		for (size_t size = begun; size < whole.size() - 1; size++) {
			CHECK_TEXT(cut(whole.substr(0, size)), (std::string(element) + " " + std::to_string(size)).c_str());
		}
	}
}

TEST(CutOff, WhatFollowsTheEndIsNoMatter) {
	std::string const whole = file("song");
	std::string const zeros(3000, '\0');
	for (std::string const& more : {std::string("\r\n\r\n"), std::string("  \t"), std::string(5000, ' '), zeros,
	                                std::string("<!-- edited by hand -->\n")}) {
		CHECK_FALSE(cut(whole + more));
	}
	CHECK_FALSE(cut(whole.substr(0, whole.size() - 2) + " >")); // XML allows it
	CHECK(cut(whole.substr(0, 4000) + zeros)); // room made for the whole file, and only half of it copied
}

// Old firmware wrote its version as an element of its own, before the song's.
TEST(CutOff, OldFirmwaresFilesAreWhole) {
	std::string const old = kHeader + "<firmwareVersion>1.2.0</firmwareVersion>\n<earliestCompatibleFirmware>1.2.0"
	                        "</earliestCompatibleFirmware>\n<song>\n<tracks>\n</tracks>\n</song>";
	CHECK_FALSE(cut(old));
	CHECK(cut(old.substr(0, old.size() - 3)));
	CHECK_FALSE(cut("\xEF\xBB\xBF" + old)); // saved by an editor that marks its text as UTF-8
	std::string windows;
	for (char const c : old) {
		windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
	}
	CHECK_FALSE(cut(windows));
}

// Nothing the firmware writes, but whole all the same: an element with nothing in it, closed where it begins; comments, with
// anything in them, before it and, however long, after it.
TEST(CutOff, WhatAPersonMayWriteIsWhole) {
	CHECK_FALSE(cut(kHeader + "<kit />\n"));
	CHECK_FALSE(cut(kHeader + "<kit/>\n"));
	CHECK_FALSE(cut(kHeader + "<sound\n\tfirmwareVersion=\"c1.4.0\"\n\tname=\"a > b\" />\n"));
	CHECK(cut(kHeader + "<sound name=\"a\">\n\t<osc1 type=\"sine\" />\n")); // the last thing in it closed, and not it
	std::string const whole = file("sound");
	std::string const inside = whole.substr(kHeader.size());
	CHECK_FALSE(cut("<!-- was in a <kit > once, or a <song> -->\n" + inside));
	CHECK(cut("<!-- was in a <kit > once -->\n" + inside.substr(0, inside.size() - 12)));
	CHECK_FALSE(cut("<!-- " + std::string(2000, 'x') + " <kit> -->\n" + inside));
	CHECK_FALSE(cut(whole + "<!-- " + std::string(3000, 'x') + " -->\n"));
}

TEST(CutOff, JsonEndsWithABrace) {
	std::string const whole = "{\"song\": {\n\t\"rootNote\": 0,\n\t\"clips\": [\n\t{\"y\": 1}]}}";
	CHECK_FALSE(cut(whole));
	CHECK_FALSE(cut(whole + "\n \n"));
	CHECK(cut(whole.substr(0, 30)));
	CHECK(cut(whole.substr(0, whole.size() - 2)));
}

// The firmware, or nobody, says what these are.
TEST(CutOff, WhatIsNoneOfTheseIsNotToldAsCut) {
	CHECK_FALSE(cut(""));
	CHECK_FALSE(cut("not a song"));
	CHECK_FALSE(cut(std::string(5000, '\0')));
	CHECK_FALSE(cut(kHeader + "<midiDevices>\n<device"));
	CHECK_FALSE(cut(kHeader + "<songbook>\n<page"));
	CHECK_FALSE(hosted::cutOff(100, [](uint64_t, char*, size_t) { return false; })); // it can't be read
}

// Two short reads, three with blanks at the end, however long the song.
TEST(CutOff, ALongSongTakesTwoShortReads) {
	std::string whole = file("song");
	whole.insert(whole.size() / 2, std::string(4 << 20, 'A'));
	CHECK_FALSE(cut(whole));
	CHECK(reads <= 3);
}
