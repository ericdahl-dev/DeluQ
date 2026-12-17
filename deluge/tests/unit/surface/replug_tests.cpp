// A device that comes and goes (replug.h): when the surface runner looks for the Push 2's display or MIDI port, and
// when it lets one go. Times are seconds the test makes up; the USB is the test's own word for "there" and "gone".
#include "CppUTest/TestHarness.h"
#include "replug.h"

using surface::Replug;

TEST_GROUP(Replug){};

// The first look is at once, whatever the time.
TEST(Replug, ItLooksForTheDeviceAtOnce) {
	Replug plug(1.0);
	CHECK(Replug::Step::open == plug.step(100.0, false));
}

// Plugged in late: not found at the start, it is looked for again every second, no sooner, and found when it is there.
TEST(Replug, ADeviceNotThereIsLookedForAgainEveryPeriod) {
	Replug plug(1.0);
	CHECK(Replug::Step::open == plug.step(10.0, false));
	plug.opened(false, 10.0);
	CHECK_FALSE(plug.present());
	CHECK(Replug::Step::none == plug.step(10.5, false));
	CHECK(Replug::Step::none == plug.step(10.99, false));
	CHECK(Replug::Step::open == plug.step(11.0, false));
	plug.opened(false, 11.0);
	CHECK(Replug::Step::none == plug.step(11.9, false));
	CHECK(Replug::Step::open == plug.step(12.1, false));
	plug.opened(true, 12.1);
	CHECK(plug.present());
	CHECK_EQUAL(1, plug.opens());
}

// While it is there and well, nothing is done.
TEST(Replug, ADeviceThatIsThereIsLeftAlone) {
	Replug plug(1.0);
	plug.step(0.0, false);
	plug.opened(true, 0.0);
	CHECK(Replug::Step::none == plug.step(0.5, false));
	CHECK(Replug::Step::none == plug.step(50.0, false));
}

// Unplugged: it is closed, then looked for again a period later, and found again when it is back.
TEST(Replug, ADeviceThatGoesIsClosedThenLookedForAgain) {
	Replug plug(1.0);
	plug.step(0.0, false);
	plug.opened(true, 0.0);
	CHECK(Replug::Step::close == plug.step(5.0, true));
	plug.closed(5.0);
	CHECK_FALSE(plug.present());
	CHECK(Replug::Step::none == plug.step(5.5, false)); // not at once: it has only just left
	CHECK(Replug::Step::open == plug.step(6.0, false));
	plug.opened(true, 6.0);
	CHECK(plug.present());
	CHECK_EQUAL(2, plug.opens());
}

// "Gone" means nothing of a device that isn't open.
TEST(Replug, GoneMeansNothingOfADeviceThatIsNotOpen) {
	Replug plug(1.0);
	plug.step(0.0, false);
	plug.opened(false, 0.0);
	CHECK(Replug::Step::none == plug.step(0.5, true));
}

// With no period (0: a run that looks once), a device not there at the start is never looked for again, and one that
// is there is never closed: with no second look, a device that fails for a moment is better kept.
TEST(Replug, WithNoPeriodItLooksOnce) {
	Replug missing(0);
	CHECK(Replug::Step::open == missing.step(0.0, false));
	missing.opened(false, 0.0);
	CHECK(Replug::Step::none == missing.step(1000.0, false));

	Replug there(0);
	there.step(0.0, false);
	there.opened(true, 0.0);
	CHECK(Replug::Step::none == there.step(1.0, true));
	CHECK(there.present());
}
