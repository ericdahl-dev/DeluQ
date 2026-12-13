// The sound card's levels as another thread reads them (host_audio_levels.h). Built into InstrumentTests with the
// other host layer tests.
#include "CppUTest/TestHarness.h"
#include "host_audio_levels.h"

TEST_GROUP(HostAudioLevels){};

// Each take() gives the loudest period's peak since the one before, then starts again from silence.
TEST(HostAudioLevels, TakeGivesTheLoudestPeakSinceTheLastTake) {
	host_audio::LevelMeter meter;
	meter.period(100);
	meter.period(900);
	meter.period(300);
	CHECK_EQUAL(900, meter.take().peak);
	CHECK_EQUAL(0, meter.take().peak);
	meter.period(50);
	CHECK_EQUAL(50, meter.take().peak);
}

// Underruns count up from the last reset; taking the levels doesn't clear them. reset() clears both.
TEST(HostAudioLevels, UnderrunsCountFromTheLastReset) {
	host_audio::LevelMeter meter;
	meter.underran();
	meter.underran();
	CHECK_EQUAL(2, meter.take().underruns);
	meter.underran();
	CHECK_EQUAL(3, meter.take().underruns);
	meter.period(70);
	meter.reset();
	auto const levels = meter.take();
	CHECK_EQUAL(0, levels.underruns);
	CHECK_EQUAL(0, levels.peak);
}
