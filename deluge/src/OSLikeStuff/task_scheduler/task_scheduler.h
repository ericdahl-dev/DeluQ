//
// Created by Mark Adams on 2024-12-05.
//

#ifndef DELUGE_TASK_SCHEDULER_H
#define DELUGE_TASK_SCHEDULER_H
#include "OSLikeStuff/scheduler_api.h"
#include "OSLikeStuff/task_scheduler/task.h"
#include <array>

struct SortedTask {
	uint8_t priority = UINT8_MAX;
	TaskID task = -1;
	// priorities are descending, so this puts low pri tasks first
	bool operator<(const SortedTask& another) const { return priority > another.priority; }
};
// currently 14 are in use
constexpr int kMaxTasks = 25;
/// internal only to the task scheduler, hence all public. External interaction to use the api
struct TaskManager {

	void start(Time duration = 0);
	void removeTask(TaskID id);
	void boostTask(TaskID id);
	void runTask(TaskID id);
	void runHighestPriTask();
	TaskID chooseBestTask(Time deadline);
	TaskID addRepeatingTask(TaskHandle task, TaskSchedule schedule, const char* name, ResourceChecker resources);

	TaskID addOnceTask(TaskHandle task, uint8_t priority, Time timeToWait, const char* name, ResourceChecker resources);
	TaskID addConditionalTask(TaskHandle task, uint8_t priority, RunCondition condition, const char* name,
	                          ResourceChecker resources);

	void createSortedList();
	TaskID insertTaskToList(Task task);
	void printStats();
	bool checkConditionalTasks();
	bool yield(RunCondition until, Time timeout = 0, bool returnOnIdle = false);
	Time getSecondsFromStart();

	void ignoreForStats();
	void setNextRunTimeforCurrentTask(Time seconds);
	void unblockTask(TaskID id);
	void blockTask(TaskID task);

	[[nodiscard]] Time getAverageRunTimeForCurrentTask() const;
	[[nodiscard]] Time getAverageRunTimeForTask(TaskID id) const;

	// DeluQ patch 0006 begin: an idle hook for a host with other threads to give the CPU to
	/// With nothing due, start() runs the highest-priority task again, as upstream does, once its back-off is over; until
	/// then it calls this, if set, with the seconds until the next task is due or that back-off is over (never past
	/// start()'s end time, or 1 s when start() has none), instead of spinning. 0 can also mean a task is due but held
	/// off. yield()'s idle loop doesn't call it. Null keeps upstream's behavior.
	void (*idleHook)(double secondsUntilDue){nullptr};
	double secondsUntilNextTaskIsDue();
	bool highestPriTaskIsReady();
	// DeluQ patch 0006 end
	// DeluQ patch 0012 begin: a floor on how often a task polls, for a host whose CPU has other work
	/// Every task below the highest priority (the audio routine's) runs as if registered with no back-off, target or
	/// maximum interval shorter than this; a boosted task (boostTask()) keeps its boost. 0 keeps upstream's behavior.
	/// Takes effect from each task's next run, so a host may set it after the tasks are registered. A run that found
	/// nothing to do (ignoreForStats()) is held to it only with the idle hook set, which gives such a run a back-off.
	Time pollFloor{0};
	void floorNextTimes(TaskID id, Time finishTime);
	// DeluQ patch 0012 end

private:
	// All current tasks
	// Not all entries are filled - removed entries have a null task handle
	std::array<Task, kMaxTasks> list{};
	// Sorted list of the current numActiveTasks, lowest priority (highest number) first
	std::array<SortedTask, kMaxTasks> sortedList;
	uint8_t numActiveTasks = 0;
	uint8_t numRegisteredTasks = 0;
	Time mustEndBefore = -1; // use for testing or I guess if you want a second temporary task manager?
	bool running{false};
	Time cpuTime{0};
	Time overhead{0};
	Time lastFinishTime{0};
	Time lastPrintedStats{0};

	volatile TaskID currentID{0};
	// for time tracking with rollover
	Time lastTime{0};
	Time runningTime{0};
	void resetStats();
	// needs to be volatile, GCC misses that the handle call can call ignoreForStats and optimizes the check away
	volatile bool countThisTask{true};
	void startClock();
};
#endif // DELUGE_TASK_SCHEDULER_H
