// What of the card image must be on the disk before what is written next (host_card.cpp).
//
// The firmware's own writes go into the kernel's memory, which puts them on the disk later, up to half a minute, and in any
// order. On the Deluge the card has each write before the next one is sent. FatFs counts on that: it writes a file's
// contents, then where they are (the FAT), then the folder's entry, and the engine only then deletes the song it replaces.
// So a pulled plug costs a Deluge what wasn't written yet, and never a song that was there. For the same here, what a write
// depends on is flushed before it:
//   - a single sector, FatFs's own (the FAT, a folder, FSInfo) or a file's last bit, is flushed before anything is written
//     anywhere else;
//   - whole runs of a file's contents aren't, among themselves: nothing leads to them until the FAT and the folder do;
//   - at the end of each FatFs call that must last (CTRL_SYNC: a file closed or synced, deleted, renamed, a folder made)
//     everything is.
#pragma once
#include <cstdint>

namespace host_card {
class WriteOrder {
public:
	/// Whether what was written must be flushed before this is.
	[[nodiscard]] bool flushBefore(uint32_t sector, uint32_t count) const {
		return single_ && (sector / kTogether != at_ || (sector + count - 1) / kTogether != at_);
	}
	void wrote(uint32_t sector, uint32_t count) {
		unflushed_ = true;
		single_ = count == 1;
		at_ = sector / kTogether;
	}
	void flushed() { unflushed_ = single_ = false; }
	/// Whether anything written isn't flushed.
	[[nodiscard]] bool unflushed() const { return unflushed_; }

private:
	/// The sectors of one page of the kernel's memory, 4 KiB: they go to the disk together, so need no order.
	static constexpr uint32_t kTogether = 8;
	bool unflushed_ = false;
	bool single_ = false; ///< The last write was a single sector, not flushed
	uint32_t at_ = 0;     ///< The last write's page
};
} // namespace host_card
