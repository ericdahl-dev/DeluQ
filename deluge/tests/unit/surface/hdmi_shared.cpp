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

void EngineReadings::add(EngineReadings const& later) {
	if (!later.hasDashboard) {
		underruns = later.underruns;
		outputPeak = std::max(outputPeak, later.outputPeak);
		audioSeconds += later.audioSeconds;
		seconds += later.seconds;
		return;
	}
	int32_t peaks[engine_status::kMaxTracks];
	std::copy(std::begin(dashboard.peaks), std::end(dashboard.peaks), peaks);
	dashboard = later.dashboard;
	for (size_t i = 0; i < std::size(peaks); i++) {
		dashboard.peaks[i] = std::max(peaks[i], later.dashboard.peaks[i]);
	}
	hasDashboard = later.hasDashboard;
	underruns = later.underruns;
	outputPeak = std::max(outputPeak, later.outputPeak);
	audioSeconds += later.audioSeconds;
	seconds += later.seconds;
}

MirrorPublisher::MirrorPublisher(SharedMirror& shared) : shared_(shared) {
	Writing writing(shared_);
	shared_.magic = SharedMirror::kMagic;
	shared_.dashboards = 0; // an engine before this one may have published one, and this one might not
}

void MirrorPublisher::show(std::span<uint8_t const> frame, double /*now*/) {
	auto const pixels = framePixels(frame);
	if (pixels.empty()) {
		return;
	}
	Writing writing(shared_);
	std::memcpy(shared_.pixels, pixels.data(), sizeof shared_.pixels);
	shared_.frames++;
}

void MirrorPublisher::show(std::span<uint16_t const, size_t(kFrameWidth) * kFrameHeight> rgb565, double /*now*/) {
	Writing writing(shared_);
	for (size_t i = 0; i < rgb565.size(); i++) {
		uint16_t const c = rgb565[i]; // to the Push's own order, as framePixels() gives it: red at the bottom
		shared_.pixels[i] = uint16_t((c & 0x1F) << 11 | (c & 0x07E0) | c >> 11);
	}
	shared_.frames++;
}

void MirrorPublisher::readings(EngineReadings const& readings) {
	if (levels_) {
		levels_->add(readings);
	}
	else {
		levels_ = readings;
	}
	if (readings.hasDashboard) {
		Writing writing(shared_);
		shared_.dashboard = readings.dashboard;
		shared_.dashboards++;
	}
}

void MirrorPublisher::tick(double now) {
	if (published_ && now - publishedAt_ < kPublishSeconds) {
		return;
	}
	published_ = true;
	publishedAt_ = now;
	// No readings since the last publish: the underruns' count stays as it was (a 0 would read as a new run), no peak.
	EngineReadings const levels = levels_.value_or(EngineReadings{.underruns = shared_.underruns});
	levels_.reset();
	Writing writing(shared_);
	shared_.heartbeat = now;
	shared_.underruns = levels.underruns;
	shared_.outputPeak = levels.outputPeak;
	shared_.audioLoad = levels.audioLoad();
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
