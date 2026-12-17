// The rules the Mix page and the HDMI dashboard share (readout.h), in dB and seconds. Expected values are the Mix page
// design's (docs/ux/push-mix-page.md, sections 5 to 7).
#include "CppUTest/TestHarness.h"
#include "readout.h"

using namespace readout;

TEST_GROUP(Readout){};

// Section 7: cut, but a number at the end stays, and spaces at the end go.
TEST(Readout, NamesKeepTheirNumbers) {
	STRCMP_EQUAL("FIELD 128", fitName("FIELD REC 128", 9).c_str());
	STRCMP_EQUAL("LONG PAD", fitName("LONG PAD SOUND", 9).c_str());
	STRCMP_EQUAL("SYNT12", fitName("SYNTH 12", 6).c_str());
	STRCMP_EQUAL("PAD", fitName("PAD", 9).c_str());
	STRCMP_EQUAL("123456", fitName("1234567890", 6).c_str()); // all number: cut as any other
}

TEST(Readout, DecibelsOfAFullScale) {
	DOUBLES_EQUAL(0, decibels(kMixFullScale, kMixFullScale), 1e-9);
	DOUBLES_EQUAL(-6.02, decibels(kMixFullScale / 2, kMixFullScale), 0.01);
	CHECK(decibels(0, kMixFullScale) <= kSilent);
}

// Section 5: up at once, down 20 dB a second; the peak held 1.5 s.
TEST(Readout, AMeterRisesAtOnceAndFallsTwentyDecibelsASecond) {
	Ballistics meter;
	meter.update(-10, 0);
	auto shown = meter.update(kSilent, 0.5);
	DOUBLES_EQUAL(-20, shown.level, 1e-9);
	DOUBLES_EQUAL(-10, shown.peak, 1e-9);
	CHECK_EQUAL(-10, *shown.number);
	shown = meter.update(kSilent, 2.0);
	DOUBLES_EQUAL(-20, shown.peak, 1e-9); // held to 1.5 s, then half a second falling
	shown = meter.update(-3, 2.1);
	DOUBLES_EQUAL(-3, shown.level, 1e-9);
	CHECK_EQUAL(-3, *shown.number);
}

// Section 5: an over shows its highest, with its sign, for 3 s after the last; covered, it waits.
TEST(Readout, AnOverWaitsWhileCovered) {
	Ballistics meter;
	meter.update(2.4, 0);
	CHECK_EQUAL(2, *meter.update(1.2, 1).over);
	CHECK_TRUE(meter.update(kSilent, 3.9).over.has_value());
	CHECK_FALSE(meter.update(kSilent, 4.1).over.has_value());
	meter.update(0.2, 10);
	CHECK_EQUAL(0, *meter.shown().over);
	meter.update(kSilent, 12, true);
	meter.update(kSilent, 20, true);
	CHECK_TRUE(meter.update(kSilent, 22).over.has_value());
	CHECK_FALSE(meter.update(kSilent, 23.1).over.has_value());
}

// Section 6: amber from 70, quiet again under 65; red from 90, amber again under 85.
TEST(Readout, TheLoadWarnsWithHysteresis) {
	LoadAlert load;
	CHECK(Alert::quiet == load.update(69));
	CHECK(Alert::warning == load.update(70));
	CHECK(Alert::warning == load.update(65));
	CHECK(Alert::quiet == load.update(64));
	CHECK(Alert::alarm == load.update(90));
	CHECK(Alert::alarm == load.update(85));
	CHECK(Alert::warning == load.update(84));
}

// Section 6: an underrun is an alarm, then past; the first count, and a lower one, are old.
TEST(Readout, AnUnderrunIsAnAlarmThenPast) {
	UnderrunWatch watch(10, 60);
	CHECK(Alert::quiet == watch.update(3, 0));
	CHECK(Alert::alarm == watch.update(4, 1));
	CHECK(Alert::past == watch.update(4, 11.5));
	CHECK(Alert::quiet == watch.update(4, 61.5));
	CHECK(Alert::alarm == watch.update(5, 62));
	CHECK(Alert::quiet == watch.update(0, 63)); // another run of the engine
}

TEST(Readout, AClipIsNewsForItsHold) {
	ClipWatch clip(3);
	CHECK_FALSE(clip.update(kClippedPeak - 1, 0));
	CHECK_TRUE(clip.update(kClippedPeak, 1));
	CHECK_TRUE(clip.update(0, 3.9));
	CHECK_FALSE(clip.update(0, 4.1));
}
