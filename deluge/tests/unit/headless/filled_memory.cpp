// See filled_memory.h. HeadlessTests links with --wrap=<MemoryRegion::alloc()> (CMakeLists.txt), which every block of the
// firmware's allocator comes from, and --wrap=<MemoryRegion::dealloc()>, where each goes back.
// REFUSED_FROM=1 in the environment prints where each refused request came from, for addr2line.
#include "filled_memory.h"
#include "memory/general_memory_allocator.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>

namespace {
filled_memory::Fill now = filled_memory::Fill::nothing;
uint32_t noise = 0;
bool counting = false;
uint32_t requested = 0;
uint32_t toGive = 0;
bool noiseInFreed = false;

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

filled_memory::RefusedAfter::RefusedAfter(uint32_t given) {
	counting = true;
	requested = 0;
	toGive = given;
}
filled_memory::RefusedAfter::~RefusedAfter() {
	counting = false;
}
filled_memory::NoiseInWhatIsFreed::NoiseInWhatIsFreed() {
	noiseInFreed = true;
}
filled_memory::NoiseInWhatIsFreed::~NoiseInWhatIsFreed() {
	noiseInFreed = false;
}
uint32_t filled_memory::RefusedAfter::requests() {
	return requested;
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
void __real__ZN12MemoryRegion7deallocEPv(MemoryRegion* region, void* address);
void __wrap__ZN12MemoryRegion7deallocEPv(MemoryRegion* region, void* address);
void __wrap__ZN12MemoryRegion7deallocEPv(MemoryRegion* region, void* address) {
	if (noiseInFreed) {
		uint32_t const header = *(static_cast<uint32_t*>(address) - 1);
		uint32_t const type = header & SPACE_TYPE_MASK;
		if (type != SPACE_HEADER_EMPTY && type != SPACE_HEADER_STEALABLE) {
			std::memset(address, 0xA5, header & SPACE_SIZE_MASK);
		}
	}
	__real__ZN12MemoryRegion7deallocEPv(region, address);
}
void* __real__ZN22GeneralMemoryAllocator5allocEjbbPv(GeneralMemoryAllocator* allocator, uint32_t size, bool onChip,
                                                    bool stealable, void* notFrom);
void* __wrap__ZN22GeneralMemoryAllocator5allocEjbbPv(GeneralMemoryAllocator* allocator, uint32_t size, bool onChip,
                                                    bool stealable, void* notFrom);
void* __wrap__ZN22GeneralMemoryAllocator5allocEjbbPv(GeneralMemoryAllocator* allocator, uint32_t size, bool onChip,
                                                    bool stealable, void* notFrom) {
	if (counting && !stealable && requested++ >= toGive) {
		static char const* const asked = std::getenv("REFUSED_FROM");
		if (asked != nullptr && *asked != 0 && requested == toGive + 1) {
			void* from[12];
			int const depth = backtrace(from, 12);
			printf("REFUSED %u:", toGive);
			for (int i = 1; i < depth; i++) {
				printf(" %p", from[i]);
			}
			printf("\n");
		}
		return nullptr;
	}
	return __real__ZN22GeneralMemoryAllocator5allocEjbbPv(allocator, size, onChip, stealable, notFrom);
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
