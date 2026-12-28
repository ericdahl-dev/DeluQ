// The firmware's task scheduler (OSLikeStuff/task_scheduler), for the profiles that don't build it (instrument,
// engine): they run the firmware's code directly, not as tasks. Each function has the firmware's signature and fails
// the test which calls it (unbuilt.h). The scheduler's clock is the host clock (host_system_clock.cpp).
#include "OSLikeStuff/scheduler_api.h"
#include "unbuilt.h"

extern "C" {
<<<<<<< harness
=======
void ignoreForStats() {
	unbuiltFirmware();
}
// The scheduler's clock, which doesn't run: time stands still, so, e.g., encoder acceleration takes each turn as a
// slow one, and the MIDI output, which times what it sends, sends at the same moment each time.
uint32_t getSystemTicks() {
	return 0;
}
double getSystemTime() {
	return 0;
}
int8_t addOnceTask(TaskHandle /*task*/, uint8_t /*priority*/, double /*timeToWait*/, const char* /*name*/,
                   ResourceID /*resources*/) {
	unbuiltFirmware();
}
>>>>>>> upstream b0177f8eaa350a99372fd0e052f037fe9a643301
void runTask(TaskID /*id*/) {
	unbuiltFirmware();
}
void yield(RunCondition /*until*/) {
	unbuiltFirmware();
}
int8_t addOnceTask(TaskHandle /*task*/, uint8_t /*priority*/, double /*timeToWait*/, const char* /*name*/,
                   ResourceID /*resources*/) {
	unbuiltFirmware();
}
bool yieldWithTimeout(RunCondition /*until*/, double /*timeout*/) {
	unbuiltFirmware();
}
}
