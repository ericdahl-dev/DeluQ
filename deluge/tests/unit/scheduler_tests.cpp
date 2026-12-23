#include "CppUTest/TestHarness.h"
#include "CppUTestExt/MockSupport.h"
#include "OSLikeStuff/task_scheduler/task_scheduler.cpp"
#include "OSLikeStuff/task_scheduler/task_scheduler_c_api.cpp"
#include "cstdint"
#include "mocks/timer_mocks.h"
#include <iostream>
#include <print>
#include <stdlib.h>
#include <vector>
#ifdef _WIN32
#include <Windows.h>
#else
#include <unistd.h>
#endif

uint8_t currentlyAccessingCard = false;
uint32_t usbLock = false;
bool sdRoutineLock = false;
namespace {

struct SelfRemoving {
	int timesCalled{0};
	TaskID id{-1};
	void runFiveTimes() {
		mock().actualCall("runFiveTimes");
		timesCalled += 1;
		passMockTime(0.001);
		if (timesCalled >= 5) {
			removeTask(id);
		}
	}
};

void sleep_50ns() {
	mock().actualCall("sleep_50ns");
	uint32_t now = getTimerValue(0);
	passMockTime(0.00005);
}
void sleep_20ns() {
	mock().actualCall("sleep_20ns");
	uint32_t now = getTimerValue(0);
	passMockTime(0.00002);
}
void sleep_2ms() {
	mock().actualCall("sleep_2ms");
	uint32_t now = getTimerValue(0);
	passMockTime(0.002);
}

Time started;
void yield_2ms() {
	mock().actualCall("yield_2ms");
	started = getTimerValueSeconds(0);
	yield([]() { return getTimerValueSeconds(0) > started + Time(0.002); });
}

void yield_2ms_with_lock() {
	mock().actualCall("yield_2ms");
	started = getTimerValueSeconds(0);
	usbLock = true;
	yield([]() { return getTimerValueSeconds(0) > started + Time(0.002); });
	usbLock = false;
}

TEST_GROUP(Scheduler){

    void setup(){taskManager = TaskManager();
sdRoutineLock = false;
currentlyAccessingCard = false;
} // namespace

// These are globals the ResourceChecker reads. Reset them here as well as in setup(), so that a test which fails
// part-way through while holding one can't leave it locked and silently starve every later resource-gated task.
void teardown() {
	sdRoutineLock = false;
	currentlyAccessingCard = false;
}
}
;

TEST(Scheduler, schedule) {

	mock().clear();
	mock().expectNCalls(0.01 / 0.001, "sleep_50ns");
	addRepeatingTask(sleep_50ns, 0, 0.001, 0.001, 0.001, "sleep_50ns", RESOURCE_NONE);
	// run the scheduler for just under 10ms, calling the function to sleep 50ns every 1ms
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, remove) {
	static SelfRemoving selfRemoving;

	TaskID id = addRepeatingTask([]() { selfRemoving.runFiveTimes(); }, 0, 0.001, 0.001, 0.001, "run five times",
	                             RESOURCE_NONE);
	selfRemoving.id = id;
	mock().clear();
	mock().expectNCalls(5, "runFiveTimes");

	// run the scheduler for just under 10ms, calling the function to sleep 50ns every 1ms
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, scheduleOnce) {
	mock().clear();
	// will be called one less time due to the time the sleep takes not being zero
	mock().expectNCalls(1, "sleep_50ns");
	addOnceTask(sleep_50ns, 0, 0.001, "sleep 50ns", RESOURCE_NONE);
	// run the scheduler for just under 10ms, calling the function to sleep 50ns every 1ms
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, scheduleConditional) {
	mock().clear();
	mock().expectNCalls(1, "sleep_50ns");
	// will load as blocked but immediately pass condition
	addConditionalTask(sleep_50ns, 0, []() { return true; }, "sleep 50ns", RESOURCE_NONE);
	// run the scheduler for just under 10ms, calling the function to sleep 50ns every 1ms
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, scheduleConditionalDoesntRun) {
	mock().clear();
	mock().expectNCalls(0, "sleep_50ns");
	// will load as blocked but immediately pass condition
	addConditionalTask(sleep_50ns, 0, []() { return false; }, "sleep 50ns", RESOURCE_NONE);
	// run the scheduler for just under 10ms, calling the function to sleep 50ns every 1ms
	taskManager.start(0.0095);
	mock().checkExpectations();
};

// The SD card busy-wait yields to the scheduler, so any task holding an SD resource must stay unrunnable for as long
// as that resource is locked. AudioRecorder::slowRoutine() depends on this: it frees the SampleRecorder, and doing so
// from inside the card routine leaves SampleRecorder::cardRoutine() running on freed memory.
TEST(Scheduler, sdRoutineLockBlocksSdRoutineTask) {
	mock().clear();
	mock().expectNCalls(0, "sleep_50ns");
	sdRoutineLock = true;
	addRepeatingTask(sleep_50ns, 0, 0.001, 0.001, 0.001, "sd routine task", RESOURCE_SD_ROUTINE);
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, cardAccessBlocksSdTask) {
	mock().clear();
	mock().expectNCalls(0, "sleep_50ns");
	currentlyAccessingCard = true;
	addRepeatingTask(sleep_50ns, 0, 0.001, 0.001, 0.001, "sd task", RESOURCE_SD);
	taskManager.start(0.0095);
	mock().checkExpectations();
};

// ...and the blocking above is real, not just a task that never runs: with the resources free it runs every period.
TEST(Scheduler, sdTaskRunsOnceResourcesUnlocked) {
	mock().clear();
	mock().expectNCalls(0.01 / 0.001, "sleep_50ns");
	addRepeatingTask(sleep_50ns, 0, 0.001, 0.001, 0.001, "sd task", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, backOffTime) {
	mock().clear();
	mock().expectNCalls(10, "sleep_50ns");
	addRepeatingTask(sleep_50ns, 1, 0.01, 0.001, 1.0, "sleep_50ns", RESOURCE_NONE);
	// run the scheduler for 100ms, calling the function to sleep 50ns every 10ms
	taskManager.start(0.1);
	mock().checkExpectations();
};

TEST(Scheduler, scheduleOnceWithRepeating) {
	mock().clear();
	// loses 1 call while sleep_2ms is running
	mock().expectNCalls(0.01 / 0.001 - 2, "sleep_50ns");
	mock().expectNCalls(1, "sleep_2ms");
	// every 1ms sleep for 50ns and 10ns
	addRepeatingTask(sleep_50ns, 10, 0.001, 0.001, 0.001, "sleep_50ns", RESOURCE_NONE);
	addOnceTask(sleep_2ms, 11, 0, "sleep 2ms", RESOURCE_NONE);
	// run the scheduler for 10ms
	taskManager.start(0.01);
	mock().checkExpectations();
};

TEST(Scheduler, yield) {
	mock().clear();
	mock().expectNCalls(0.01 / 0.001, "sleep_50ns");
	mock().expectNCalls(1, "yield_2ms");
	// every 1ms sleep for 50ns and 10ns
	addRepeatingTask(sleep_50ns, 10, 0.001, 0.001, 0.001, "sleep_50ns", RESOURCE_NONE);
	addOnceTask(yield_2ms, 2, 0, "sleep 2ms", RESOURCE_NONE);
	// run the scheduler for 10ms
	taskManager.start(0.01);
	mock().checkExpectations();
};

TEST(Scheduler, removeWithPriZero) {
	mock().clear();
	mock().expectNCalls((0.01 - 0.002) / 0.001, "sleep_50ns");
	mock().expectNCalls(2, "sleep_2ms");
	// every 1ms sleep for 50ns and 10ns
	addRepeatingTask(sleep_50ns, 10, 0.001, 0.001, 0.001, "sleep 50ns", RESOURCE_NONE);
	addRepeatingTask([]() { passMockTime(0.00001); }, 0, 0.001, 0.001, 0.001, "mock time", RESOURCE_NONE);
	addOnceTask(sleep_2ms, 11, 0.002, "sleep 2 ms", RESOURCE_NONE);
	addRepeatingTask([]() { passMockTime(0.00003); }, 0, 0.001, 0.001, 0.001, "mock time", RESOURCE_NONE);
	addOnceTask(sleep_2ms, 11, 0.009, "sleep 2ms", RESOURCE_NONE);
	// run the scheduler for 10ms
	taskManager.start(0.01);
	mock().checkExpectations();
};

/// Schedules more than kMaxTask tasks, checks on kMaxTask tasks run
TEST(Scheduler, tooManyTasks) {
	mock().clear();
	// will actually register kMaxTasks tasks, after that they're ignored
	mock().expectNCalls(kMaxTasks, "sleep_50ns");
	// more than allowed
	for (int i = 0; i <= kMaxTasks + 10; i++) {
		addOnceTask(sleep_50ns, 0, 0.001, "sleep 50ns", RESOURCE_NONE);
	}

	// run the scheduler for 10ms
	taskManager.start(0.01);

	mock().checkExpectations();
};
int numCalls = 0;
void reAdd50() {
	mock().actualCall("reAdd50");

	passMockTime(0.00002);
	numCalls += 1;
	if (numCalls < 50) {
		TaskID id = addOnceTask(reAdd50, 0, 0, "reAdd 50", RESOURCE_NONE);
	}
};
/// dynamically schedules more than kMaxTask tasks while remaining under kMaxTasks at all times
TEST(Scheduler, moreThanMaxTotal) {
	numCalls = 0;
	mock().clear();
	mock().expectNCalls(50, "reAdd50");
	addOnceTask(reAdd50, 0, 0, "reAdd50", RESOURCE_NONE);
	taskManager.start(0.01);
	mock().checkExpectations();
}

TEST(Scheduler, scheduleMultiple) {
	mock().clear();
	mock().expectNCalls(0.01 / 0.001 - 1, "sleep_50ns");
	mock().expectNCalls(0.01 / 0.001 - 1, "sleep_20ns");
	mock().expectNCalls(1, "sleep_2ms");
	// every 1ms sleep for 50ns and 10ns
	addRepeatingTask(sleep_50ns, 10, 0.001, 0.001, 0.001, "sleep 50ns", RESOURCE_NONE);
	addRepeatingTask(sleep_20ns, 0, 0.001, 0.001, 0.001, "sleep 20ns", RESOURCE_NONE);
	addOnceTask(sleep_2ms, 11, 0.0094, "sleep 2ms", RESOURCE_NONE);
	// run the scheduler for 10ms
	taskManager.start(0.0095);
	mock().checkExpectations();
};

TEST(Scheduler, overSchedule) {
	mock().clear();

	// will take one call to get duration, second call at its maximum time between calls
	mock().expectNCalls(2, "sleep_2ms");
	// will be missing 4ms from the two sleeps
	mock().expectNCalls(0.006 / 0.001 + 1, "sleep_50ns");
	mock().expectNCalls(0.006 / 0.001 + 1, "sleep_20ns");

	// every 1ms sleep for 50ns and 10ns
	auto fiftynshandle = addRepeatingTask(sleep_50ns, 10, 0.001, 0.001, 0.001, "sleep 50ns", RESOURCE_NONE);
	auto tennshandle = addRepeatingTask(sleep_20ns, 0, 0.001, 0.001, 0.001, "sleep 20ns", RESOURCE_NONE);
	auto twomsHandle = addRepeatingTask(sleep_2ms, 100, 0.001, 0.002, 0.005, "sleep 2ms", RESOURCE_NONE);
	// run the scheduler for 10ms
	taskManager.start(0.01);
	mock().checkExpectations();
};
TEST(Scheduler, yield_with_lock) {
	mock().clear();
	// will be locked out by the usb lock
	mock().expectNCalls(0, "sleep_50ns");
	mock().expectNCalls(1, "yield_2ms");
	// every 1ms sleep for 50ns and 10ns
	addRepeatingTask(sleep_50ns, 10, 0.0001, 0.0001, 0.0001, "sleep_50ns", RESOURCE_USB);

	addOnceTask(yield_2ms_with_lock, 2, 0, "sleep 2ms", RESOURCE_USB);
	// run the scheduler for 2ms
	taskManager.start(0.002);
	mock().checkExpectations();
};
} // namespace

// DeluQ patch 0006: the scheduler's idle hook (TaskManager::idleHook). A host that has other threads to give the CPU
// to (the Linux host's ALSA player, its surface runner) sets it; with nothing due, the scheduler then calls it with how
// long until the next task is due, or until the highest-priority task's back-off is over, instead of spinning. That
// task still runs again whenever nothing else is due, as upstream's does (the audio routine tops the codec's ring up
// so), but only once its back-off is over, and the hook has the time between.
namespace idle_hook {
int taskCalls = 0;
int hookCalls = 0;
double idled = 0;     ///< All the hook's waits added up, in seconds
double longestWait = 0; ///< The hook's longest wait, in seconds
/// The longest gap between two calls of each task, in seconds: a wait that ran past a task's due time shows here.
double lastCall[3]{-1, -1, -1};
double longestGap[3]{0, 0, 0};
void called(int which) {
	double const now = double(taskManager.getSecondsFromStart());
	if (lastCall[which] >= 0) {
		longestGap[which] = std::max(longestGap[which], now - lastCall[which]);
	}
	lastCall[which] = now;
}
void task() {
	mock().actualCall("idle_hook_task");
	taskCalls++;
	called(0);
	passMockTime(0.00005);
}
void fast() {
	mock().actualCall("idle_hook_fast");
	called(0);
	passMockTime(0.00002);
}
/// As task(), timed apart from fast() and slow()
void rerun() {
	mock().actualCall("idle_hook_rerun");
	taskCalls++;
	called(2);
	passMockTime(0.00005);
}
void slow() {
	mock().actualCall("idle_hook_slow");
	called(1);
	passMockTime(0.00003);
}
/// Waits as a host would: the mock clock moves on by the whole wait.
void hook(double secondsUntilDue) {
	hookCalls++;
	CHECK(secondsUntilDue >= 0);
	idled += secondsUntilDue;
	longestWait = std::max(longestWait, secondsUntilDue);
	passMockTime(secondsUntilDue);
}
void reset() {
	taskCalls = 0;
	hookCalls = 0;
	idled = 0;
	longestWait = 0;
	lastCall[0] = lastCall[1] = lastCall[2] = -1;
	longestGap[0] = longestGap[1] = longestGap[2] = 0;
}
} // namespace idle_hook

// With the hook set and nothing else due, the highest-priority task (0.05 ms a run) runs again as soon as its back-off
// (0.1 ms) is over, as upstream runs it, not only at its 1 ms target: the audio routine tops the codec's ring up so.
// The hook has each back-off: it waits no longer than the back-off, and spends about two thirds of the 9.5 ms waiting.
TEST(Scheduler, withTheIdleHookTheHighestPriorityTaskRunsAgainOnceItsBackOffIsOver) {
	mock().clear();
	idle_hook::reset();
	mock().ignoreOtherCalls();
	addRepeatingTask(idle_hook::task, 0, 0.0001, 0.001, 0.002, "idle hook task", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.start(0.0095);
	CHECK(idle_hook::taskCalls > 50);
	CHECK(idle_hook::longestGap[0] < 0.0001 + 0.00005 + 0.00001);
	CHECK(idle_hook::longestWait < 0.0001 + 0.00001);
	CHECK(idle_hook::idled > 0.006);
};

// ...and while it reruns so, a lower task due every 0.7 ms still keeps its cadence: the reruns happen only when nothing
// else is due, as upstream's do.
TEST(Scheduler, withTheIdleHookTheHighestPriorityTasksRerunsDontHoldOffALowerOne) {
	mock().clear();
	idle_hook::reset();
	mock().ignoreOtherCalls();
	addRepeatingTask(idle_hook::rerun, 0, 0.0001, 0.001, 0.002, "rerun", RESOURCE_NONE);
	addRepeatingTask(idle_hook::fast, 5, 0.0001, 0.0007, 0.0014, "fast", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.start(0.0095);
	CHECK(idle_hook::taskCalls > 40);
	CHECK(idle_hook::longestGap[2] < 0.0001 + 0.00005 + 0.00002 + 0.00001);
	CHECK(idle_hook::longestGap[0] < 0.0007 + 0.00005);
};

// Without the hook the scheduler is upstream's: with nothing due it runs the highest-priority task again, as soon as
// its back-off allows (every 0.1 ms here), many times more than its 1 ms target.
TEST(Scheduler, withoutTheIdleHookTheHighestPriorityTaskRunsAgainWhileIdle) {
	mock().clear();
	idle_hook::reset();
	mock().ignoreOtherCalls();
	addRepeatingTask(idle_hook::task, 0, 0.0001, 0.001, 0.002, "idle hook task", RESOURCE_NONE);
	taskManager.start(0.0095);
	CHECK(idle_hook::taskCalls > 50);
	CHECK_EQUAL(0, idle_hook::hookCalls);
};

// The hook's wait ends no later than the next task is due: with two tasks on different cadences (0.7 ms and 1.3 ms,
// each backing off as long, so the higher one isn't run again sooner on idle), each keeps its cadence (no gap between
// two of its calls is longer than its target and a little), while the hook still has most of the time.
TEST(Scheduler, idleHookWaitEndsNoLaterThanTheNextTaskIsDue) {
	mock().clear();
	idle_hook::reset();
	// 9.5 ms at 0.7 ms and at 1.3 ms: 14 and 8 calls, the first at once
	mock().expectNCalls(14, "idle_hook_fast");
	mock().expectNCalls(8, "idle_hook_slow");
	addRepeatingTask(idle_hook::fast, 1, 0.0007, 0.0007, 0.0014, "fast", RESOURCE_NONE);
	addRepeatingTask(idle_hook::slow, 2, 0.0013, 0.0013, 0.0026, "slow", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.start(0.0095);
	mock().checkExpectations();
	CHECK(idle_hook::longestGap[0] < 0.0007 + 0.00005);
	CHECK(idle_hook::longestGap[1] < 0.0013 + 0.00005);
	CHECK(idle_hook::idled > 0.008);
};

// The hook's wait never runs past the scheduler's own end time (start(duration)), so the host's slices end on time.
TEST(Scheduler, idleHookWaitEndsNoLaterThanTheSchedulersEndTime) {
	mock().clear();
	idle_hook::reset();
	mock().ignoreOtherCalls();
	addRepeatingTask(idle_hook::task, 0, 0.010, 0.010, 0.020, "idle hook task", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	double const began = double(taskManager.getSecondsFromStart());
	taskManager.start(0.0035);
	double const ended = double(taskManager.getSecondsFromStart());
	CHECK(ended - began < 0.0036);
	CHECK(idle_hook::idled > 0.003);
};

namespace idle_hook {
void nothingToDo() {
	mock().actualCall("idle_hook_nothing_to_do");
	taskCalls++;
	ignoreForStats(); // as the audio routine does when the DMA hasn't moved on enough for a render
	passMockTime(0.00001);
}
} // namespace idle_hook

// A task that found nothing to do (it called ignoreForStats(), as the audio routine does when there's too little to
// render) is not due again at once: with the hook set it waits out its back-off (1 ms here) like any other run, and the
// scheduler idles meanwhile. Upstream runs it again straight away, polling, which kept the host's thread busy.
TEST(Scheduler, withTheIdleHookATaskThatFoundNothingToDoWaitsOutItsBackOff) {
	mock().clear();
	idle_hook::reset();
	mock().expectNCalls(10, "idle_hook_nothing_to_do");
	addRepeatingTask(idle_hook::nothingToDo, 0, 0.001, 0.002, 0.004, "nothing to do", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.start(0.0095);
	mock().checkExpectations();
	CHECK(idle_hook::idled > 0.008);
};

// ...and while it waits out that back-off, the tasks below it still run on time: its wait doesn't leave it looking
// overdue (upstream's latest call time, left from its last real run), which would hold every other task off.
TEST(Scheduler, withTheIdleHookATaskThatFoundNothingToDoDoesntHoldOffTheOthers) {
	mock().clear();
	idle_hook::reset();
	mock().expectNCalls(10, "idle_hook_nothing_to_do");
	mock().expectNCalls(14, "idle_hook_fast");
	addRepeatingTask(idle_hook::nothingToDo, 0, 0.001, 0.002, 0.004, "nothing to do", RESOURCE_NONE);
	addRepeatingTask(idle_hook::fast, 5, 0.0001, 0.0007, 0.0014, "fast", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.start(0.0095);
	mock().checkExpectations();
	CHECK(idle_hook::longestGap[0] < 0.0007 + 0.00005);
};

// The scheduler's clock counts the OS timer's ticks exactly, across the 32-bit timer's wrap (about every 129 s at
// 33.33 MHz) too: each tick the timer moves on is one tick of getSecondsFromStart(), none lost to a conversion through
// seconds and back, none to a wrap counted one tick short (engine patch 0011).
TEST(Scheduler, theClockCountsEveryTickAcrossTheTimersWrap) {
	(void)taskManager.getSecondsFromStart(); // starts the clock
	setTimerValue(0, UINT32_MAX - 15);
	dTime const before = dTime(taskManager.getSecondsFromStart());
	setTimerValue(0, 16); // 32 ticks on, past the wrap
	dTime const after = dTime(taskManager.getSecondsFromStart());
	CHECK_EQUAL(32, after - before);
};

TEST(Scheduler, theClockCountsEveryTickWithoutAWrap) {
	(void)taskManager.getSecondsFromStart();
	for (uint32_t at = 1000; at < 1000 + 3 * 1000; at += 3) {
		setTimerValue(0, at);
		dTime const before = dTime(taskManager.getSecondsFromStart());
		setTimerValue(0, at + 1);
		dTime const after = dTime(taskManager.getSecondsFromStart());
		CHECK_EQUAL(1, after - before);
	}
};

// DeluQ patch 0012: the scheduler's poll floor (TaskManager::pollFloor). Upstream polls some tasks far more often than
// their work needs (the cluster loader every 0.1 ms, SysEx every 0.2 ms, the ui routine's back-off 0.1 ms), which on the
// Deluge costs nothing, the CPU being free, but on the UNO Q is most of the scheduler's passes. A host sets the floor;
// every task but the highest-priority one then runs as if registered with no interval shorter than it. Zero, the
// default, is upstream's scheduler.
namespace poll_floor {
struct Call {
	int which;
	double at;
	bool operator==(Call const&) const = default;
};
std::vector<Call> calls;
double lastCall[3]{-1, -1, -1};
double shortestGap[3]{1, 1, 1};
double longestGap[3]{0, 0, 0};
int count[3]{0, 0, 0};
void called(int which) {
	double const now = double(taskManager.getSecondsFromStart());
	if (lastCall[which] >= 0) {
		shortestGap[which] = std::min(shortestGap[which], now - lastCall[which]);
		longestGap[which] = std::max(longestGap[which], now - lastCall[which]);
	}
	lastCall[which] = now;
	count[which]++;
	calls.push_back({which, now});
}
void top() {
	called(0);
	passMockTime(0.00005);
}
void poller() {
	called(1);
	passMockTime(0.00002);
}
void other() {
	called(2);
	passMockTime(0.00003);
}
void pollerWithNothingToDo() {
	called(1);
	ignoreForStats(); // as a poll that found nothing does
	passMockTime(0.00001);
}
void reset() {
	calls.clear();
	for (int i = 0; i < 3; i++) {
		lastCall[i] = -1;
		shortestGap[i] = 1;
		longestGap[i] = 0;
		count[i] = 0;
	}
}
} // namespace poll_floor

// A task registered to poll every 0.1 ms, below a highest-priority one, runs no more often than the 0.5 ms floor, and
// still every 0.5 ms and a little (the highest-priority task's runs fall between): 17 to 20 times in 9.5 ms, against
// over 40 without the floor. The floor is set after the tasks are registered, as the host sets it.
TEST(Scheduler, aPollingTaskRunsNoMoreOftenThanThePollFloor) {
	mock().clear();
	mock().ignoreOtherCalls();
	idle_hook::reset();
	poll_floor::reset();
	addRepeatingTask(poll_floor::top, 0, 0.0001, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poll_floor::poller, 5, 0.0001, 0.0001, 0.0002, "poller", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(0.0005);
	taskManager.start(0.0095);
	CHECK(poll_floor::shortestGap[1] >= 0.0005);
	CHECK(poll_floor::longestGap[1] < 0.0005 + 0.00006);
	CHECK(poll_floor::count[1] >= 17);
	CHECK(poll_floor::count[1] <= 20);
};

// ...without the floor, the same task polls every 0.1 ms or so: the floor is what holds it back.
TEST(Scheduler, withoutAPollFloorAPollingTaskPollsAtItsOwnInterval) {
	mock().clear();
	mock().ignoreOtherCalls();
	idle_hook::reset();
	poll_floor::reset();
	addRepeatingTask(poll_floor::top, 0, 0.0001, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poll_floor::poller, 5, 0.0001, 0.0001, 0.0002, "poller", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.start(0.0095);
	CHECK(poll_floor::count[1] > 40);
};

// The highest-priority task (the audio routine, which tops the codec's ring up) keeps its own back-off: with the floor
// set it still runs again 0.1 ms after each run when nothing else is due, as in patch 0006's tests.
TEST(Scheduler, thePollFloorLeavesTheHighestPriorityTaskAlone) {
	mock().clear();
	mock().ignoreOtherCalls();
	idle_hook::reset();
	poll_floor::reset();
	addRepeatingTask(poll_floor::top, 0, 0.0001, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poll_floor::poller, 5, 0.0001, 0.0001, 0.0002, "poller", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(0.0005);
	taskManager.start(0.0095);
	CHECK(poll_floor::count[0] > 40);
	CHECK(poll_floor::longestGap[0] < 0.0001 + 0.00005 + 0.00002 + 0.00001);
};

// A poll that found nothing to do (ignoreForStats()) waits out the floor as well, not only its own shorter back-off.
TEST(Scheduler, aPollThatFoundNothingToDoWaitsOutThePollFloor) {
	mock().clear();
	mock().ignoreOtherCalls();
	idle_hook::reset();
	poll_floor::reset();
	addRepeatingTask(poll_floor::top, 0, 0.0001, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poll_floor::pollerWithNothingToDo, 5, 0.0001, 0.0001, 0.0002, "poller", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(0.0005);
	taskManager.start(0.0095);
	CHECK(poll_floor::shortestGap[1] >= 0.0005);
	CHECK(poll_floor::longestGap[1] < 0.0005 + 0.00006);
};

namespace poll_floor {
/// Three tasks whose intervals are all at or above 0.5 ms, run for 9.5 ms with the given floor: every call, in order.
std::vector<Call> runAtOrAboveTheFloor(double floor) {
	taskManager = TaskManager();
	idle_hook::reset();
	reset();
	addRepeatingTask(top, 0, 0.0005, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poller, 1, 0.0005, 0.0005, 0.001, "half ms", RESOURCE_NONE);
	addRepeatingTask(other, 5, 0.0007, 0.0013, 0.0026, "slower", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(floor);
	taskManager.start(0.0095);
	return calls;
}
} // namespace poll_floor

// Tasks that already poll no faster than the floor run exactly as without it: the same calls, at the same times.
TEST(Scheduler, thePollFloorLeavesTasksAtOrAboveItAlone) {
	mock().clear();
	mock().ignoreOtherCalls();
	std::vector<poll_floor::Call> const without = poll_floor::runAtOrAboveTheFloor(0);
	std::vector<poll_floor::Call> const with = poll_floor::runAtOrAboveTheFloor(0.0005);
	CHECK(without.size() > 30);
	CHECK_EQUAL(without.size(), with.size());
	CHECK(without == with);
};

// A boosted task (boostTask(): upstream's midi routine while SysEx comes in) keeps its boost: it polls faster than the
// floor, as upstream has it.
TEST(Scheduler, aBoostedTaskKeepsItsBoostUnderThePollFloor) {
	mock().clear();
	mock().ignoreOtherCalls();
	idle_hook::reset();
	poll_floor::reset();
	addRepeatingTask(poll_floor::top, 0, 0.001, 0.001, 0.002, "top", RESOURCE_NONE);
	TaskID const boosted = addRepeatingTask(poll_floor::poller, 5, 0.001, 0.001, 0.002, "boosted", RESOURCE_NONE);
	boostTask(boosted);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(0.0005);
	taskManager.start(0.0095);
	CHECK(poll_floor::shortestGap[1] < 0.0005);
	CHECK(poll_floor::count[1] > 40);
};

namespace poll_floor {
/// A highest-priority task and one below it with the given schedule, run for 9.5 ms with the given floor: every call.
std::vector<Call> runPoller(double backOff, double target, double maxInterval, double floor) {
	taskManager = TaskManager();
	idle_hook::reset();
	reset();
	addRepeatingTask(top, 0, 0.0001, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poller, 5, backOff, target, maxInterval, "poller", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(floor);
	taskManager.start(0.0095);
	return calls;
}
int yieldDepth = 0;
double yieldedAt = 0;
/// Yields for 2 ms on its outer call, as a card busy-wait does; the scheduler may call it again meanwhile.
void yielder() {
	called(1);
	passMockTime(0.00002);
	if (yieldDepth == 0) {
		yieldDepth++;
		yieldedAt = double(taskManager.getSecondsFromStart());
		yield([]() { return double(taskManager.getSecondsFromStart()) > yieldedAt + 0.002; });
		yieldDepth--;
	}
}
} // namespace poll_floor

// A task registered below the floor runs exactly as if registered at it: a 0.1/0.1/0.2 ms poller under a 0.5 ms floor
// makes the same calls, at the same times, as a 0.5/0.5/0.5 ms one without a floor.
TEST(Scheduler, underThePollFloorATaskRunsAsIfRegisteredAtTheFloor) {
	mock().clear();
	mock().ignoreOtherCalls();
	std::vector<poll_floor::Call> const floored = poll_floor::runPoller(0.0001, 0.0001, 0.0002, 0.0005);
	std::vector<poll_floor::Call> const atTheFloor = poll_floor::runPoller(0.0005, 0.0005, 0.0005, 0);
	CHECK(floored.size() > 30);
	CHECK_EQUAL(atTheFloor.size(), floored.size());
	CHECK(atTheFloor == floored);
};

// A task that yields (as the card's busy-waits do) is held to the floor while it yields, too: the scheduler calls it
// again meanwhile no sooner than the floor after it yielded, its next call times being set in yield().
TEST(Scheduler, aTaskThatYieldsWaitsOutThePollFloor) {
	mock().clear();
	mock().ignoreOtherCalls();
	idle_hook::reset();
	poll_floor::reset();
	poll_floor::yieldDepth = 0;
	addRepeatingTask(poll_floor::top, 0, 0.0001, 0.001, 0.002, "top", RESOURCE_NONE);
	addRepeatingTask(poll_floor::yielder, 5, 0.0001, 0.0001, 0.0002, "yielder", RESOURCE_NONE);
	taskManager.idleHook = idle_hook::hook;
	taskManager.pollFloor = Time(0.0005);
	taskManager.start(0.0095);
	CHECK(poll_floor::count[1] >= 10);
	CHECK(poll_floor::shortestGap[1] >= 0.0005);
	CHECK_EQUAL(0, poll_floor::yieldDepth);
};
