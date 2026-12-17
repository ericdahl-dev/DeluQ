// How the engine's levels read on a screen, in dB and seconds, with no pixels (Dex hkilmnqg): the rules the Push's Mix
// page (push_mix_page.h) and the HDMI dashboard (hdmi_dashboard.h) share, so the two say the same thing. A meter that
// rises at once and falls slowly, with a peak held and an over remembered; the audio load's warnings; how long an
// underrun and a clipped output are news; a name cut to fit. Each view turns these into its own pixels. Pure.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace readout {

/// The mix level that plays at full scale (0 dBFS) on its own with the song's volume at its default and its compressor
/// at rest: a track meter's 0 dB. Measured through the engine's own render and output stage by HeadlessTests
/// (MixFullScaleIsWhereTheCodecClips), 25 dB below the mix's own 2^31. It adds up: the song's volume halves the mix,
/// the master compressor's make-up gain (its base gain and the post-FX volume) takes it to 0.146 of what it was, and
/// 2^24 after that is full scale (audio_engine.cpp: halved, then up AUDIO_OUTPUT_GAIN_DOUBLINGS, 8).
constexpr int32_t kMixFullScale = 114800000;
constexpr double kOutputFullScale = 2147483647.0; ///< The sound card's: a q31 sample's
constexpr int32_t kClippedPeak = 2145336164;     ///< 0.999 of the output's full scale: it clipped
constexpr double kSilent = -1000;                ///< The dB of nothing at all

/// A magnitude in dB of a full scale; kSilent for none.
double decibels(int32_t magnitude, double fullScale);

/// A name cut to this many characters, but keeping a number at its end, which is often all that tells two tracks apart
/// ("SYNTH 12" in 6 is "SYNT12"), and without spaces at the cut.
std::string fitName(std::string_view name, size_t characters);

/// A meter's level and peak (Mix page design, section 5): up at once, down kFallDbPerSecond; the peak held kHoldSeconds
/// then falling as fast; its number in whole dB rising at once and falling at most every kNumberSeconds; an over (above
/// 0 dB) remembered, at its highest, for kOverSeconds after the last, counted only while not covered (by the banner or
/// the dock).
class Ballistics {
public:
	static constexpr double kFallDbPerSecond = 20;
	static constexpr double kHoldSeconds = 1.5;
	static constexpr double kNumberSeconds = 0.5;
	static constexpr double kOverSeconds = 3;

	struct Shown {
		double level = kSilent; ///< dB
		double peak = kSilent;  ///< Where the peak line is, dB
		std::optional<int> number; ///< The peak, whole dB; none for silence
		std::optional<int> over;   ///< The highest over lately, whole dB (0 or more): none if none
	};
	/// The loudest level since the last update, in dB, at now (seconds, a clock that only goes forward); covered: the
	/// over can't be seen now, so its time doesn't run.
	Shown const& update(double db, double now, bool covered = false);
	Shown const& shown() const { return shown_; }

private:
	Shown shown_{};
	bool started_ = false;
	double at_ = 0, heldAt_ = 0, numberAt_ = 0;
	double over_ = kSilent, overLeft_ = 0;
};

/// How a readout shows: as it should, warning, an alarm, or something wrong a while ago.
enum class Alert : uint8_t { quiet, past, warning, alarm };

/// The audio load's (design, section 6): a warning from 70%, back to quiet under 65; an alarm from 90%, back to a
/// warning under 85.
class LoadAlert {
public:
	Alert update(int percent);

private:
	Alert alert_ = Alert::quiet;
};

/// When the sound card ran dry: an alarm for alarmSeconds after the count last rose, then past until pastSeconds.
/// The first count seen is old, and so is one lower than the last (another run of the engine).
class UnderrunWatch {
public:
	UnderrunWatch(double alarmSeconds, double pastSeconds) : alarmSeconds_(alarmSeconds), pastSeconds_(pastSeconds) {}
	Alert update(uint64_t underruns, double now);

private:
	double alarmSeconds_, pastSeconds_;
	std::optional<uint64_t> count_;
	std::optional<double> rose_;
};

/// When the output clipped (a sample at kClippedPeak): news for holdSeconds after the last.
class ClipWatch {
public:
	explicit ClipWatch(double holdSeconds) : holdSeconds_(holdSeconds) {}
	/// peak: the loudest output sample since the last update, as a magnitude.
	bool update(int32_t peak, double now);
	/// Forgets the last clip: no output to watch.
	void reset() { at_.reset(); }

private:
	double holdSeconds_;
	std::optional<double> at_;
};

} // namespace readout
