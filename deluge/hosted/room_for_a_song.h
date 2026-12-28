/* SPDX-License-Identifier: GPL-3.0-or-later */
// Whether a song fits in memory beside all of the one that plays (engine patch 0089). The firmware used to delete what
// wouldn't sound of the playing song before it read the new one, as it might not fit, and if the file then turned out
// damaged, that was lost for nothing.
//
// What runs out is not the 60 MB that samples share, but the 4 MB beside them. A song is laid there first; and its names and
// lists can be nowhere else, and when there is no room some are left empty without a word: a good song is then taken for a
// damaged one, or loads with parts missing. Other failures freeze the firmware. So the question is asked before the song is
// read, and once more after.
#pragma once

#include "memory/general_memory_allocator.h"
#include <cstdint>

namespace hosted {

inline uint32_t memoryLeftIn(int32_t region) {
	auto& spaces = GeneralMemoryAllocator::get().regions[region].emptySpaces; // 256 at most
	uint32_t left = 0;
	for (int32_t i = 0; i < spaces.getNumElements(); i++) {
		left += static_cast<EmptySpaceRecord*>(spaces.getElementAddress(i))->length;
	}
	return left;
}

/// Whether a song whose file has this many bytes should fit. One that the firmware has saved takes one to two times its
/// file's size; and the song that plays needs some for itself meanwhile.
inline bool roomForASong(uint64_t fileSize) {
	constexpr uint64_t kToSpare = 512 << 10;
	uint64_t const names = memoryLeftIn(MEMORY_REGION_EXTERNAL);
	return names >= kToSpare && names + memoryLeftIn(MEMORY_REGION_INTERNAL) >= kToSpare + 2 * fileSize;
}

/// Whether there was memory enough, asked once the song has been read. A file that some other program wrote can be so terse
/// that the song takes ten times its size.
inline bool roomWasEnough() {
	return memoryLeftIn(MEMORY_REGION_EXTERNAL) >= 256 << 10;
}

} // namespace hosted
