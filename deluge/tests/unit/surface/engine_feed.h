// The one reader of the engine's levels (Dex hkilmnqg). The sound card's output peak (host_audio::LevelMeter) and each
// track's peak (output_meters::Meters) start again from silence when taken, and the audio load is a difference of the
// audio routine's time between two reads: two readers would each miss what the other took. The feed alone reads the
// sources, ten times a second on the surface runner's thread, with the engine's state; the HDMI mirror's publisher
// and the Push's Mix page each take what came since their own last take, the peaks the loudest of it and the times
// added up. One thread, the runner's, so nothing here is shared between threads. Pure: the sources are given.
#pragma once
#include "hdmi_shared.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>

namespace surface {

class EngineFeed {
public:
	enum class Reader : uint8_t { hdmi, push };
	static constexpr int kReaders = 2;
	/// How often the sources are read: often enough for meters to look alive (MirrorPublisher::kDashboardSeconds).
	static constexpr double kReadSeconds = 0.1;

	/// The engine's levels and the dashboard's data, as the runner's options give them: with no levels source the
	/// levels are zeros; with no dashboard source there is no dashboard.
	EngineFeed(std::function<hdmi::EngineLevels()> levels, hdmi::MirrorPublisher::DashboardSource dashboard);

	/// At this time in seconds: reads the sources if kReadSeconds have gone since the last read (or there was none).
	/// Whether it read.
	bool tick(double now);
	/// What came since this reader's last take, or none if nothing has since.
	std::optional<hdmi::EngineReadings> take(Reader reader);

private:
	std::function<hdmi::EngineLevels()> levels_;
	hdmi::MirrorPublisher::DashboardSource dashboard_;
	std::optional<double> readAt_;
	double audioSecondsAt_ = 0;
	hdmi::DashboardData latest_{}; ///< The dashboard source's, kept: what it leaves alone stays as it was
	std::array<std::optional<hdmi::EngineReadings>, kReaders> pending_{};
};

} // namespace surface
