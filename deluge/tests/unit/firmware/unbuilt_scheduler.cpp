<<<<<<< harness
// The firmware's task scheduler (OSLikeStuff/task_scheduler), for the profiles that don't build it (instrument,
// engine): they run the firmware's code directly, not as tasks. Each function has the firmware's signature and fails
// the test which calls it (unbuilt.h). The scheduler's clock is the host clock (host_system_clock.cpp).
=======
// The firmware's task scheduler (OSLikeStuff/task_scheduler), which the instrument tests don't build: they run the
// firmware's code directly, not as tasks. Each function has the firmware's signature and fails the test which calls
// it (unbuilt.h), except the clock, and scheduling a task to run once while a test collects those (OnceTasks).
>>>>>>> upstream e544c380685adef34a174eca2819447e463ff98d
#include "OSLikeStuff/scheduler_api.h"
#include "firmware_host.h"
#include "unbuilt.h"
#include <utility>

namespace {
firmware_host::OnceTasks* collecting = nullptr;
} // namespace

firmware_host::OnceTasks::OnceTasks() {
	collecting = this;
}
firmware_host::OnceTasks::~OnceTasks() {
	collecting = nullptr;
}
size_t firmware_host::OnceTasks::run() {
	const std::vector<TaskHandle> scheduled = std::exchange(tasks_, {});
	for (TaskHandle task : scheduled) {
		task();
	}
	return scheduled.size();
}

extern "C" {
void runTask(TaskID /*id*/) {
	unbuiltFirmware();
}
void yield(RunCondition /*until*/) {
	unbuiltFirmware();
}
int8_t addOnceTask(TaskHandle task, uint8_t /*priority*/, double /*timeToWait*/, const char* /*name*/,
                   ResourceID /*resources*/) {
	if (collecting == nullptr) {
		unbuiltFirmware();
	}
	collecting->add(task);
	return 0;
}
bool yieldWithTimeout(RunCondition /*until*/, double /*timeout*/) {
	unbuiltFirmware();
}
}
