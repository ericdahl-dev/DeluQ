// See filled_memory.h. HeadlessTests links with --wrap=<MemoryRegion::alloc()> (CMakeLists.txt), which every block of the
// firmware's allocator comes from.
#include "filled_memory.h"
#include "memory/general_memory_allocator.h"
#include <cstdint>
#include <cstring>

namespace {
filled_memory::Fill now = filled_memory::Fill::nothing;
uint32_t noise = 0;

void fillBlock(void* block, uint32_t size) {
	if (now == filled_memory::Fill::zeros) {
		std::memset(block, 0, size);
	}
	else if (now == filled_memory::Fill::noise) {
		auto* const bytes = static_cast<uint8_t*>(block);
		for (uint32_t i = 0; i < size; i++) {
			noise = noise * 1664525 + 1013904223;
			bytes[i] = (noise >> 24) | 2; // no byte a bool or a small number could have by chance
		}
	}
}
} // namespace

filled_memory::With::With(Fill fill) {
	now = fill;
	noise = 1;
}
filled_memory::With::~With() {
	now = Fill::nothing;
}

// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming): the linker's names
extern "C" {
void* __real__ZN12MemoryRegion5allocEjbPv(MemoryRegion* region, uint32_t size, bool stealable, void* notFrom);
void* __wrap__ZN12MemoryRegion5allocEjbPv(MemoryRegion* region, uint32_t size, bool stealable, void* notFrom);
void* __wrap__ZN12MemoryRegion5allocEjbPv(MemoryRegion* region, uint32_t size, bool stealable, void* notFrom) {
	void* const block = __real__ZN12MemoryRegion5allocEjbPv(region, size, stealable, notFrom);
	if (block != nullptr && !stealable) {
		fillBlock(block, size);
	}
	return block;
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
