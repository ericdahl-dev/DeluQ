// The WAV take on the Push and the HDMI screen (docs/ux/master-record.md): the combo starts and stops the master
// recorder (../firmware/master_record.h), and what it is doing becomes the Push's WAV tag, banners and Setup LED, and
// the HDMI screen's WAV block. Pure, no I/O: the recorder is behind Control, so SurfaceTests runs it with a fake.
// On the surface runner's thread.
#pragma once
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace surface::take {

enum class State : uint8_t { idle, starting, recording, stopping, error }; ///< SharedMirror::recState's numbers
enum class Error : uint8_t { none, cantCreate, diskFull, sizeCap };         ///< SharedMirror::recError's numbers

/// The master recorder, as the take drives it (master_record::Recorder in the engine).
class Control {
public:
	struct Status {
		bool recording;
		Error stopped;      ///< Why the take stopped by itself, or none
		uint64_t frames;    ///< In the file so far
		uint32_t dropped;   ///< Frames dropped (the disk too slow), in the file as silence
		uint64_t lastGapAt; ///< Where the last gap begins, in frames
	};
	virtual ~Control() = default;
	/// Starts a file; false if it couldn't be made (status().stopped says so).
	virtual bool start() = 0;
	/// Asks for the file to be finished, and returns at once: status().recording turns false once it is (its frames
	/// and why it stopped then final). Never waits on the disk: the surface's thread calls it.
	virtual void stop() = 0;
	virtual Status status() = 0;
	/// The file's name, e.g. DELUQ-20261221-213405.WAV, of the take last started.
	virtual std::string name() = 0;
};

/// The elapsed time of frames at 44.1 kHz (section 3.2): M:SS under an hour, then H:MM:SS, rounded down.
std::string elapsed(uint64_t frames);

/// What the screens show.
struct View {
	State state = State::idle;
	bool gap = false;   ///< Frames dropped in this take
	Error error = Error::none;
	uint64_t frames = 0;
	std::string stem;   ///< The file's name without .WAV
	std::string detail; ///< The HDMI block's line 2 in error: CAN'T MAKE THE FILE, or WAV SAVED <T>
};

/// The Setup button's LED with no take under way, or none at all: dim 16, as it always does something, and 127 while
/// held (docs/ux/push-button-leds.md section 3.2).
uint8_t idleSetupLed(bool held);

class Take {
public:
	explicit Take(Control& control, std::function<void(std::string const&)> log = {});
	/// The combo pressed (Core's Output::wavCombo), at now (seconds, steady).
	void combo(double now);
	/// At the surface's model update (10 Hz): the recorder's status, so a gap, a full disk or the 4 GB limit shows, and
	/// a stop asked for becomes WAV SAVED once the file is finished.
	void update(double now);

	View const& view() const { return view_; }
	/// The banner now (section 3.3), or empty.
	std::string banner(double now) const { return now < bannerUntil_ ? banner_ : std::string(); }
	/// The Setup button's LED (CC 30) now (section 4.2, as docs/ux/push-button-leds.md section 3.2 changes it): the
	/// take's pattern while it is not idle (127, 16 or 0), else idleSetupLed(held).
	uint8_t setupLed(double now, bool held) const;

	static constexpr double kTooSoonSeconds = 1.0;
	static constexpr double kErrorSeconds = 5.0;
	static constexpr double kGapBannerEverySeconds = 10.0;

private:
	void show(std::string text, double seconds, double now);
	void finished(uint64_t frames, Error error, double now);
	void say(std::string const& line) const;
	Control& control_;
	std::function<void(std::string const&)> log_;
	View view_;
	double startedAt_ = 0;
	double errorAt_ = 0;
	double gapBannerAt_ = -1e9;
	uint32_t droppedSeen_ = 0;
	std::string banner_;
	double bannerUntil_ = 0;
};

/// RGB565, red in the top 5 bits, 960 x 160: the Push's picture.
using Pixels = std::span<uint16_t>;
/// The WAV tag (section 4.1), at x 0-151, y 0-19, over what is drawn.
void drawTag(Pixels pixels, View const& view);
/// The Mix page's song name moved right of the tag (x 160, cut to 15 characters), when a tag shows.
void drawSongBesideTag(Pixels pixels, std::string_view song);
/// The surface's message banner (y 44-71, full width, framed), text at 3x.
void drawBanner(Pixels pixels, std::string_view text);
/// The OLED image (128 x 48, 6 rows of 128 bytes, bit n the nth pixel down) white on black at 3x, centered: the Push
/// display's OLED view, as a picture the tag and a banner can go over.
void drawOled(Pixels pixels, std::span<uint8_t const, 768> oled);

} // namespace surface::take
