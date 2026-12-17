#include "engine_feed.h"
#include <algorithm>
#include <utility>

namespace surface {

EngineFeed::EngineFeed(std::function<hdmi::EngineLevels()> levels, hdmi::MirrorPublisher::DashboardSource dashboard)
    : levels_(std::move(levels)), dashboard_(std::move(dashboard)) {
}

bool EngineFeed::tick(double now) {
	if (readAt_ && now - *readAt_ < kReadSeconds) {
		return false;
	}
	hdmi::EngineLevels const levels = levels_ ? levels_() : hdmi::EngineLevels{};
	hdmi::EngineReadings read;
	read.underruns = levels.underruns;
	read.outputPeak = levels.outputPeak;
	if (readAt_) { // the first read only starts the clock
		read.audioSeconds = std::max(0.0, levels.audioSeconds - audioSecondsAt_);
		read.seconds = now - *readAt_;
	}
	readAt_ = now;
	audioSecondsAt_ = levels.audioSeconds;
	if (dashboard_) {
		dashboard_(latest_);
		read.dashboard = latest_;
		read.hasDashboard = true;
	}
	for (auto& pending : pending_) {
		if (pending) {
			pending->add(read);
		}
		else {
			pending = read;
		}
	}
	return true;
}

std::optional<hdmi::EngineReadings> EngineFeed::take(Reader reader) {
	return std::exchange(pending_[size_t(reader)], std::nullopt);
}

} // namespace surface
