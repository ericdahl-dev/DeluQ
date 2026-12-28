// The share sync's popups (share_sync_popup.h): the exact strings of the design, and every one fits the OLED.
#include "CppUTest/TestHarness.h"
#include "share_sync_popup.h"
#include <string>

using share_sync::Result;
using share_sync::popupText;

namespace {
Result done(unsigned copied) {
	return {.done = true, .copied = copied, .toCopy = copied};
}
} // namespace

TEST_GROUP(SharePopup){};

TEST(SharePopup, SaysWhatTheSyncDidOneThingOnly) {
	STRCMP_EQUAL("Share: nothing new", popupText(done(0)).c_str());
	STRCMP_EQUAL("Share: 1 copied", popupText(done(1)).c_str());
	STRCMP_EQUAL("Share: 12 copied", popupText(done(12)).c_str());
	Result r = done(9);
	r.skippedInUse = 3;
	STRCMP_EQUAL("Share: 9 copied,\n3 skipped: in use", popupText(r).c_str());
	r.skippedInUse = 0;
	r.skippedBadName = 3;
	STRCMP_EQUAL("Share: 9 copied,\n3 skipped: bad name", popupText(r).c_str());
	r.skippedInUse = 1;
	STRCMP_EQUAL("Share: 9 copied,\n4 skipped: see log", popupText(r).c_str());
	r = done(9);
	r.skippedInUse = 99;
	STRCMP_EQUAL("Share: 9 copied,\n99 skipped: in use", popupText(r).c_str());
	r.skippedInUse = 0;
	r.skippedBadName = 10;
	STRCMP_EQUAL("Share: 9 copied,\n10 skipped: see log", popupText(r).c_str());
	r = done(9);
	r.skippedCutOff = 10;
	STRCMP_EQUAL("Share: 9 copied,\n10 skipped: cut off", popupText(r).c_str());
	r = done(9);
	r.skippedDamaged = 10;
	STRCMP_EQUAL("Share: 9 copied,\n10 skipped: damaged", popupText(r).c_str());
	r = done(4);
	r.baks = 2;
	STRCMP_EQUAL("Share: 4 copied,\n2 old kept as .bak", popupText(r).c_str());
	r.skippedBusy = 1; // skipped outranks .bak; still being copied has no words of its own
	STRCMP_EQUAL("Share: 4 copied,\n1 skipped: see log", popupText(r).c_str());
	r = done(9);
	r.toCopy = 12;
	r.cardFull = 3;
	r.skippedInUse = 1;
	STRCMP_EQUAL("Share: card full,\n9 of 12 copied", popupText(r).c_str());
	r.failed = true;
	STRCMP_EQUAL("Share: sync failed,\nsee log", popupText(r).c_str());
	STRCMP_EQUAL("No share folder", popupText({.done = true, .noShare = true}).c_str());
}

// Setup tapped alone: both of Setup's combos, the WAV take's (docs/ux/master-record.md) and the share sync's.
TEST(SharePopup, SetupsHintNamesBothCombos) {
	STRCMP_EQUAL("Setup+Rec: WAV take\nSetup+Browse: sync", share_sync::kComboHint);
}

// The OLED's popup: at most 19 characters a line, 38 in all, whatever the counts.
TEST(SharePopup, EveryPopupFitsTheOled) {
	auto fits = [](std::string const& text) {
		size_t const newline = text.find('\n');
		std::string const first = text.substr(0, newline);
		std::string const second = newline == std::string::npos ? "" : text.substr(newline + 1);
		return first.size() <= 19 && second.size() <= 19 && first.size() + second.size() <= 38
		       && second.find('\n') == std::string::npos;
	};
	for (unsigned n : {0u, 1u, 9u, 10u, 99u, 100u, 999u, 1000u, 9999u, 10000u, 123456u}) {
		for (int variant = 0; variant < 9; variant++) {
			Result r = done(n);
			r.toCopy = n * 2 + 1;
			switch (variant) {
			case 1: r.skippedInUse = n + 1; break;
			case 2: r.skippedBadName = n + 1; break;
			case 3: r.skippedBusy = n + 1; r.skippedInUse = 1; break;
			case 4: r.baks = n + 1; break;
			case 5: r.cardFull = n + 1; break;
			case 6: r.failed = true; break;
			case 7: r.skippedCutOff = n + 1; break;
			case 8: r.skippedDamaged = n + 1; break;
			default: break;
			}
			std::string const text = popupText(r);
			CHECK_TEXT(fits(text), text.c_str());
		}
	}
	for (char const* text : {share_sync::kStopToSync, share_sync::kNotExported, share_sync::kSyncing,
	                         share_sync::kComboHint}) {
		CHECK_TEXT(fits(text), text);
	}
}

// At start-up only news is shown: nothing new, or no share folder, goes to the log only.
TEST(SharePopup, AtStartOnlyNewsIsShown) {
	CHECK_FALSE(share_sync::popupAtStart(done(0)));
	CHECK_FALSE(share_sync::popupAtStart({.done = true, .noShare = true}));
	CHECK(share_sync::popupAtStart(done(1)));
	Result r = done(0);
	r.skippedBadName = 1;
	CHECK(share_sync::popupAtStart(r));
	r = done(0);
	r.failed = true;
	CHECK(share_sync::popupAtStart(r));
}
