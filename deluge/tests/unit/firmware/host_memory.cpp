// The Deluge's memory, for the firmware's own allocator (memory/, built for the engine and headless profiles): its
// regions are bounded by the firmware's linker symbols and by the SDRAM's end (EXTERNAL_MEMORY_END), so the host maps
// memory where they say, before anything allocates, and gives the allocator the two functions it has that are the
// Deluge's alone. With it, samples, delay and reverb buffers and everything else the firmware allocates come from
// the allocator the Deluge has, and under pressure it steals cached sample clusters back as the Deluge does.
//
// The map (the Deluge's from its linker script, linker_script_rz_a1l.ld, and RZA1/cpu_specific.h; the symbols are
// set in CMakeLists.txt):
//   SDRAM      0x0C000000-0x10000000 (64 MiB), at its own address. The firmware's own SDRAM sections end at
//              __sdram_bss_end, 1.3 MiB in; the general ("external") region starts there, about 2.6 MiB of it, then
//              128 KiB of small external, then from the next 1 MiB boundary to the end the stealable region (60 MiB),
//              which caches sample clusters and takes what the others can't.
//   Internal   the CPU's 3 MiB of on-chip RAM, which the Deluge has at 0x20000000: moved down to 0x10000000, because a
//              32-bit AddressSanitizer keeps its shadow at 0x20000000. Its layout is the Deluge's: the small internal
//              region from the end of the frunk statics (21 KiB) to 0x...20000, then the firmware's own
//              internal sections (1.3 MiB, with the MMU table and the exception stacks), the internal region (1.5 MiB)
//              to the program stack, and the 32 KiB stack itself (unused: the host thread has its own).
// The firmware's own sizes are a real firmware's: the linker symbols of a deluge.elf built from upstream's d064a9f with
// Synthstrom's toolchain (v22), its internal RAM moved down with the rest. They change a little with each version; the
// host's code and data aren't in these regions, so only the regions' sizes matter.
//
// Only what the firmware asks its allocator for comes from these regions. On the Deluge, plain new and the standard
// containers go to the allocator too (memory/operators.cpp, into the external region); here they use the host's own
// malloc, which isn't built from these regions (see operator delete below). So the host has more memory in effect than
// a Deluge, and the allocator starts stealing clusters later than a Deluge would with the same song.
//
// The mapping is anonymous and reserves nothing (MAP_NORESERVE): a page takes memory only once the firmware writes it,
// so the UNO Q pays for what's used, at most the 67 MiB the Deluge itself has.
//
// Threads: the allocator is the Deluge's, made for one thread and interrupts it guards against. On the host every
// allocation is on the firmware's thread (the one that calls host_main::run(), or the test's thread when it calls the
// firmware): the audio routine is one of the scheduler's tasks there (ADR 0002, 0009), and the ALSA player's thread
// only reads the codec's ring. No other host thread calls the firmware.
#include "memory/general_memory_allocator.h"
#include "host_failure.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <new>
#include <sys/mman.h>

#include "RZA1/cpu_specific.h"

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

// The firmware's linker symbols: only their addresses mean anything (CMakeLists.txt sets them).
// NOLINTBEGIN(readability-identifier-naming)
extern uint32_t program_stack_end;
// NOLINTEND(readability-identifier-naming)

namespace {
// NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)
uintptr_t mapStart() {
	return EXTERNAL_MEMORY_BEGIN;
}
uintptr_t mapEnd() {
	return reinterpret_cast<uintptr_t>(&program_stack_end);
}

// Maps the Deluge's memory before any constructor that could allocate runs (priority 101, the first the program's
// own may have): the allocator sets its regions up the first time anything asks for it. A program that can't have
// the addresses stops here, saying so.
[[gnu::constructor(101)]] void mapTheDelugesMemory() {
	void* const want = reinterpret_cast<void*>(mapStart());
	size_t const size = mapEnd() - mapStart();
	void* const got = mmap(want, size, PROT_READ | PROT_WRITE,
	                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
	if (got != want) {
		char message[160];
		std::snprintf(message, sizeof(message), "host memory: can't map the Deluge's memory at 0x%08lx-0x%08lx (%s)",
		              static_cast<unsigned long>(mapStart()), static_cast<unsigned long>(mapEnd()),
		              got == MAP_FAILED ? std::strerror(errno) : "the kernel put it elsewhere");
		firmware_host::fail(message);
	}
}
bool isTheDelugesMemory(void const* address) {
	auto const at = reinterpret_cast<uintptr_t>(address);
	return at >= mapStart() && at < mapEnd();
}
// NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)

// The operator deletes the program would have had without the ones below: the C++ library's, or a sanitizer's, found
// by their mangled names (std::size_t is unsigned int, j, on 32-bit hosts and unsigned long, m, on 64-bit ones).
// A form that must be there and isn't stops the program, saying which.
template <typename Function>
Function next(char const* name, bool required) {
	auto const found = reinterpret_cast<Function>(dlsym(RTLD_NEXT, name)); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
	if (found == nullptr && required) {
		char message[120];
		std::snprintf(message, sizeof(message), "host memory: no operator delete %s after this one", name);
		firmware_host::fail(message);
	}
	return found;
}
constexpr bool k32 = sizeof(std::size_t) == 4;
using Delete = void (*)(void*);
using SizedDelete = void (*)(void*, std::size_t);
using AlignedDelete = void (*)(void*, std::align_val_t);
using SizedAlignedDelete = void (*)(void*, std::size_t, std::align_val_t);
using NothrowDelete = void (*)(void*, std::nothrow_t const&);
using AlignedNothrowDelete = void (*)(void*, std::align_val_t, std::nothrow_t const&);
Delete nextDelete() {
	static auto const found = next<Delete>("_ZdlPv", true);
	return found;
}
SizedDelete nextSizedDelete() {
	static auto const found = next<SizedDelete>(k32 ? "_ZdlPvj" : "_ZdlPvm", false);
	return found;
}
AlignedDelete nextAlignedDelete() {
	static auto const found = next<AlignedDelete>("_ZdlPvSt11align_val_t", true);
	return found;
}
SizedAlignedDelete nextSizedAlignedDelete() {
	static auto const found =
	    next<SizedAlignedDelete>(k32 ? "_ZdlPvjSt11align_val_t" : "_ZdlPvmSt11align_val_t", false);
	return found;
}
NothrowDelete nextNothrowDelete() {
	static auto const found = next<NothrowDelete>("_ZdlPvRKSt9nothrow_t", false);
	return found;
}
AlignedNothrowDelete nextAlignedNothrowDelete() {
	static auto const found = next<AlignedNothrowDelete>("_ZdlPvSt11align_val_tRKSt9nothrow_t", false);
	return found;
}
} // namespace

// The firmware deletes some objects it made in the allocator's memory, as a Cluster that held nothing
// (AudioFileManager::removeReasonFromCluster()): on the Deluge every delete goes to the allocator
// (memory/operators.cpp). That file isn't built here, since its new would put the host's own objects (the C++
// library's, the sanitizers', the tests') in the Deluge's memory too. So every form of delete looks at where the
// object is: the allocator's memory goes back to the allocator, and anything else to the delete the program had
// without this one (or, for a form it hasn't, the one that form falls back to).
void operator delete(void* address) noexcept {
	if (isTheDelugesMemory(address)) {
		GeneralMemoryAllocator::get().dealloc(address);
	}
	else {
		nextDelete()(address);
	}
}
// C++14's sized delete, which the C++ library calls itself: the same, so neither way round it.
void operator delete(void* address, std::size_t size) noexcept {
	if (isTheDelugesMemory(address)) {
		GeneralMemoryAllocator::get().dealloc(address);
	}
	else if (SizedDelete next = nextSizedDelete(); next != nullptr) {
		next(address, size);
	}
	else {
		nextDelete()(address);
	}
}
// C++17's aligned forms, and the nothrow ones: the same.
void operator delete(void* address, std::align_val_t alignment) noexcept {
	if (isTheDelugesMemory(address)) {
		GeneralMemoryAllocator::get().dealloc(address);
	}
	else {
		nextAlignedDelete()(address, alignment);
	}
}
void operator delete(void* address, std::size_t size, std::align_val_t alignment) noexcept {
	if (isTheDelugesMemory(address)) {
		GeneralMemoryAllocator::get().dealloc(address);
	}
	else if (SizedAlignedDelete next = nextSizedAlignedDelete(); next != nullptr) {
		next(address, size, alignment);
	}
	else {
		nextAlignedDelete()(address, alignment);
	}
}
void operator delete(void* address, std::nothrow_t const& tag) noexcept {
	if (isTheDelugesMemory(address)) {
		GeneralMemoryAllocator::get().dealloc(address);
	}
	else if (NothrowDelete next = nextNothrowDelete(); next != nullptr) {
		next(address, tag);
	}
	else {
		nextDelete()(address);
	}
}
void operator delete(void* address, std::align_val_t alignment, std::nothrow_t const& tag) noexcept {
	if (isTheDelugesMemory(address)) {
		GeneralMemoryAllocator::get().dealloc(address);
	}
	else if (AlignedNothrowDelete next = nextAlignedNothrowDelete(); next != nullptr) {
		next(address, alignment, tag);
	}
	else {
		nextAlignedDelete()(address, alignment);
	}
}

// The firmware checks its stack against the internal RAM below it (general_memory_allocator.cpp's, moved aside as
// checkStackOnTheDeluge): a hardware debugging aid. A host thread's stack is the host's, nowhere near that RAM.
// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void GeneralMemoryAllocator::checkStack(char const* /*caller*/) {
}

// The firmware's C entry for freeing. Built for unit tests, general_memory_allocator.cpp's own calls free() (moved
// aside as delugeDeallocInUnitTests): here the memory is the allocator's, as on the Deluge.
extern "C" void delugeDealloc(void* address) {
	GeneralMemoryAllocator::get().dealloc(address);
}
