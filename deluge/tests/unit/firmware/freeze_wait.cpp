#include "freeze_wait.h"
#include "definitions_cxx.hpp"
#include "drivers/pic/pic.h"
#include "hid/button.h"
#include "host_realtime.h"
#include "host_stop.h"
#include "scheduler_api.h"
#include <chrono>
#include <cstdint>
#include <ctime>

extern "C" {
#include "drivers/uart/uart.h"
}

// deluge.cpp's, which it doesn't declare in a header: 0 once the buttons task has read a release's first byte
// (NEXT_PAD_OFF) and not yet its button, which it reads at its next run.
extern int32_t nextPadPressIsOn;

namespace freeze_wait {
namespace {
// The firmware's thread's only.
// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
bool on = false;
void (*tellWaiting)(bool) = nullptr;
double waited = 0;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

/// How often the PIC link is looked at: as often as the surface runner brings presses to it.
constexpr timespec kLookEvery{.tv_sec = 0, .tv_nsec = 5'000'000};

/// Reads what waits on the PIC link: whether a press of the select encoder was among it.
bool selectPressed(bool& nextIsRelease) {
	uint8_t byte = 0;
	while (uartGetChar(UART_ITEM_PIC, reinterpret_cast<char*>(&byte)) != 0) { // NOLINT
		if (byte == static_cast<uint8_t>(PIC::Response::NEXT_PAD_OFF)) {
			nextIsRelease = true;
			continue;
		}
		if (byte == deluge::hid::button::SELECT_ENC && !nextIsRelease) {
			return true;
		}
		nextIsRelease = false;
	}
	return false;
}
} // namespace

void enable(void (*onWait)(bool waiting)) {
	tellWaiting = onWait;
	on = true;
}

void disable() {
	on = false;
	tellWaiting = nullptr;
}

bool enabled() {
	return on;
}

bool untilSelectPress() {
	auto const began = std::chrono::steady_clock::now();
	if (tellWaiting != nullptr) {
		tellWaiting(true);
	}
	PIC::flush(); // what the firmware sent the panel before it froze
	// What was pressed before the freeze showed doesn't resume it. The rest of a release the buttons task has begun to
	// read is still one: upstream's wait takes it for a press.
	bool nextIsRelease = nextPadPressIsOn == 0;
	while (selectPressed(nextIsRelease)) {}
	bool pressed = false;
	while (!(pressed = selectPressed(nextIsRelease)) && !host_stop::requested()) {
		host_realtime::aboutToSleep();
		clock_nanosleep(CLOCK_MONOTONIC, 0, &kLookEvery, nullptr);
	}
	if (tellWaiting != nullptr) {
		tellWaiting(false);
	}
	waited += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
	nextPadPressIsOn = nextIsRelease ? 0 : USE_DEFAULT_VELOCITY; // the buttons task reads on from where this stopped
	// The scheduler plans by how long each task takes: the wait isn't the frozen task's doing.
	ignoreForStats();
	return pressed;
}

double secondsWaited() {
	return waited;
}

} // namespace freeze_wait
