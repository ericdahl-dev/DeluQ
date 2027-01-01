// Names with quotes in them, as the firmware's writers put them in a song or preset (engine patch 0147). The firmware's
// readers, an unchanged Deluge's among them, take a value between single or double quotes and know no escape. So a value
// with a double quote goes between single quotes; one that can't be written at all, with both kinds in XML or with a
// double quote in JSON, has its double quotes written as single ones; and every other value is written as it ever was.
// What a song's and a preset's loading makes of such names is in damaged_in_the_middle_tests.cpp.
#include "sampled_song.h"
#include "storage/storage_manager.h"
#include <string>

namespace {
std::string xmlOf(char const* value) {
	XMLSerializer xml;
	xml.setMemoryBased();
	xml.writeAttribute("name", value, false);
	xml.writeAttribute("next", 73, false);
	CHECK(xml.closeWriter() == FR_OK);
	return std::string(xml.getBufferPtr(), xml.bytesWritten());
}
std::string jsonOf(char const* value) {
	JsonSerializer json;
	json.setMemoryBased();
	json.writeAttribute("name", value, false);
	json.writeTag("label", value);
	json.writeTag("number", 42);
	CHECK(json.closeWriter() == FR_OK);
	return std::string(json.getBufferPtr(), json.bytesWritten());
}
} // namespace

TEST_GROUP(SavedNames) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	void setup() override {
		if (card) {
			sampled_song::mountTheCard();
		}
	}
};

TEST(SavedNames, ADoubleQuoteGoesBetweenSingleQuotesInXml) {
	if (!card) {
		return;
	}
	STRCMP_EQUAL(" name='12\" Tom' next=\"73\"", xmlOf("12\" Tom").c_str());
	STRCMP_EQUAL(" name='\"' next=\"73\"", xmlOf("\"").c_str());
}

TEST(SavedNames, BothKindsOfQuoteAreWrittenAsSingleOnesInXml) {
	if (!card) {
		return;
	}
	STRCMP_EQUAL(" name=\"Tom's 12' kick\" next=\"73\"", xmlOf("Tom's 12\" kick").c_str());
}

TEST(SavedNames, ADoubleQuoteIsWrittenAsASingleOneInJson) {
	if (!card) {
		return;
	}
	STRCMP_EQUAL(" \"name\": \"Tom's 12' kick\",\n\"label\": \"Tom's 12' kick\",\n\"number\": 42",
	             jsonOf("Tom's 12\" kick").c_str());
}

// A file without such names is the same to the byte as before: single quotes, entities, backslashes and UTF-8 as they are.
TEST(SavedNames, AnyOtherValueIsWrittenAsItWas) {
	if (!card) {
		return;
	}
	char const* const plain = "Tom's Caf\xC3\xA9 &amp; <a> \\n \\u0022 100%";
	STRCMP_EQUAL((std::string(" name=\"") + plain + "\" next=\"73\"").c_str(), xmlOf(plain).c_str());
	STRCMP_EQUAL((std::string(" \"name\": \"") + plain + "\",\n\"label\": \"" + plain + "\",\n\"number\": 42").c_str(),
	             jsonOf(plain).c_str());
	XMLSerializer xml;
	xml.setMemoryBased();
	xml.writeTag("label", "say \"hi\"");
	CHECK(xml.closeWriter() == FR_OK);
	STRCMP_EQUAL("<label>say \"hi\"</label>\n", std::string(xml.getBufferPtr(), xml.bytesWritten()).c_str());
}
