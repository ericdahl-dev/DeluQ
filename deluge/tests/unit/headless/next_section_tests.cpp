// The next section in the grid layout (engine patch 0004, an upstream off-by-one): Session::armNextSection() looks for
// the next section after the one that has played its repeats. Upstream's loop ran to c <= kMaxNumSections, so from the
// last section it read sections[kMaxNumSections], one past the array (the memory after it in Song), and could arm a
// section that does not exist. From the last section there is no next one: every clip is armed to stop. Needs the
// card's song, whose session clips are in sections 0 and 1.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_song.h"
#include "model/clip/clip.h"
#include "playback/mode/session.h"
#include <cstdlib>

TEST_GROUP(NextSection){};

namespace {
// The card's song in the grid layout, a clip of it in the last section, and every other section launch-exclusive, so
// no section after 0 is a next one to arm.
void loadTheCardsSongInTheGridLayoutWithAClipInTheLastSection() {
	bootOnce();
	loadHeadlessSong();
	currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeGrid;
	currentSong->sessionClips.getClipAtIndex(1)->section = kMaxNumSections - 1;
	for (int32_t s = 1; s < kMaxNumSections; s++) {
		currentSong->sections[s].num_repetitions = LAUNCH_EXCLUSIVE;
	}
}
} // namespace

TEST(NextSection, AfterTheLastSectionInTheGridLayoutNoSectionIsArmed) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTheCardsSongInTheGridLayoutWithAClipInTheLastSection();
	currentSong->sections[kMaxNumSections - 1].num_repetitions = 0;
	session.armNextSection(kMaxNumSections - 1);
	CHECK_EQUAL(SECTION_OUT_OF_RANGE, session.lastSectionArmed);
}

TEST(NextSection, AfterASectionWhoseLaterSectionsAreAllLaunchExclusiveNoSectionIsArmed) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTheCardsSongInTheGridLayoutWithAClipInTheLastSection();
	currentSong->sections[0].num_repetitions = 0;
	session.armNextSection(0);
	CHECK_EQUAL(SECTION_OUT_OF_RANGE, session.lastSectionArmed);
}
