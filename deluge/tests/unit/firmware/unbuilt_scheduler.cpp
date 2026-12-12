// The firmware's task scheduler (OSLikeStuff/task_scheduler), for the profiles that don't build it (instrument,
// engine): they run the firmware's code directly, not as tasks. Each function has the firmware's signature and fails
// the test which calls it (unbuilt.h). The scheduler's clock is the profile's (unbuilt_clock.cpp,
// host_system_clock.cpp).
#include "OSLikeStuff/scheduler_api.h"
#include "unbuilt.h"

extern "C" {
void runTask(TaskID /*id*/) {
	unbuiltFirmware();
}
void yield(RunCondition /*until*/) {
	unbuiltFirmware();
}
bool yieldWithTimeout(RunCondition /*until*/, double /*timeout*/) {
	unbuiltFirmware();
}
}
