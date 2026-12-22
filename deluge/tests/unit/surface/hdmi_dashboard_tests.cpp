// The kiosk's mirror on a screen other than the board's (hdmi_dashboard.h): which frame it shows.
#include "CppUTest/TestHarness.h"
#include "hdmi_dashboard.h"

namespace hdmi = surface::hdmi;

TEST_GROUP(HdmiMirrorWatch){};

// The mirror shows each frame once, nothing while there is no engine, and the next engine's first frame even if its
// number is the last one's.
TEST(HdmiMirrorWatch, TheMirrorGoesWithTheEngineAndComesBackWithIt) {
	hdmi::MirrorWatch watch;
	CHECK_FALSE(watch.clears(false));
	CHECK_FALSE(watch.wants(false, 5)); // a dead engine's, from before the kiosk started
	CHECK_FALSE(watch.wants(true, 0));
	CHECK_TRUE(watch.wants(true, 5));
	CHECK_TRUE(watch.wants(true, 5)); // until it is shown
	watch.shown(5);
	CHECK_FALSE(watch.wants(true, 5));
	CHECK_FALSE(watch.clears(true));
	CHECK_TRUE(watch.clears(false));
	CHECK_FALSE(watch.clears(false));
	CHECK_TRUE(watch.wants(true, 5));
}

TEST_GROUP(HdmiScreenSize){};

// x2wc6nsg: the board booted with no monitor, X at 1024 x 768; a monitor plugged in later makes the screen (the root
// window) 1920 x 1080. The kiosk starts again to draw the HDMI screen at the new size, and only when the size changed.
TEST(HdmiScreenSize, TheKioskStartsAgainOnlyWhenTheScreenChangesSize) {
	CHECK_TRUE(hdmi::restartsForScreen(1024, 768, 1920, 1080));   // the monitor plugged in after boot
	CHECK_TRUE(hdmi::restartsForScreen(1920, 1080, 1280, 720));   // a new mode
	CHECK_FALSE(hdmi::restartsForScreen(1920, 1080, 1920, 1080)); // replugged at the same size: the window still fits
	CHECK_FALSE(hdmi::restartsForScreen(1920, 1080, 0, 0));       // no size reported
}
