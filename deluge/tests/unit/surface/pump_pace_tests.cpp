// The surface runner's pace (pump_pace.h) in simulated time: a pretend runner that does what the pace says next, each
// thing taking no time but what a test gives it.
#include "CppUTest/TestHarness.h"
#include "pump_pace.h"
#include <algorithm>
#include <functional>
#include <vector>

using namespace std::chrono_literals;
using surface::PumpPace;
using Time = PumpPace::Time;

namespace {
struct Run {
	std::vector<Time> pumps;
	std::vector<Time> reads;
	Time worstWait{0}; ///< The longest a message waited to be read, by a pump or between two
	int wakes = 0;     ///< Times the thread slept or waited, and woke
};
/// For a second, with messages arriving at these times (in order).
Run aSecond(std::vector<Time> const& messages, Time pumpTakes = 0ns) {
	PumpPace pace;
	Run run;
	size_t next = 0;
	auto const readAll = [&](Time now) {
		for (; next < messages.size() && messages[next] <= now; next++) {
			run.worstWait = std::max(run.worstWait, now - messages[next]);
		}
	};
	for (Time now{0}; now < 1s;) {
		auto const [what, atMost] = pace.next(now);
		if (what == PumpPace::Do::pump) {
			run.pumps.push_back(now);
			readAll(now);
			now += pumpTakes;
			pace.pumped(now);
			continue;
		}
		CHECK(atMost > 0ns); // or the thread would spin
		Time const asleepFrom = now;
		if (what == PumpPace::Do::wait && next < messages.size() && messages[next] < now + atMost) {
			now = std::max(now, messages[next]);
			run.reads.push_back(now);
			readAll(now);
			pace.read(now);
		}
		else {
			now += atMost;
		}
		run.wakes += now > asleepFrom ? 1 : 0; // a wait whose bytes are there already doesn't sleep
	}
	return run;
}
std::vector<Time> every(Time apart) {
	std::vector<Time> times;
	for (Time at{0}; at < 1s; at += apart) {
		times.push_back(at);
	}
	return times;
}
} // namespace

TEST_GROUP(PumpPace){};

TEST(PumpPace, WithNothingArrivingItPumpsEvery5Ms) {
	Run const run = aSecond({});
	CHECK_EQUAL(200u, run.pumps.size());
	CHECK_EQUAL(200, run.wakes);
	CHECK(run.reads.empty());
}

TEST(PumpPace, AHitIsReadTheMomentItArrives) {
	Run const run = aSecond(every(37'123'457ns), 100us);
	CHECK(run.worstWait <= 100us); // one that comes during a pump
	CHECK(run.reads.size() > 20);
}

// Eight held pads whose pressure is sent every millisecond, each: 8000 messages a second.
TEST(PumpPace, AStreamOfPressureNeitherKeepsItAwakeNorHoldsThePumpsOff) {
	Run const run = aSecond(every(125us));
	CHECK(run.wakes <= 1200); // the reads, 1 ms apart, and the pumps
	CHECK(run.pumps.size() >= 199);
	for (size_t i = 1; i < run.pumps.size(); i++) {
		CHECK(run.pumps[i] - run.pumps[i - 1] == 5ms);
	}
	CHECK(run.worstWait <= 1ms); // a pad struck meanwhile waits no longer than any message does
}

TEST(PumpPace, APumpThatTakesLongIsFollowedByAWholeRest) {
	Run const run = aSecond(every(125us), 20ms);
	for (size_t i = 1; i < run.pumps.size(); i++) {
		CHECK(run.pumps[i] - run.pumps[i - 1] == 25ms);
	}
}
