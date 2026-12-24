// The lanes' overlap check: voice_lanes_check.h.
//
// The engine is compiled with GCC's kernel address sanitizer instrumentation, which calls a function for every load and
// store and, unlike the thread sanitizer, is there for 32-bit targets. These are those functions: they keep, byte by byte,
// voice's render touched what. Rendered one voice after another ("solo"), a batch fails
// - if a voice touches a byte another wrote, or writes one another read: at the same time, that is a race;
// - if what the sound does after the call for voice i (freeing it, say) writes a byte that a later voice read or wrote, or
//   reads one a later voice wrote: upstream does it before those voices render, the lanes after, so one of them would
//   see what upstream's order wouldn't show it.
// It finds a race that could happen, not one that did: the same answer every time, on one core, for whatever the songs
// it renders reach. The engine's memory is all of it: globals, the heap, function-local statics. Left out are what is
// the thread's own (its stack, its thread-local storage) and the sum the voices add themselves to.
#include "voice_lanes_check.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <link.h>
#include <pthread.h>
#include <unordered_set>
#include <vector>

namespace voice_lanes::check {
namespace {
struct Range {
	uintptr_t from = 0, to = 0;
	[[nodiscard]] bool has(uintptr_t a) const { return a >= from && a < to; }
};
struct Touched {
	uintptr_t address = 0;
	uint32_t batch = 0;
	int16_t writer = -1;      ///< The last voice that wrote it; they render in their order, so also the highest
	int16_t firstReader = -1; ///< The first voice that read it,
	int16_t lastReader = -1;  ///< and the last
	void const* writerAt = nullptr;
	void const* readerAt = nullptr;
};
constexpr size_t kTouched = 1 << 22; // a power of two; a batch touches far fewer bytes
std::vector<Touched> touched;
size_t used = 0;
uint32_t batch = 0;
Kind now = Kind::None;
int voice = 0; ///< Whose render, or after whose call
Range sum, stack, threadLocal;
uint64_t looked = 0;
std::unordered_set<uintptr_t> said;

int findThreadLocal(dl_phdr_info* info, size_t /*size*/, void* /*unused*/) {
	if (info->dlpi_tls_data != nullptr) {
		for (int i = 0; i < info->dlpi_phnum; i++) {
			if (info->dlpi_phdr[i].p_type == PT_TLS && threadLocal.to == 0) { // the program's own comes first
				threadLocal.from = reinterpret_cast<uintptr_t>(info->dlpi_tls_data);
				threadLocal.to = threadLocal.from + info->dlpi_phdr[i].p_memsz;
			}
		}
	}
	return 0;
}
void findOwn() {
	pthread_attr_t attributes;
	void* at = nullptr;
	size_t size = 0;
	pthread_getattr_np(pthread_self(), &attributes);
	pthread_attr_getstack(&attributes, &at, &size);
	pthread_attr_destroy(&attributes);
	stack = {reinterpret_cast<uintptr_t>(at), reinterpret_cast<uintptr_t>(at) + size};
	dl_iterate_phdr(&findThreadLocal, nullptr);
}

void overlap(uintptr_t address, bool write, int earlier, bool earlierWrote, void const* here, void const* there) {
	if (!said.insert(reinterpret_cast<uintptr_t>(here) * 31 + reinterpret_cast<uintptr_t>(there)).second) {
		return;
	}
	std::fprintf(stderr, "OVERLAP at %p: %s voice %d %s it (code %p); voice %d %s it (code %p)\n", (void*)address,
	             now == Kind::Voice ? "the render of" : "what follows the call for", voice, write ? "writes" : "reads", here, earlier,
	             earlierWrote ? "wrote" : "read", there);
}

void touch(uintptr_t address, size_t bytes, bool write, void const* here) {
	if (now == Kind::None) {
		return;
	}
	looked++;
	if (stack.has(address) || threadLocal.has(address) || sum.has(address)) {
		return;
	}
	for (uintptr_t a = address; a < address + bytes; a++) {
		size_t i = (a * 2654435761u) & (kTouched - 1);
		while (touched[i].batch == batch && touched[i].address != a) {
			i = (i + 1) & (kTouched - 1);
		}
		Touched& t = touched[i];
		if (now == Kind::Between) {
			if (t.batch != batch) {
				continue; // no voice came near it
			}
			if (t.writer > voice) {
				overlap(a, write, t.writer, true, here, t.writerAt);
			}
			else if (write && t.lastReader > voice) {
				overlap(a, write, t.lastReader, false, here, t.readerAt);
			}
			continue;
		}
		if (t.batch != batch) {
			t = {.address = a, .batch = batch};
			if (++used > kTouched / 2) {
				std::fprintf(stderr, "OVERLAP check: a batch touches too much memory for it\n");
				said.insert(0);
				now = Kind::None;
				return;
			}
		}
		if (t.writer >= 0 && t.writer != voice) {
			overlap(a, write, t.writer, true, here, t.writerAt);
		}
		else if (write && t.firstReader >= 0 && t.firstReader != voice) {
			overlap(a, write, t.firstReader, false, here, t.readerAt);
		}
		if (write) {
			t.writer = static_cast<int16_t>(voice);
			t.writerAt = here;
		}
		else {
			if (t.firstReader < 0) {
				t.firstReader = static_cast<int16_t>(voice);
			}
			t.lastReader = static_cast<int16_t>(voice);
			t.readerAt = here;
		}
	}
}
} // namespace

void beginBatch() {
	if (touched.empty()) {
		touched.resize(kTouched);
		findOwn();
	}
	batch++;
	used = 0;
	now = Kind::None;
}
void segment(Kind kind, int index, void const* sumAt, size_t sumBytes) {
	now = kind;
	voice = index;
	sum = {reinterpret_cast<uintptr_t>(sumAt), reinterpret_cast<uintptr_t>(sumAt) + sumBytes};
}
void endBatch() {
	now = Kind::None;
}
uint64_t overlaps() {
	return said.size();
}
uint64_t accesses() {
	return looked;
}
} // namespace voice_lanes::check

#define HERE __builtin_return_address(0)
#define ACCESS(bytes)                                                                                                   \
	extern "C" void __asan_load##bytes##_noabort(uintptr_t a) { voice_lanes::check::touch(a, bytes, false, HERE); }       \
	extern "C" void __asan_store##bytes##_noabort(uintptr_t a) { voice_lanes::check::touch(a, bytes, true, HERE); }
ACCESS(1)
ACCESS(2)
ACCESS(4)
ACCESS(8)
ACCESS(16)
extern "C" {
void __asan_loadN_noabort(uintptr_t a, size_t n) { voice_lanes::check::touch(a, n, false, HERE); }
void __asan_storeN_noabort(uintptr_t a, size_t n) { voice_lanes::check::touch(a, n, true, HERE); }
void __asan_handle_no_return() {}
void __asan_before_dynamic_init(void const*) {}
void __asan_after_dynamic_init() {}
void* __asan_memcpy(void* to, void const* from, size_t n) {
	voice_lanes::check::touch(reinterpret_cast<uintptr_t>(from), n, false, HERE);
	voice_lanes::check::touch(reinterpret_cast<uintptr_t>(to), n, true, HERE);
	return std::memcpy(to, from, n);
}
void* __asan_memmove(void* to, void const* from, size_t n) {
	voice_lanes::check::touch(reinterpret_cast<uintptr_t>(from), n, false, HERE);
	voice_lanes::check::touch(reinterpret_cast<uintptr_t>(to), n, true, HERE);
	return std::memmove(to, from, n);
}
void* __asan_memset(void* to, int value, size_t n) {
	voice_lanes::check::touch(reinterpret_cast<uintptr_t>(to), n, true, HERE);
	return std::memset(to, value, n);
}
}
