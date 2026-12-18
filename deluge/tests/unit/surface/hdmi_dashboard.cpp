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

} // namespace surface::hdmi
