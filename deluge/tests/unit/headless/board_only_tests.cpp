// A test that is the board's says that it didn't run (board_only.h).
#include "CppUTest/TestHarness.h"
#include "board_only.h"

TEST_GROUP(BoardOnly){};

TEST(BoardOnly, ATestOfTheSoundCardSaysWhyItDidNotRun) {
	STRCMP_EQUAL("no sound card is named (HEADLESS_AUDIO): this test is the board's",
	             board_only::whySkipped(nullptr, nullptr, false).c_str());
	STRCMP_EQUAL("no sound card is named (HEADLESS_AUDIO): this test is the board's",
	             board_only::whySkipped(nullptr, "card.img", true).c_str());
	STRCMP_EQUAL("no card image is named (HEADLESS_CARD): this test is the board's",
	             board_only::whySkipped("hw:1", nullptr, true).c_str());
}

TEST(BoardOnly, ItRunsWithWhatItNeeds) {
	STRCMP_EQUAL("", board_only::whySkipped("hw:1", nullptr, false).c_str());
	STRCMP_EQUAL("", board_only::whySkipped("hw:1", "card.img", true).c_str());
	// As before: a sound card named with nothing still counts as named, and the test then fails to open it.
	STRCMP_EQUAL("", board_only::whySkipped("", nullptr, false).c_str());
}
