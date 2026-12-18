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
