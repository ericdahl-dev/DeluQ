// What the instrument profile's tests call of the firmware's own allocator (memory/), which they don't build (the
// engine and headless profiles do, host_memory.cpp): the parameter tests' allocator stands in for it
// (../parameters/mocks/memory.cpp), without its fast paths, stack check or the queues of memory it can steal back. Each function has the firmware's signature and fails the test which calls it
// (unbuilt.h).
#include "memory/general_memory_allocator.h"
#include "unbuilt.h"

// The C entry to the allocator, as the firmware's own (general_memory_allocator.cpp).
extern "C" void* delugeAlloc(unsigned int requiredSize, bool mayUseOnChipRam) {
	return GeneralMemoryAllocator::get().alloc(requiredSize, mayUseOnChipRam, false, nullptr);
}

// NOLINTBEGIN(readability-convert-member-functions-to-static)
void* allocLowSpeed(uint32_t /*requiredSize*/, void* /*thingNotToStealFrom*/) {
	unbuiltFirmware();
}
void* allocMaxSpeed(uint32_t /*requiredSize*/, void* /*thingNotToStealFrom*/) {
	unbuiltFirmware();
}
// The firmware checks how much of its own stack is left, a hardware debugging aid; a host process has its own stack.
void GeneralMemoryAllocator::checkStack(char const* /*caller*/) {
}
void GeneralMemoryAllocator::putStealableInQueue(Stealable* /*stealable*/, StealableQueue /*q*/) {
	unbuiltFirmware();
}
void GeneralMemoryAllocator::putStealableInAppropriateQueue(Stealable* /*stealable*/) {
	unbuiltFirmware();
}
// NOLINTEND(readability-convert-member-functions-to-static)
