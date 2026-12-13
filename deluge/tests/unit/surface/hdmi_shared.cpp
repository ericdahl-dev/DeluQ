#include "hdmi_shared.h"
#include <algorithm>
#include <cstring>

namespace surface::hdmi {
namespace {
// The writer's side of the sequence lock: odd while writing, the next even number once done.
class Writing {
public:
	explicit Writing(SharedMirror& shared) : shared_(shared), at_(shared.sequence.load(std::memory_order_relaxed)) {
		shared_.sequence.store(at_ + 1, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release);
	}
	~Writing() { shared_.sequence.store(at_ + 2, std::memory_order_release); }

private:
	SharedMirror& shared_;
	uint32_t at_;
};
} // namespace

MirrorPublisher::MirrorPublisher(SharedMirror& shared, int32_t enginePid, std::function<EngineLevels()> levels)
    : shared_(shared), levels_(std::move(levels)) {
	Writing writing(shared_);
	shared_.magic = SharedMirror::kMagic;
	shared_.enginePid = enginePid;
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

void MirrorPublisher::tick(double now) {
	if (published_ && now - publishedAt_ < kPublishSeconds) {
		return;
	}
	published_ = true;
	publishedAt_ = now;
	EngineLevels const levels = levels_();
	Writing writing(shared_);
	shared_.heartbeat = now;
	shared_.underruns = levels.underruns;
	shared_.outputPeak = levels.outputPeak;
}

bool readMirror(SharedMirror const& shared, MirrorSnapshot& snapshot) {
	uint32_t const before = shared.sequence.load(std::memory_order_acquire);
	if (before & 1 || shared.magic != SharedMirror::kMagic) {
		return false;
	}
	snapshot.enginePid = shared.enginePid;
	snapshot.heartbeat = shared.heartbeat;
	snapshot.frames = shared.frames;
	snapshot.underruns = shared.underruns;
	snapshot.outputPeak = shared.outputPeak;
	if (snapshot.frames > 0) {
		snapshot.pixels.resize(kFrameWidth * kFrameHeight);
		std::memcpy(snapshot.pixels.data(), shared.pixels, sizeof shared.pixels);
	}
	else {
		snapshot.pixels.clear();
	}
	std::atomic_thread_fence(std::memory_order_acquire);
	return shared.sequence.load(std::memory_order_relaxed) == before;
}

bool engineRunning(MirrorSnapshot const& snapshot, double now) {
	return snapshot.heartbeat > 0 && now - snapshot.heartbeat < kStaleSeconds;
}

} // namespace surface::hdmi
