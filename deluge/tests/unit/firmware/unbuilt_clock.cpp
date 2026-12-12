// The scheduler's clock for the instrument profile, which runs no audio engine and no scheduler: it doesn't run.
// Time stands still, so, e.g., encoder acceleration takes each turn as a slow one, and the MIDI output, which times
// what it sends, sends at the same moment each time. The scheduler's statistics fail the test which reaches them
// (unbuilt.h).
#include "OSLikeStuff/scheduler_api.h"
#include "unbuilt.h"

extern "C" {
void ignoreForStats() {
	unbuiltFirmware();
}
uint32_t getSystemTicks() {
	return 0;
}
double getSystemTime() {
	return 0;
}
}
