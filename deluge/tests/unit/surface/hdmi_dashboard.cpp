#include "hdmi_dashboard.h"

namespace surface::hdmi {

bool MirrorWatch::wants(bool engineRunning, uint64_t frames) const {
	return engineRunning && frames > 0 && shown_ != frames;
}

void MirrorWatch::shown(uint64_t frames) {
	shown_ = frames;
}

bool MirrorWatch::clears(bool engineRunning) {
	if (engineRunning || !shown_) {
		return false;
	}
	shown_.reset();
	return true;
}

bool restartsForScreen(int shownWidth, int shownHeight, int screenWidth, int screenHeight) {
	return screenWidth > 0 && screenHeight > 0 && (screenWidth != shownWidth || screenHeight != shownHeight);
}

} // namespace surface::hdmi
