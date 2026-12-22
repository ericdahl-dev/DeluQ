// Blocks a test takes from the firmware's allocator (memory/general_memory_allocator.h), given back when it ends,
// however it ends: a failed check leaves no memory taken for the next test.
#pragma once
#include "memory/general_memory_allocator.h"
#include <vector>

struct Blocks : std::vector<void*> {
	Blocks() = default;
	Blocks(Blocks const&) = delete;
	Blocks& operator=(Blocks const&) = delete;
	~Blocks() { release(); }
	void release() {
		for (void* const block : *this) {
			GeneralMemoryAllocator::get().dealloc(block);
		}
		clear();
	}
};
