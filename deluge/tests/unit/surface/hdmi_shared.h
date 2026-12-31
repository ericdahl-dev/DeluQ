// The HDMI mirror's shared memory: how the engine's process hands the kiosk (hdmi_kiosk.cpp, a process of its own under
// X11) the Push 2 display frames and the engine's levels. The engine side is the display seam's second adapter
// (MirrorPublisher), on the surface runner's thread; the kiosk only reads, but for its own counters. One
// writer, a sequence lock: the sequence is odd while the engine writes, and a reader that sees it odd or changed reads
// again. The engine never waits for the kiosk, and the kiosk never blocks the engine. Pure: the mapping is
// hdmi_shm.cpp's.
//
// As every sequence lock written in plain C++, the data under it is read and written without atomics, which the
// standard calls a race; it relies, as the Linux kernel's seqlocks do, on the fences being barriers to the compiler and
// (dmb ish on armhf) to the CPU, and on a torn read being thrown away. The atomics in the mapped file are never
// constructed: a new file is zeros, which is a valid lock-free uint32_t. One writer only: the board lock keeps two
// engines from running at once.
#pragma once
#include "engine_status.h"
#include "hdmi_help.h"
#include "hdmi_mirror.h"
#include "popup_text.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace surface::hdmi {

/// The WAV take (docs/ux/master-record.md section 5.1, version 5): the surface's state, for the HDMI screen's block.
struct WavTake {
	uint8_t state; ///< take::State: 0 idle, 1 starting, 2 recording, 3 stopping, 4 error
	uint8_t gap;   ///< Frames dropped in this take (the disk too slow; in the file as silence in their place)
	uint8_t error; ///< take::Error: 0 none, 1 cantCreate, 2 diskFull, 3 sizeCap, 4 cantFinish, 5 noRoom
	uint8_t low;   ///< The disk is low (docs/ux/disk-low.md; version 19): 0 no, or not known; 1 it is; 2 its word shows
	uint32_t left; ///< Seconds of WAV left on the disk, while low isn't 0
	uint64_t frames;  ///< In the file so far (the last take's, in error)
	char name[32];    ///< The file's name without .WAV
	char detail[24];  ///< The error's line 2
};

/// An export from the Push, for its line and bar on the HDMI screen (docs/ux/push-export-page.md section 5; version 20).
struct ExportLine {
	uint8_t kind;    ///< ExportBlock::Kind's number: 0 none, 1 working, 2 done, 3 failed
	uint8_t percent; ///< Working: 0 to 99
	uint8_t things;  ///< Done: how many things to check
	uint8_t spare;
};

/// What the dashboard shows of the engine beyond EngineLevels: its state (engine_status.h) and each track's level.
struct DashboardData {
	engine_status::Status status;
	/// Each of status.tracks' loudest sample since the last publish, as a magnitude of what it adds to the song's mix
	/// (output_meters.h; readout::kMixFullScale is 0 dB).
	int32_t peaks[engine_status::kMaxTracks];
	/// Whether status has been read from the engine: until its task first publishes, status is all zeros, which isn't
	/// "no song" (the Push's Mix page says STARTING meanwhile).
	bool statusRead;
	/// The help page the Push asked for (version 18): help::View of what is open; none while it is closed.
	help::View help;
	/// The firmware's popup now (popup_text.h), for the HDMI screen's banner (version 4).
	popup_text::State popup;
	/// The WAV take (version 5), the surface's own: not the engine's state.
	WavTake wav;
	/// The export from the Push (version 20), the surface's own as well.
	ExportLine exporting;
};

/// The shared memory's layout, version 20 (3: the Mix page's fields in engine_status::Status; 4: the popup in
/// DashboardData; 5: the WAV take in DashboardData; 6: each track's volume in engine_status::Track; 7: its pan,
/// where spare bytes were; 8: the Device page's engine_status::Device; 9: the gold knobs in it; 10 to 15: more of
/// the engine's state; 16: HAZE, engine_status::Haze; 17: each track's outputs, engine_status::Status::trackOutput;
/// 18: the help page, and Status::rootView where a spare byte was; 19: the room left for WAV takes, in WavTake;
/// 20: the export from the Push, DashboardData::exporting).
/// Both sides are the same armhf build, so the layout is the same on both. Raise kVersion with any change to it:
/// the version is in the magic and in the file's name (hdmi_shm.h), so a kiosk and an engine of different versions
/// never map each other's memory, and the kiosk says ENGINE NOT RUNNING.
struct SharedMirror {
	static constexpr uint32_t kVersion = 20;
	static constexpr uint32_t kMagic = 0x44514D30 + kVersion; ///< "DQM:"
	uint32_t magic;                  ///< kMagic once the engine has set the memory up
	std::atomic<uint32_t> sequence;  ///< Odd while the engine writes what follows, up to pixels
	double heartbeat;                ///< When the engine last published, CLOCK_MONOTONIC seconds (the same clock in
	                                 ///< every process on the board)
	uint64_t frames;                 ///< Frames published
	uint64_t underruns;              ///< The sound card's underruns
	int32_t outputPeak;              ///< The loudest sample since the last publish, as a magnitude
	double audioLoad;                ///< The audio routine's share of real time since the last publish, percent
	uint64_t dashboards;             ///< Times the dashboard's data was published; 0: this engine publishes none
	DashboardData dashboard;
	uint16_t pixels[kFrameWidth * kFrameHeight]; ///< The last picture, in the Push's own order (hdmi::fromPushOrder())
	// The kiosk's own, written only by it, read by the engine's run for its report.
	std::atomic<uint32_t> kioskDraws;            ///< Times the kiosk drew a new picture
	std::atomic<uint32_t> kioskFpsHundredths;    ///< The kiosk's redraw rate lately, in hundredths of a frame a second
};
static_assert(std::atomic<uint32_t>::is_always_lock_free);
// The layout across processes: the engine copies DashboardData in and the kiosk out under the sequence lock, so it must
// be plain bytes; the sizes of what it is made of are fixed here, beside the version, so a field added to any of them
// doesn't compile until the version is raised and the size here with it (#190 grew the engine's state and forgot). They
// have no pointers and nothing wider than 32 bits, so they are the same on the PC's tests and the board; the whole
// mirror's size is not.
static_assert(std::is_trivially_copyable_v<DashboardData>);
static_assert(std::is_standard_layout_v<SharedMirror>);
static_assert(sizeof(popup_text::State) == 140, "popup_text::State changed: raise SharedMirror::kVersion");
static_assert(sizeof(WavTake) == 72, "WavTake changed: raise SharedMirror::kVersion");
static_assert(sizeof(ExportLine) == 4, "ExportLine changed: raise SharedMirror::kVersion");
static_assert(sizeof(engine_status::Status) == 5928 + 308 + 64 && SharedMirror::kVersion == 20,
              "engine_status::Status changed: raise SharedMirror::kVersion, then the size and the version here");

/// What came from the engine over some time.
struct EngineReadings {
	/// The engine's state as last read, and each track's loudest peak over the time. Only with a
	/// dashboard source.
	hdmi::DashboardData dashboard{};
	bool hasDashboard = false;
	uint64_t underruns = 0;  ///< The sound card's, as last read
	int32_t outputPeak = 0;  ///< The loudest output sample over the time, as a magnitude
	double audioSeconds = 0; ///< Time spent in the audio routine over the time
	double seconds = 0;      ///< The time
	/// The audio routine's share of the time, percent; 0 over no time.
	double audioLoad() const { return seconds > 0 ? 100 * audioSeconds / seconds : 0; }
	/// Later readings after these: the later state, the peaks the louder, the times added up.
	void add(EngineReadings const& later);
};

/// The engine's levels, as EngineFeed (engine_feed.h) reads them.
struct EngineLevels {
	uint64_t underruns;
	int32_t outputPeak; ///< The loudest sample since the last time asked
	double audioSeconds; ///< Time spent in the audio routine so far, seconds (only ever grows)
};

/// The HDMI mirror's engine side: puts each picture, every kPublishSeconds the engine's levels and a
/// heartbeat, and each time it is given readings (EngineFeed, engine_feed.h, ten times a second) the dashboard's data
/// in the shared memory. Never waits: the kiosk reads whenever it likes.
class MirrorPublisher {
public:
	static constexpr double kPublishSeconds = 0.25;
	/// Fills in the dashboard's data; what it leaves alone stays as it last was. EngineFeed's source.
	using DashboardSource = std::function<void(DashboardData&)>;
	explicit MirrorPublisher(SharedMirror& shared);
	/// The picture the Push shows from now on, 960x160 RGB565 (red in the top 5 bits).
	void show(std::span<uint16_t const, size_t(kFrameWidth) * kFrameHeight> rgb565);
	/// Called often (every few ms), at this time in seconds.
	void tick(double now);
	/// What came from the engine since the last readings: the dashboard's data is published at once; the levels are
	/// kept for the next quarter second's publish, the peaks the loudest and the times added up.
	void readings(EngineReadings const& readings);

private:
	SharedMirror& shared_;
	std::optional<EngineReadings> levels_; ///< The readings since the levels were last published
	bool published_ = false;
	double publishedAt_ = 0;
};

/// What the kiosk reads.
struct MirrorSnapshot {
	double heartbeat = 0;
	uint64_t frames = 0;
	uint64_t underruns = 0;
	int32_t outputPeak = 0;
	double audioLoad = 0;
	uint64_t dashboards = 0; ///< Times the dashboard's data was published
	DashboardData dashboard{};
	std::vector<uint16_t> pixels; ///< 960x160, or empty before the first frame read with Pixels::copy
};

/// Whether a read copies the frame's pixels too.
enum class Pixels { copy, skip };

/// Reads the shared memory: false if the engine hasn't set it up, or it was being written (try again), leaving the
/// snapshot's figures as they were (with Pixels::copy its pixels may then be part-written: read again before showing
/// them). With Pixels::skip, the snapshot's pixels are left as they were.
bool readMirror(SharedMirror const& shared, MirrorSnapshot& snapshot, Pixels pixels = Pixels::copy);

/// Whether the engine is publishing: it has, and its heartbeat is under kStaleSeconds old at now (CLOCK_MONOTONIC).
constexpr double kStaleSeconds = 2.0;
bool engineRunning(MirrorSnapshot const& snapshot, double now);

} // namespace surface::hdmi
