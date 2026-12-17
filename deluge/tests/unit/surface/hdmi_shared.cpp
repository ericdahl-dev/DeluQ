#include "hdmi_shared.h"
#include <algorithm>
#include <cstring>

namespace surface::hdmi {
namespace {
// The writer's side of the sequence lock: odd while writing, the next even number once done. An odd sequence on the way
// in (an engine killed mid-write, the file outliving it) is taken as the write it was: this one starts from the next
// even number, so the parity is right again.
class Writing {
public:
	explicit Writing(SharedMirror& shared)
	    : shared_(shared), at_(shared.sequence.load(std::memory_order_relaxed) & ~1u) {
		shared_.sequence.store(at_ + 1, std::memory_order_relaxed); // odd, whatever it was
		std::atomic_thread_fence(std::memory_order_release);
	}
	~Writing() { shared_.sequence.store(at_ + 2, std::memory_order_release); }

private:
	SharedMirror& shared_;
	uint32_t at_;
};
} // namespace

MirrorPublisher::MirrorPublisher(SharedMirror& shared, std::function<EngineLevels()> levels, DashboardSource dashboard)
    : shared_(shared), levels_(std::move(levels)), dashboardSource_(std::move(dashboard)) {
	Writing writing(shared_);
	shared_.magic = SharedMirror::kMagic;
	shared_.dashboards = 0; // an engine before this one may have published one, and this one might not
}

void MirrorPublisher::show(std::span<uint8_t const> frame, double now) {
	auto const pixels = framePixels(frame);
	if (pixels.empty()) {
		return;
	}
	Writing writing(shared_);
	std::memcpy(shared_.pixels, pixels.data(), sizeof shared_.pixels);
	shared_.frames++;
}

void MirrorPublisher::publishDashboard(double now) {
	if (!dashboardSource_ || now - dashboardAt_ < kDashboardSeconds) {
		return;
	}
	dashboardAt_ = now;
	dashboardSource_(dashboard_);
	Writing writing(shared_);
	shared_.dashboard = dashboard_;
	shared_.dashboards++;
}

void MirrorPublisher::tick(double now) {
	publishDashboard(now);
	if (published_ && now - publishedAt_ < kPublishSeconds) {
		return;
	}
	EngineLevels const levels = levels_();
	double const audioLoad = published_ ? 100 * (levels.audioSeconds - audioSecondsAt_) / (now - publishedAt_) : 0;
	published_ = true;
	publishedAt_ = now;
	audioSecondsAt_ = levels.audioSeconds;
	Writing writing(shared_);
	shared_.heartbeat = now;
	shared_.underruns = levels.underruns;
	shared_.outputPeak = levels.outputPeak;
	shared_.audioLoad = audioLoad;
}

bool readMirror(SharedMirror const& shared, MirrorSnapshot& snapshot, Pixels pixels) {
	uint32_t const before = shared.sequence.load(std::memory_order_acquire);
	if (before & 1 || shared.magic != SharedMirror::kMagic) {
		return false;
	}
	MirrorSnapshot read;
	read.heartbeat = shared.heartbeat;
	read.frames = shared.frames;
	read.underruns = shared.underruns;
	read.outputPeak = shared.outputPeak;
	read.audioLoad = shared.audioLoad;
	read.dashboards = shared.dashboards;
	read.dashboard = shared.dashboard;
	if (pixels == Pixels::copy && read.frames > 0) {
		snapshot.pixels.resize(kFrameWidth * kFrameHeight); // part-written if the read fails; never shown then
		std::memcpy(snapshot.pixels.data(), shared.pixels, sizeof shared.pixels);
	}
	std::atomic_thread_fence(std::memory_order_acquire);
	if (shared.sequence.load(std::memory_order_relaxed) != before) {
		return false;
	}
	read.pixels = std::move(snapshot.pixels);
	snapshot = std::move(read);
	return true;
}

bool engineRunning(MirrorSnapshot const& snapshot, double now) {
	return snapshot.heartbeat > 0 && now - snapshot.heartbeat < kStaleSeconds;
}

} // namespace surface::hdmi
