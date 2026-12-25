// More sections (engine patch 0003, docs/push2-ux-spec.md section 2.5, decision D11): a song has 64 sections, not the
// Deluge's 24. What lies past section 23 is saved in deluqSection fields a real Deluge skips, and the standard fields
// keep values a Deluge accepts, so a DeluQ song still loads on a Deluge (ADR 0006, "File format"). Needs the card's
// song, whose session clips are in sections 0 and 1.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_song.h"
#include "gui/views/session_view.h"
#include "model/clip/clip.h"
#include "model/time_signature.h"
#include "storage/storage_manager.h"
#include <cstdlib>
#include <string>

TEST_GROUP(MoreSections){};

namespace {
bool cardIn() {
	return std::getenv("HEADLESS_CARD") != nullptr;
}

// Saves the current song to path on the card, as the save-song UI writes it.
void saveSongTo(char const* path) {
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n",
	                                            "\n</song>\n")
	      == Error::NONE);
}

// Loads the song at path on the card, as a song chosen in the load-song UI is.
void loadSongFrom(char const* path) {
	currentSong->setSongFullPath(path);
	CHECK(openUI(&loadSongUI));
	loadSongUI.performLoad();
}

Clip* sessionClip(int32_t index) {
	return currentSong->sessionClips.getClipAtIndex(index);
}

std::string readCardFile(char const* path) {
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, path, FA_READ));
	std::string text(f_size(&file), '\0');
	UINT read = 0;
	CHECK_EQUAL(FR_OK, f_read(&file, text.data(), text.size(), &read));
	f_close(&file);
	CHECK_EQUAL(text.size(), read);
	return text;
}

void writeCardFile(char const* path, std::string const& text) {
	FIL file{};
	CHECK_EQUAL(FR_OK, f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS));
	UINT written = 0;
	CHECK_EQUAL(FR_OK, f_write(&file, text.data(), text.size(), &written));
	f_close(&file);
	CHECK_EQUAL(text.size(), written);
}

// The file as a real Deluge reads it: every deluq name becomes zqulx, a name no loader knows, so the loader takes
// upstream's own path for an unknown name, as a Deluge does with deluqSection.
std::string asADelugeReadsIt(std::string text) {
	for (size_t at = text.find("deluq"); at != std::string::npos; at = text.find("deluq", at + 5)) {
		text.replace(at, 5, "zqulx");
	}
	return text;
}
} // namespace

TEST(MoreSections, AClipInSection40IsStillInSection40AfterASaveAndALoad) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	sessionClip(0)->section = 40;
	saveSongTo("SONGS/SECTIONS.XML");
	loadSongFrom("SONGS/SECTIONS.XML");
	CHECK_EQUAL(40, sessionClip(0)->section);
}

// A real Deluge has 24 sections and skips deluqSection, so it opens the clip in its last section, 23.
TEST(MoreSections, AClipInSection40IsInSection23AsADelugeReadsIt) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	sessionClip(0)->section = 40;
	saveSongTo("SONGS/SECTIONS.XML");
	writeCardFile("SONGS/DELUGE.XML", asADelugeReadsIt(readCardFile("SONGS/SECTIONS.XML")));
	loadSongFrom("SONGS/DELUGE.XML");
	CHECK_EQUAL(23, sessionClip(0)->section);
}

// The loader applies deluqSection whichever order the clip's attributes come in (docs/push2-ux-spec.md section 2.6).
TEST(MoreSections, DeluqSectionWinsWhenItComesBeforeTheStandardSection) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	sessionClip(0)->section = 40;
	saveSongTo("SONGS/SECTIONS.XML");
	std::string text = readCardFile("SONGS/SECTIONS.XML");
	std::string const deluqSection = "deluqSection=\"40\"";
	size_t const deluq = text.find(deluqSection);
	CHECK(deluq != std::string::npos);
	text.erase(deluq, deluqSection.size());
	size_t const at = text.find("\tsection=\"23\"");
	CHECK(at != std::string::npos);
	text.insert(at + 1, "deluqSection=\"40\" ");
	writeCardFile("SONGS/REORDER.XML", text);
	loadSongFrom("SONGS/REORDER.XML");
	CHECK_EQUAL(40, sessionClip(0)->section);
}

// A song that uses nothing past section 23 saves only what a real Deluge saves: no deluq field and no section past 23
// (ADR 0006, "File format": with the feature unused, the save is what the engine saved before the patch).
TEST(MoreSections, ASongWithNothingPastSection23SavesNoDeluqFieldAndNoSectionPast23) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	saveSongTo("SONGS/SECTIONS.XML");
	std::string const text = readCardFile("SONGS/SECTIONS.XML");
	CHECK(text.find("<section id=\"23\"") != std::string::npos);
	CHECK(text.find("deluq") == std::string::npos);
	CHECK(text.find("id=\"24\"") == std::string::npos);
}

// A section past 23 keeps its repeat count through a save and a load, in a field a real Deluge skips.
TEST(MoreSections, ASectionPast23KeepsItsRepeatsThroughASaveAndALoadAndADelugeSeesNone) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	sessionClip(0)->section = 40;
	currentSong->sections[40].num_repetitions = 3;
	saveSongTo("SONGS/SECTIONS.XML");
	writeCardFile("SONGS/DELUGE.XML", asADelugeReadsIt(readCardFile("SONGS/SECTIONS.XML")));
	loadSongFrom("SONGS/SECTIONS.XML");
	CHECK_EQUAL(3, currentSong->sections[40].num_repetitions);
	loadSongFrom("SONGS/DELUGE.XML");
	CHECK_EQUAL(0, currentSong->sections[40].num_repetitions);
}

// A section past 23 whose only setting is its time signature keeps it through a save and a load.
TEST(MoreSections, ASectionPast23KeepsItsTimeSignatureThroughASaveAndALoad) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	auto const sevenEight = TimeSignature::parse("7/8:2+2+3");
	CHECK(sevenEight.has_value());
	currentSong->sections[40].timeSignature = sevenEight;
	saveSongTo("SONGS/SECTIONS.XML");
	loadSongFrom("SONGS/SECTIONS.XML");
	CHECK(currentSong->sections[40].timeSignature == sevenEight);
}

// The Deluge's palette has a color for each of its 24 sections; sections 24 to 63 take them again in turn.
TEST(MoreSections, SectionsPast23TakeThePalettesColorsAgainInTurn) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	for (int32_t s = kDelugeNumSections; s < kMaxNumSections; s++) {
		CHECK(currentSong->sections[s].getColour() == currentSong->sections[s % kDelugeNumSections].getColour());
	}
}

// A session macro that launches section 40 keeps it through a save and a load. A real Deluge reads a macro for its last
// section, 23, never one past its 24 sections, and skipping the DeluQ field costs it nothing it reads after.
TEST(MoreSections, AMacroForSection40KeepsItAndADelugeReadsOneForSection23) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	currentSong->sessionMacros[0].kind = SECTION;
	currentSong->sessionMacros[0].section = 40;
	currentSong->sessionMacros[1].kind = SECTION;
	currentSong->sessionMacros[1].section = 5;
	currentSong->disabledPresetScales.set(2);
	saveSongTo("SONGS/SECTIONS.XML");
	writeCardFile("SONGS/DELUGE.XML", asADelugeReadsIt(readCardFile("SONGS/SECTIONS.XML")));
	loadSongFrom("SONGS/SECTIONS.XML");
	CHECK_EQUAL(SECTION, currentSong->sessionMacros[0].kind);
	CHECK_EQUAL(40, currentSong->sessionMacros[0].section);
	loadSongFrom("SONGS/DELUGE.XML");
	CHECK_EQUAL(SECTION, currentSong->sessionMacros[0].kind);
	CHECK_EQUAL(23, currentSong->sessionMacros[0].section);
	// What the loader reads after the macro still arrives: the next macro, and a later song field
	CHECK_EQUAL(SECTION, currentSong->sessionMacros[1].kind);
	CHECK_EQUAL(5, currentSong->sessionMacros[1].section);
	CHECK(currentSong->disabledPresetScales.test(2));
}

// A deluqSection that isn't a section past 23 (not a number, negative, below 24 or past 63) is ignored, and the clip
// keeps the standard section field's value.
TEST(MoreSections, ADeluqSectionThatIsNotASectionPast23LeavesTheClipInItsStandardSection) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	sessionClip(0)->section = 40;
	saveSongTo("SONGS/SECTIONS.XML");
	std::string const saved = readCardFile("SONGS/SECTIONS.XML");
	std::string const good = "deluqSection=\"40\"";
	size_t const at = saved.find(good);
	CHECK(at != std::string::npos);
	for (char const* bad : {"x", "-1", "10", "64", "300"}) {
		std::string text = saved;
		text.replace(at, good.size(), std::string("deluqSection=\"") + bad + "\"");
		writeCardFile("SONGS/BAD.XML", text);
		loadSongFrom("SONGS/BAD.XML");
		CHECK_EQUAL_TEXT(23, sessionClip(0)->section, bad);
	}
}

// A deluqSection element is only for a section past 23: one with an id below 24 leaves that standard section alone.
TEST(MoreSections, ADeluqSectionElementForASectionBelow24LeavesThatSectionAlone) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	currentSong->sections[40].num_repetitions = 3;
	saveSongTo("SONGS/SECTIONS.XML");
	std::string text = readCardFile("SONGS/SECTIONS.XML");
	std::string const id40 = "<deluqSection id=\"40\"";
	size_t const at = text.find(id40);
	CHECK(at != std::string::npos);
	text.replace(at, id40.size(), "<deluqSection id=\"5\"");
	writeCardFile("SONGS/BAD.XML", text);
	loadSongFrom("SONGS/BAD.XML");
	CHECK_EQUAL(0, currentSong->sections[5].num_repetitions);
}

// The Session grid scrolled to section 40 is still there after a save and a load. A real Deluge, with 24 sections,
// reads its own furthest scroll, 16 (24 sections less the grid's 8 rows).
TEST(MoreSections, AGridScrolledPastADelugesRowsKeepsItsScrollAndADelugeReadsItsFurthest) {
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	currentSong->songGridScrollY = 40;
	saveSongTo("SONGS/SECTIONS.XML");
	writeCardFile("SONGS/DELUGE.XML", asADelugeReadsIt(readCardFile("SONGS/SECTIONS.XML")));
	loadSongFrom("SONGS/SECTIONS.XML");
	CHECK_EQUAL(40, currentSong->songGridScrollY);
	loadSongFrom("SONGS/DELUGE.XML");
	CHECK_EQUAL(kDelugeNumSections - static_cast<int32_t>(kGridHeight), currentSong->songGridScrollY);
}

// The card's song, which uses nothing past section 23, saves byte for byte what the engine saved before this patch:
// card/SAVED/PRE0003.XML, saved from the same song by upstream's engine at a640848, with no patch of the series. That
// save is from an x86 build: upstream computes some saved values in floating point (the reverb's roomSize, for one) and
// ARM rounds them differently, so on ARM the bytes differ before and after the patch alike, and the check runs on x86
// only. The test above (no deluq field, no section past 23) runs on both. One value is no longer upstream's: patch 0052
// writes the reverb's sidechain sync as the loader reads it, a step higher at this song's resolution.
TEST(MoreSections, ASongWithNothingPastSection23SavesTheSameBytesAsBeforeThePatch) {
#if defined(__arm__) || defined(__aarch64__)
	return;
#endif
	if (!cardIn()) {
		return;
	}
	bootOnce();
	loadHeadlessSong();
	saveSongTo("SONGS/SECTIONS.XML");
	std::string const saved = readCardFile("SONGS/SECTIONS.XML");
	std::string before = readCardFile("SAVED/PRE0003.XML");
	std::string const syncLevel = "syncLevel=\"";
	size_t const reverbs = before.find(syncLevel, before.find("<compressor", before.find("<reverb"))) + syncLevel.size();
	CHECK(reverbs < before.find("</reverb>"));
	before[reverbs]++;
	CHECK_EQUAL(before.size(), saved.size());
	if (before != saved) {
		size_t at = 0;
		while (at < before.size() && at < saved.size() && before[at] == saved[at]) {
			at++;
		}
		// On one line, newlines and tabs shown, so a log's last lines hold all of it
		auto oneLine = [](std::string text) {
			std::string out;
			for (char c : text) {
				out += c == '\n' ? std::string("\\n") : c == '\t' ? std::string(" ") : std::string(1, c);
			}
			return out;
		};
		size_t const from = at > 40 ? at - 40 : 0;
		FAIL(("differs at byte " + std::to_string(at) + ": before [" + oneLine(before.substr(from, 80)) + "] saved ["
		      + oneLine(saved.substr(from, 80)) + "]")
		         .c_str());
	}
}
