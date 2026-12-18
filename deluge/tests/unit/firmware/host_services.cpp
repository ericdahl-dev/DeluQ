// What every host profile gives the firmware of its own (the common host library): the C entry to the parameter tests'
// allocator, the firmware's printf's output, what start-up sets before anything runs, and the failure a stand-in for
// unbuilt firmware reports (unbuilt.h), and whether a USB host has started a multitrack session (firmware_host.h). The
// display the tests read is test_display.cpp's.
#include "firmware_host.h"
#include "host_failure.h"
#include "memory/general_memory_allocator.h"
#include "model/settings/runtime_feature_settings.h"
#include "storage/flash_storage.h"
#include "unbuilt.h"
#include "util/functions.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace firmware_host {
void startAsTheFirmwareDoes(); // leak_checks.h declares it for the runners

FailureHook failureHook = nullptr;

void fail(char const* message) {
	std::fputs(message, stderr);
	std::fputc('\n', stderr);
	std::fflush(stderr);
	if (failureHook != nullptr) {
		failureHook(message);
	}
	std::abort();
}
} // namespace firmware_host

// A firmware function which isn't built was called (unbuilt.h): the test, or the program, reached code that isn't
// there.
void unbuiltFirmware(std::source_location caller) {
	std::string const message = std::string("Unbuilt firmware function called: ") + caller.function_name();
	firmware_host::fail(message.c_str());
}

// The firmware's allocator isn't built: the parameter tests' one stands in for it (../parameters/mocks/memory.cpp),
// and this is the C entry to it.
extern "C" void* delugeAlloc(unsigned int requiredSize, bool mayUseOnChipRam) {
	return GeneralMemoryAllocator::get().alloc(requiredSize, mayUseOnChipRam, false, nullptr);
}

void firmware_host::startAsTheFirmwareDoes() {
	functionsInit();
	FlashStorage::resetSettings();
	runtimeFeatureSettings.init();
}

// The firmware's printf (lib/printf.c) writes each character through putchar_; the host's is its standard output.
extern "C" void putchar_(char c) {
	std::putchar(c);
}
// No USB host is connected, so none has started a multitrack session, unless a test says so.
bool& firmware_host::usbMultitrackSession() {
	static bool multitrack = false;
	return multitrack;
}
