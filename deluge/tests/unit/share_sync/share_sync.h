// The share sync's executor (Dex xdxkitf0): one sync between the share folder (plain Linux files) and the engine's card
// (through FatFs, which must already be mounted), carried out in steps of bounded work, so the firmware's thread can
// run it between two slices of the main loop without holding the audio routine off for long (the codec's ring is 128
// frames, 2.9 ms). It lists both sides, hashes what the planner asks (share_sync_plan.h), plans, copies a chunk at a
// time, then writes the manifest and a line a file to the share's log. No firmware: what the engine has loaded comes
// in through Options::inUse.
//
// A song or preset is looked at as it is copied (damaged_text.h): one that is damaged for certain never replaces another, and a
// good one replaced by one that may be is kept as .bak.
// On the card a file is written whole under a temporary name, then put in place (the old one unlinked, the new one
// renamed), so a card that fills up, or a failure, leaves no partial file. The same in the share (rename(2)). A file
// is opened again for each chunk on the card, never held open between steps: the firmware may mount the card again
// meanwhile (StorageManager::initSD()), which leaves open files invalid.
// What the engine has written on the card since the last sync is told by FAT's archive attribute, not by size and time:
// FatFs sets it, in the same sector as the size and time, whenever a file is written or renamed, and nothing in the engine
// clears it. A whole sync clears it on each file it has left the same on both sides, once the manifest that says so is on
// the share's disk. So a save is still seen after a restart, a power cut, or with the board's clock wrong. An export writes
// nothing to the card, so the next whole sync reads what it exported once more. Not told: a folder renamed (by a computer
// over SysEx) in the place of another, whose files keep their attribute.
// Synced: SONGS, SAMPLES, KITS, SYNTHS, PATTERNS (note patterns), MIDI (MIDI track presets), MIDI_DEVICES (device
// definitions) and DX7 (banks, .syx), with their subfolders: every file in them, whatever its type. A whole sync makes
// the ones the share lacks. Never: SETTINGS (a deploy carries it, scripts/card-settings.py), RECORDINGS (the share's own), the firmware's
// TEMP folders, hidden (dot) files, .bak files, Thumbs.db and desktop.ini (left out, not reported).
#pragma once
#include "share_sync_plan.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace share_sync {

/// The share's own files, in its root.
constexpr char const* kManifestName = ".deluq-sync";
constexpr char const* kLogName = "SYNC-LOG.TXT";
/// The temporary name a copy is written under, in the folder it goes to, on the card. In the share too, before 2026-12-28,
/// where one that is left may hold the only copy of a file: it is brought back as RECOVERED.bak.
constexpr char const* kTempName = ".deluq-sync.tmp";
/// The same in the share. One that is left is a copy of a card's file that was cut short: it is removed.
constexpr char const* kStageName = ".deluq-sync.new";
/// What a share file that an export replaces is called, before its own name, until it is a .bak or removed. One that is left
/// is brought back as a .bak, but for one that the share or the card still has.
constexpr char const* kOldPrefix = ".deluq-sync.old.";
/// On the card, in its root: the engine has started on this card. Its date is that of the first start.
constexpr char const* kStartedName = ".deluq-started";
/// The folders synced, on both sides.
constexpr char const* kFolders[] = {"SONGS",    "SAMPLES", "KITS",         "SYNTHS",
                                    "PATTERNS", "MIDI",    "MIDI_DEVICES", "DX7"};
/// The share's log is cut back to its newest half when it grows past this.
constexpr size_t kLogLimit = 64 * 1024;

struct Options {
	std::string shareRoot; ///< The share folder, e.g. /home/arduino/deluq-share
	/// Now, in ns since the epoch (the share's times are compared with it). None: the system's clock.
	std::function<int64_t()> nowNs;
	/// Upper-case card paths of the files the engine has loaded (share_sync_plan.h, Input::inUse). None: nothing.
	std::function<std::set<std::string>()> inUse;
	/// Whether something loaded plays from this card file's clusters, whatever path it knows the file by. None: no.
	std::function<bool(std::string const&)> streams;
	/// A file has been put in place on the card, over another or as a new one: where the card's files start has changed.
	std::function<void()> cardPlaced;
	/// How many times the engine has written this card path (its key()) since it started: a copy of it into the share,
	/// or over it onto the card, that sees the count change stops (a save the same size in FAT's same two seconds). None:
	/// by time and size only.
	std::function<uint64_t(std::string const&)> cardWrites;
	/// The card on its disk, for a power cut (host_card.h): flushCard returns once everything written to it is, on the
	/// sync's thread, and flushCardHere the same on another; false if the disk failed. holdCardFlushes(true): what is
	/// written until holdCardFlushes(false) needn't be, each time, by itself. None: nothing is flushed.
	std::function<bool()> flushCard;
	std::function<bool()> flushCardHere;
	std::function<void(bool)> holdCardFlushes;
	/// The bytes read or written a piece of work.
	size_t chunkBytes = 32 * 1024;
	/// False: what the plan would copy onto the card waits for a sync that may (an export; the sync after the song
	/// loads, which runs while it plays). Not counted. Files' archive attributes are cleared all the same, but by an export.
	bool writeCard = true;
	/// False: what the plan would copy into the share waits (the start-up sync, before the song loads: the card's
	/// files go into the share afterwards, in steps). Not counted. The start song (kStartSong) is copied all the same.
	bool writeShare = true;
	/// The share's file calls are made on a thread of their own, one for all syncs, so that a slow or hanging disk or
	/// network share holds nobody up: step() returns while one is under way, and ~Sync() doesn't wait for it. All else
	/// (the card, and the functions above but flushCardHere) stays on the thread that calls step().
	bool ownShareThread = false;
};

/// What a sync did.
struct Result {
	bool done = false;
	bool noShare = false;   ///< The share folder isn't there: nothing done
	bool failed = false;    ///< Something went wrong that isn't a full card (in the log)
	unsigned copied = 0;    ///< Files copied, either way
	unsigned toCopy = 0;    ///< Files the plan had to copy
	unsigned cardFull = 0;  ///< Files that didn't fit on the card
	unsigned baks = 0;      ///< Old files kept as .bak
	unsigned skippedInUse = 0;
	unsigned skippedBadName = 0;
	unsigned skippedBusy = 0;
	unsigned skippedChanged = 0; ///< Changed while syncing (the source, or the file it would replace): the next sync
	unsigned skippedCutOff = 0;  ///< Files in the share whose end is missing: a copy that broke off (songs, kits, synths, samples)
	unsigned gone = 0;           ///< An export: saves that are no longer on the card
	unsigned leftOnCard = 0;     ///< An export: saves whose file in the share is the newer, which only a whole sync settles
	unsigned skippedDamaged = 0; ///< Songs and presets that are damaged for certain (damaged_text.h), on either side
	unsigned skipped() const {
		return skippedInUse + skippedBadName + skippedBusy + skippedChanged + skippedCutOff + skippedDamaged;
	}
	std::vector<std::string> log; ///< One line a file copied, kept or skipped, and each failure
};

class Sync {
public:
	/// A whole sync of every synced folder.
	explicit Sync(Options options);
	/// An export: only these card paths (what the engine just saved); nothing is written to the card, whatever
	/// options.writeCard says.
	Sync(Options options, std::vector<std::string> cardPaths);
	~Sync();
	Sync(Sync const&) = delete;
	Sync& operator=(Sync const&) = delete;

	/// Does work until timeUp() says to stop (it is asked after each piece: a chunk of a file, a hash, a listing), or
	/// the sync is done. Returns whether it is done.
	bool step(std::function<bool()> const& timeUp);
	/// All of it, at once (start-up, before the song loads).
	void run();
	/// The same, as a process ends: given up once one of the share's calls has taken callLimit, or after limit in all. Only
	/// ownShareThread's calls can be given up. Returns whether it is done; if not, it is only to be destroyed.
	bool run(std::chrono::milliseconds callLimit, std::chrono::milliseconds limit);
	bool done() const;
	/// With ownShareThread, only once it is done: the share's thread may be adding to it.
	Result const& result() const;
	/// Waits until all that dropped syncs left to the share's thread is done, their temporary files removed, or
	/// the limit is over: false. As a process ends.
	static bool waitForShare(std::chrono::milliseconds limit);

private:
	struct State;
	std::unique_ptr<State> state_;
};

/// The manifest's lines written a piece of work.
constexpr size_t kManifestLinesAPiece = 16;

/// FNV-1a, 64 bits: the content hash the manifest keeps.
constexpr uint64_t kHashStart = 0xCBF29CE484222325ull;
uint64_t hashMore(uint64_t hash, void const* data, size_t size);

/// The card's volume serial, from its boot sector (FatFs mounted).
std::optional<uint32_t> cardSerial();

/// Leftover temporary files of a sync that was cut short, removed from the card's synced folders. Start-up only.
void removeCardLeftovers();

} // namespace share_sync
