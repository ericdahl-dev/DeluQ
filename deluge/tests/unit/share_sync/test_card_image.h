// The ShareSyncTests' card: FatFs (the firmware's own ff.c) over a disk image file a test makes, as host_card.cpp gives
// the engine its card.img. A test makes an image (mkfs.fat), puts files on it (mcopy), mounts it here, syncs, and reads
// it back with mtools.
#pragma once
#include <string>

namespace test_card {
/// Mounts this image (unmounting any other): whether FatFs could.
bool mount(std::string const& image);
void unmount();
/// The disk writes since the image was mounted.
unsigned writes();
/// The sectors read and written since the image was mounted: the card work done, the same on any machine.
unsigned long sectors();
/// The time FatFs stamps files with, in seconds since the epoch, held there until 0: files saved in FAT's same two
/// seconds, whatever the test machine is doing.
void holdTime(long long seconds);
} // namespace test_card
