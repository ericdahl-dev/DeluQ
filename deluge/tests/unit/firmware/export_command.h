// The export page's two sides (Dex 6fqh5r4o; docs/ux/push-export-page.md section 6): what the engine says of the song and of the
// export, for the page on the Push and the HDMI screen's line. The firmware's thread says it (export_command_engine.h) and never
// waits: if a reader is in it just then, it says it again at its next turn. Any other thread reads it, and only what is new.
//
// Standard C++ only, no firmware: the surface reads it, and its tests write it.
#pragma once
#include "export_job.h"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace export_command {

/// The full-length files: of what. The numbers of surface::export_page::Tracks and of command_path::ExportPage::tracks.
enum class Tracks : uint8_t { arrangement, songView, none };

/// One of the choices the song has, reckoned beforehand from the song as it is, without rendering.
struct Choice {
	Tracks tracks = Tracks::none;
	double bars = 0;
	int seconds = 0;
	double fileSeconds = 0; ///< Of all its files together, full-length ones and loops, tails counted: for export_job::need()
	double rendered = 0;    ///< Seconds of sound to render for it
	bool operator==(Choice const&) const = default;
};

struct Song {
	bool loaded = false;
	std::string name; ///< Empty: it has none yet
	bool playing = false;
	bool recording = false;     ///< Record is on, or a clip is being recorded
	bool take = false;          ///< A WAV take runs
	bool engineExports = false; ///< The firmware's own export runs
	bool loading = false;       ///< A song loads, or waits for the loop's end
	int clips = 0;              ///< Of the song view
	std::vector<Choice> choices; ///< In the order they are turned through
	bool operator==(Song const&) const = default;
};

struct Said {
	bool can = false;  ///< There is an exporter: without one the page has no way in
	bool open = false; ///< The engine has the page as open: it looks after the room
	Song song;
	export_job::State job;
	uint32_t refused = 0; ///< Counts the starts that yielded no export
	bool operator==(Said const&) const = default;
};

namespace detail {
inline std::mutex lock;
inline Said said;
inline std::atomic<uint32_t> version{0};
} // namespace detail

/// An export works, or is being canceled: the song stays stopped (MIDI Start does nothing). Any thread.
inline std::atomic<bool> holdsTheSong{false};

/// The firmware's thread. False: a reader was at it, and it is to be said again.
inline bool say(Said const& said) {
	std::unique_lock const held(detail::lock, std::try_to_lock);
	if (!held) {
		return false;
	}
	detail::said = said;
	detail::version.fetch_add(1, std::memory_order_release);
	return true;
}

/// Another thread: what was last said, if it is newer than what this reader has seen. seen: 0 at first.
inline bool look(Said& said, uint32_t& seen) {
	if (detail::version.load(std::memory_order_acquire) == seen) {
		return false;
	}
	std::lock_guard const held(detail::lock);
	said = detail::said;
	seen = detail::version.load(std::memory_order_acquire);
	return true;
}

} // namespace export_command
