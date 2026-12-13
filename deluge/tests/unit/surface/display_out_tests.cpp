// The display seam (display_out.h): one frame path, any number of displays on it.
#include "CppUTest/TestHarness.h"
#include "display_out.h"
#include <string>
#include <vector>

namespace {
// A display that writes down what it was given, in a log shared with the others.
class RecordingDisplay : public surface::DisplayOut {
public:
	RecordingDisplay(std::string name, std::vector<std::string>& log) : name_(std::move(name)), log_(log) {}
	void show(std::span<uint8_t const> frame, double now) override {
		log_.push_back(name_ + " show " + std::to_string(frame.size()) + " at " + std::to_string(int(now)));
	}
	void tick(double now) override { log_.push_back(name_ + " tick at " + std::to_string(int(now))); }

private:
	std::string name_;
	std::vector<std::string>& log_;
};
} // namespace

TEST_GROUP(DisplayFanOut){};

// The Push 2 and the HDMI mirror both get each frame and each tick, as given, in the order they were added.
TEST(DisplayFanOut, EveryDisplayGetsEachFrameAndTick) {
	std::vector<std::string> log;
	RecordingDisplay push("push", log);
	RecordingDisplay hdmi("hdmi", log);
	surface::DisplayFanOut displays;
	displays.add(push);
	displays.add(hdmi);
	std::vector<uint8_t> const frame(7, 0);

	displays.show(frame, 3);
	displays.tick(4);

	CHECK((std::vector<std::string>{"push show 7 at 3", "hdmi show 7 at 3", "push tick at 4", "hdmi tick at 4"}) == log);
}
