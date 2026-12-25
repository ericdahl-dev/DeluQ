// Which track plays on which outputs (../unit/firmware/track_pairs.h). Pure: tracks are the addresses of letters.
#include "CppUTest/TestHarness.h"
#include "track_pairs.h"
#include <string>
#include <vector>

namespace {
char letters[26];
char songs[2];
struct Song {
	TrackPairs pairs;
	unsigned cardPairs = 8;
	/// The tracks as the Session grid shows them, left to right: letters that make sound, or small ones that don't (MIDI).
	/// Gives the pairs, first to last: "ab.", with a dot for one nobody has.
	std::string with(std::string const& grid, int song = 0) {
		std::vector<TrackPairs::Track> tracks; // the song's own order is the other way round
		for (size_t i = grid.size(); i-- > 0;) {
			bool const sounds = grid[i] >= 'A' && grid[i] <= 'Z';
			tracks.push_back({&letters[grid[i] - (sounds ? 'A' : 'a')], sounds});
		}
		pairs.update(&songs[song], tracks, cardPairs);
		std::string text(cardPairs, '.');
		for (size_t i = 0; i < tracks.size(); i++) {
			if (int const pair = pairs.pairOf(int32_t(i)); pair >= 0) {
				text.at(size_t(pair)) = grid[grid.size() - 1 - i];
			}
		}
		return text;
	}
};
} // namespace

TEST_GROUP(TrackPairs) {
	Song song;
};

TEST(TrackPairs, TracksThatSoundTakeThePairsInTheGridsOrder) {
	STRCMP_EQUAL("ABDE....", song.with("ABcDE").c_str());
}

TEST(TrackPairs, ATrackAddedDoesNotMoveTheOthers) {
	song.with("ABC");
	STRCMP_EQUAL("ABCD....", song.with("ABCD").c_str());
	STRCMP_EQUAL("ABCDE...", song.with("EABCD").c_str()); // wherever in the grid it is
}

TEST(TrackPairs, ATrackMovedInTheGridKeepsItsPair) {
	song.with("ABC");
	STRCMP_EQUAL("ABC.....", song.with("CAB").c_str());
}

TEST(TrackPairs, ATrackDeletedLeavesItsPairForTheNextNewOne) {
	song.with("ABC");
	STRCMP_EQUAL("A.C.....", song.with("AC").c_str());
	STRCMP_EQUAL("ADC.....", song.with("ACD").c_str());
	STRCMP_EQUAL("ADCE....", song.with("ACDE").c_str());
}

TEST(TrackPairs, TracksPastTheLastPairHaveNoneUntilOneIsFree) {
	song.cardPairs = 3;
	STRCMP_EQUAL("ABC", song.with("ABCDE").c_str());
	CHECK_EQUAL(TrackPairs::kNone, song.pairs.pairOf(0)); // E
	STRCMP_EQUAL("ADC", song.with("ACDE").c_str());
}

TEST(TrackPairs, AnotherSongStartsAfresh) {
	song.with("ABC");
	song.with("AC");
	STRCMP_EQUAL("AC......", song.with("AC", 1).c_str());
	STRCMP_EQUAL("........", song.with("", 0).c_str());
}

// The memory of a song deleted is the next one's: the same addresses, for other tracks.
TEST(TrackPairs, ASongAtTheLastOnesAddressStartsAfreshOnceThatIsForgotten) {
	song.with("ABC");
	song.pairs.forget();
	STRCMP_EQUAL("CBA.....", song.with("CBA").c_str());
}

TEST(TrackPairs, ASmallerCardTakesThePairsItHasAndABiggerOneAddsToThem) {
	song.with("ABCDE");
	song.with("BCDE"); // B to E on the second to the fifth
	song.cardPairs = 3;
	STRCMP_EQUAL("DBC", song.with("BCDE").c_str());
	song.cardPairs = 8;
	STRCMP_EQUAL("DBCE....", song.with("BCDE").c_str());
}

TEST(TrackPairs, NoPairsNoTracksAndMoreTracksThanAreListed) {
	song.cardPairs = 0;
	STRCMP_EQUAL("", song.with("AB").c_str());
	CHECK_EQUAL(TrackPairs::kNone, song.pairs.pairOf(0));
	std::vector<TrackPairs::Track> many(100, {&letters[0], true});
	song.pairs.update(&songs[0], many, 8);
	CHECK_EQUAL(TrackPairs::kNone, song.pairs.pairOf(99));
	CHECK_EQUAL(TrackPairs::kNone, song.pairs.pairOf(-1));
}
