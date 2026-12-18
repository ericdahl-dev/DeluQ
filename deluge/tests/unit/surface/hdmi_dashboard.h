// What the HDMI kiosk keeps of its first dashboard (Dex bypuh0jq) on a screen other than the board's 1920 x 1080, where
// it shows the Push 2's mirror with a status line (hdmi_mirror.h's layoutFor()): the status line's color, and which
// frame the mirror shows. The 1920 x 1080 page is hdmi_mix_page.h's. Pure.
#pragma once
#include <cstdint>
#include <optional>

namespace surface::hdmi {

/// The status line's color (0x00RRGGBB), on black.
constexpr uint32_t kTextColor = 0xC8C8C8;

/// Which frame the mirror shows: the engine's latest, and none while there is no engine, so that a dead one's last
/// picture doesn't look alive.
class MirrorWatch {
public:
	/// Whether this frame (counted from 1) is to be drawn. shown() says it was: a read of its pixels may fail first.
	bool wants(bool engineRunning, uint64_t frames) const;
	void shown(uint64_t frames);
	/// Whether the mirror is to be cleared now: once each time the engine goes.
	bool clears(bool engineRunning);

private:
	std::optional<uint64_t> shown_;
};

} // namespace surface::hdmi
