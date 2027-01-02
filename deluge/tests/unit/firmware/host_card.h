// The card image's sectors (host_card.cpp): what the disk is sure to have of them, for the share sync; and, for tests, a card
// that is slow, or never answers, and a record of what was written and flushed.
#pragma once
#include "read_times.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

namespace host_card {
/// The firmware's thread: whether its writes from now on aren't flushed by themselves (card_write_order.h), for a file
/// nothing leads to yet, written in many pieces; the caller flushes it with flush() before something does.
void holdFlushes(bool hold);
/// The firmware's thread, between FatFs's calls: everything written so far is on the disk when it returns. The audio routine
/// runs meanwhile. False if the disk failed.
bool flush();
/// The same from any other thread, which waits for the disk itself.
bool flushHere();
/// Whether the card reader's reads (sample clusters) are timed from now on: read_times.h. Off until asked for.
void timeReads(bool on);
/// Their figures since the last time; none if they aren't timed.
std::optional<ReadTimes::Figures> takeReadTimes();

/// While one is set, the firmware's own reads, writes and flushes (not the sample clusters' reads) call this first, on the
/// thread that does them, and none takes the short way past that thread that a read of what is in memory has. Null: as ever.
void setBeforeOwnTransfer(std::function<void()> before);
/// The same, called once each is done and before the firmware's thread is told so. In place of the one above, if that is set.
void setAsOwnTransferEnds(std::function<void()> ends);
/// While one is set, each read of a sample cluster by the card reader calls this first, on the card reader's thread, and
/// fails with nothing read if it says no. Null: as ever.
void setBeforeClusterRead(bool (*before)());
/// The card reader's (sample clusters): CardReader::setAsItGoesToSleep().
void setAsCardReaderGoesToSleep(void (*call)());
/// While one is set, a read of the firmware's own that takes in a sector it says yes to fails, as on a card with a bad
/// spot. Null: as ever.
void setBadSectors(std::function<bool(uint64_t sector)> bad);
/// While one is set, each read, write and flush of the firmware's own asks it first, on the firmware's thread, and fails with
/// nothing done if it says yes, as on a card that doesn't answer for a moment. Null: as ever.
void setFails(std::function<bool()> fails);
/// What the firmware's own thread asked of the image, in order, each once it is done: a write (its bytes) or a flush.
struct Done {
	bool flush;
	uint64_t at;
	std::byte const* bytes;
	size_t size;
};
/// Null: none. On the firmware's thread.
void setRecorder(std::function<void(Done const&)> recorder);
} // namespace host_card
