// The share sync's planner (Dex xdxkitf0): what to copy between the share folder (a Samba share on the UNO Q, plain
// Linux files) and the engine's card (card.img, through the firmware's FatFs), decided from what each side holds now and
// what both held at the last sync (the manifest). Pure: no files, no clock, no firmware. The executor (share_sync.h)
// lists both sides, works out the content hashes the planner asks for (hashesNeeded()), plans, then carries the plan
// out.
//
// The rules (three-way, by path, case ignored as FAT ignores it):
// - A file on one side only is copied to the other. Nothing is ever deleted: a file deleted on one side comes back from
//   the other at the next sync.
// - On both sides with the same content: nothing to copy.
// - Only one side changed since the last sync: that side is copied over the other.
// - Both changed, or no last sync to tell by: the newer wins; the loser is kept in the share as NAME.EXT.bak
//   (NAME.EXT.1.bak, .2.bak... if taken). Equal times: the share wins.
// - A new card image (its volume serial isn't the manifest's: a deploy rebuilt card.img): the card's times say
//   nothing, and its files are the deploy's, rebuildable from the repo, so the share is the user's copy: what differs
//   goes onto the card, with no .bak. But for SONGS/HEADLESS.XML, the deploy's chosen start song, which goes into the
//   share, the share's old one kept as SONGS/HEADLESS.XML.bak.
//   What such a sync leaves undone (no room, still being written) keeps this rule, though the manifest's card is the new one
//   from then on: the manifest has the card's file as known and the share's as changed, or the start song's mark
//   (kStartSongWaits).
// - The same, but the engine has started on the card before (its mark is there), and the manifest missed it: the share's disk
//   was full, or there was no share. The player's saves may be among its files, and nothing tells them for certain from the
//   deploy's, nor does the manifest, which is another card's (Input::noLastSync). One dated after the mark is a save: the
//   newer wins. Any other loses to the share's. The loser is kept as .bak. The start song is the card's all the same, also
//   when it is the card before the last deploy that was put in place again.
// - Skipped, and reported: names FAT can't hold or that clash with another but for case (bad name); share files changed
//   in the last 5 s, or that someone has open for writing, which the executor finds (still being copied in); card files
//   the engine has loaded, which a copy onto the card would leave it reading stale clusters of (in use).
#pragma once
#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace share_sync {

/// A file in the share, by its path from the share's root ("SONGS/A.XML").
struct ShareFile {
	std::string path;
	uint64_t size = 0;
	int64_t mtimeNs = 0; ///< Modified, in ns since the epoch
	std::optional<uint64_t> hash{};
};

/// A file on the card, by its path from the card's root.
struct CardFile {
	std::string path;
	uint64_t size = 0;
	uint32_t fatTime = 0; ///< FAT's packed local date (high 16 bits) and time (low 16): what the manifest compares
	int64_t mtimeNs = 0;  ///< The same, in ns since the epoch: for "newer wins"
	std::optional<uint64_t> hash{};
	/// FAT's archive attribute: written, or renamed, since a sync last cleared it (share_sync.h). Its size and time may
	/// still be the manifest's (FAT's time is to 2 s, and a clock can go back), so only its content tells.
	bool written = false;
};

/// One file as both sides held it after the last sync that copied or checked it.
struct Known {
	std::string path;
	uint64_t hash = 0;
	uint64_t shareSize = 0;
	int64_t shareMtimeNs = 0;
	uint64_t cardSize = 0;
	uint32_t cardFatTime = 0;
};

/// What the last sync left: the card's volume serial and every file it knew on both sides.
struct Manifest {
	std::optional<uint32_t> cardSerial{};
	std::deque<Known> files; ///< Never moved as it grows: with thousands of files that is a long piece of work
	/// files' index by key(path), kept by put(): find() and put() take the same time however many files there are.
	std::unordered_map<std::string, size_t> byKey{};

	/// One line of header, then a line a file: hash, the share's size and time, the card's size and time, path (tabs
	/// between). What can't be read is left out: a manifest that is lost only costs hashing.
	std::string text() const;
	static Manifest parse(std::string_view text);
	/// The same a line at a time, for a reader that stops between lines: the header's line, then one a file.
	std::string header() const;
	static std::string line(Known const& known);
	/// One line read; the first must be the header. False: the text isn't a manifest of this version (start again).
	bool readLine(std::string_view line, bool first);
	Known const* find(std::string_view path) const;
	Known* find(std::string_view path);
	/// Replaces the entry for known.path, or adds it.
	void put(Known known);
};

enum class Op : uint8_t {
	toCard,  ///< Copy the share's file onto the card
	toShare, ///< Copy the card's file into the share
	same,    ///< Nothing to copy: both hold the same (the manifest is brought up to date)
	skip,
};
enum class Skip : uint8_t { none, badName, busy, inUse };

struct Action {
	Op op;
	std::string path;     ///< The share's name for it if it has one, else the card's
	bool keepBak = false; ///< The side copied over had changed too: keep its file in the share as .bak first
	Skip why = Skip::none;
	bool operator==(Action const&) const = default;
};

struct Input {
	Manifest const& manifest;
	std::vector<ShareFile> const& share;
	std::vector<CardFile> const& card;
	int64_t nowNs = 0;
	uint32_t cardSerial = 0;
	/// When the engine first started on this card, as FAT has it. None: never, or the sync doesn't say.
	std::optional<uint32_t> cardStarted{};
	/// The manifest is another card's, and says nothing of this one's files: as if there were none.
	bool noLastSync = false;
	/// Upper-case paths of the card files the engine has loaded.
	std::set<std::string> const& inUse;
};

/// The path as the card compares it: ASCII upper case.
std::string key(std::string_view path);
/// Whether FAT can hold the path as it is (printable ASCII, none of "*:<>?\|, no part ending in a dot or space, no
/// hidden or system junk).
bool fatName(std::string_view path);
/// How long a share file must have been left alone to be copied.
constexpr int64_t kSettleNs = 5'000'000'000;
/// The song the engine loads at start, which a deploy chooses.
constexpr char const* kStartSong = "SONGS/HEADLESS.XML";

/// Known::cardFatTime of a start song a deploy chose that isn't in the share yet: a time no FAT file has (its month is 15).
constexpr uint32_t kStartSongWaits = 0xFFFFFFFF;

/// The paths (as each side names them) whose content hash the planner needs: a file whose size or time isn't the
/// manifest's, a card file written since the last sync, or one on both sides that the manifest doesn't know.
struct Needed {
	std::vector<std::string> share;
	std::vector<std::string> card;
};
Needed hashesNeeded(Input const& input);

/// One action a path, in path order (by key).
std::vector<Action> plan(Input const& input);

} // namespace share_sync
