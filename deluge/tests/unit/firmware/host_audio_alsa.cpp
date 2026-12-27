// The sound card the Codec ring (codec_ring.h) plays to: an ALSA device of any shape, named or found among the USB
// interfaces plugged in (host_audio::kAnyInterface), or "null", no card at a card's pace (null_card.h).
#include "host_audio.h"
#include "card_pace.h"
#include "null_card.h"
#include "paced_takes.h"
#include "rate_converter.h"
#include "track_ring.h"
#include "definitions.h"
#include "definitions_cxx.hpp"

#include <alsa/asoundlib.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace {
constexpr snd_pcm_uframes_t kPeriod = host_audio::Period::kFrames;
constexpr unsigned kRingChannels = host_audio::Period::kChannels;

host_audio::NullCard nullCard; // "null"
unsigned wantedCardFrames = host_audio::kCardFrames; // host_audio::setCardFrames()

// ALSA's own line on stderr for an error ("ALSA lib ... Cannot get card index for EVO4"), dropped: a caller that tries
// again every few seconds (whyNot given) says it itself, once.
void noAlsaLine(char const* /*file*/, int /*line*/, char const* /*function*/, int /*err*/, char const* /*format*/, ...) {
}

/// How a card takes its frames.
struct Shape {
	snd_pcm_format_t format = SND_PCM_FORMAT_S32_LE;
	unsigned channels = kRingChannels;
	unsigned rate = kSampleRate;
	unsigned otherRate = 0; ///< Of the two it is played at, the one it isn't now but could be; 0: none
	snd_pcm_uframes_t period = kPeriod; ///< The card's own, between two of its interrupts
	[[nodiscard]] bool isConverted() const { return rate != (unsigned)kSampleRate; }
	/// It takes several of the ring's periods in one go, if it is let (paced_takes.h).
	[[nodiscard]] bool isPaced() const { return period > kPeriod; }
	/// As the ring's periods are (the EVO 4's shape): written as they come.
	[[nodiscard]] bool isTheRings() const {
		return format == SND_PCM_FORMAT_S32_LE && channels == kRingChannels && !isConverted();
	}
	/// The buffer asked for.
	[[nodiscard]] snd_pcm_uframes_t buffer() const {
		return isConverted() || isPaced() ? host_audio::cardBuffer(rate, (unsigned)period) : wantedCardFrames;
	}
};

std::string kiloHertz(unsigned rate) {
	char text[32];
	std::snprintf(text, sizeof(text), "%g", rate / 1000.0);
	return text;
}

/// The name in words that have to fit the HDMI screen's banner (38 characters).
std::string shortName(std::string name) {
	constexpr size_t kLongest = 9;
	name.resize(std::min(name.size(), kLongest));
	name.resize(name.find_last_not_of(' ') + 1);
	return name;
}

/// An interface at a rate that DeluQ doesn't play at.
std::string atAnotherRate(std::string const& name, unsigned rate) {
	return shortName(name) + " at " + kiloHertz(rate) + " kHz: set " + kiloHertz(kSampleRate) + " or "
	       + kiloHertz(host_audio::RateConverter::kTo);
}

/// A rate that a device was found to run at, whatever it was opened at: what it is opened at next.
struct {
	std::string device;
	unsigned rate = 0;
} foundAt;

/// Asks an open device for its shape: at the engine's rate, or at 48 kHz if it hasn't that; the best sample format of those
/// written here, with as many channels as it has in that; in the ring's periods, or the shortest it has. Nothing is set on
/// the device. If the ring can't be played to it, false with the reason in whyNot, and whether it is the rate.
bool askShape(snd_pcm_t* pcm, std::string const& device, std::string const& name, Shape& shape, std::string& whyNot, bool& isRate) {
	isRate = false;
	snd_pcm_hw_params_t* hw;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(pcm, hw);
	auto const has = [&](unsigned rate) { return snd_pcm_hw_params_test_rate(pcm, hw, rate, 0) >= 0; };
	unsigned rate = kSampleRate;
	unsigned otherRate = host_audio::RateConverter::kTo;
	if (foundAt.device == device && foundAt.rate == otherRate) {
		std::swap(rate, otherRate);
	}
	if (!has(rate)) {
		std::swap(rate, otherRate);
	}
	if (!has(rate)) {
		unsigned lowest = 0;
		unsigned highest = 0;
		snd_pcm_hw_params_get_rate_min(hw, &lowest, nullptr);
		snd_pcm_hw_params_get_rate_max(hw, &highest, nullptr);
		isRate = true;
		whyNot = lowest == highest ? atAnotherRate(name, lowest)
		                           : shortName(name) + " has no " + kiloHertz(kSampleRate) + " or "
		                                 + kiloHertz(host_audio::RateConverter::kTo) + " kHz";
		return false;
	}
	otherRate = has(otherRate) ? otherRate : 0;
	// The most a card is asked for. A device that isn't a card's own ("plughw:", "default") says it takes thousands.
	constexpr unsigned kMostChannels = 64;
	snd_pcm_format_mask_t* only;
	snd_pcm_format_mask_alloca(&only);
	for (snd_pcm_format_t const format : {SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_S24_3LE, SND_PCM_FORMAT_S16_LE}) {
		snd_pcm_hw_params_any(pcm, hw);
		snd_pcm_format_mask_none(only);
		snd_pcm_format_mask_set(only, format);
		unsigned channels = 0;
		if (snd_pcm_hw_params_set_rate(pcm, hw, rate, 0) < 0
		    || snd_pcm_hw_params_set_format_mask(pcm, hw, only) < 0
		    || snd_pcm_hw_params_get_channels_max(hw, &channels) < 0 || channels < 2) {
			continue;
		}
		shape = {.format = format,
		         .channels = channels > kMostChannels ? kRingChannels : channels,
		         .rate = rate,
		         .otherRate = otherRate};
		constexpr snd_pcm_uframes_t kLongestPeriod = 1024; // 23 ms
		while (shape.period <= kLongestPeriod && snd_pcm_hw_params_test_period_size(pcm, hw, shape.period, 0) < 0) {
			shape.period *= 2;
		}
		if (shape.period <= kLongestPeriod) {
			return true;
		}
		snd_pcm_uframes_t shortest = 0;
		snd_pcm_hw_params_get_period_size_min(hw, &shortest, nullptr);
		whyNot = "won't play in periods of " + std::to_string(kPeriod) + " to " + std::to_string(kLongestPeriod)
		         + " frames (its shortest is " + std::to_string(shortest) + ")";
		return false;
	}
	whyNot = "no two outputs in a sample format DeluQ writes (S32_LE, S24_3LE, S16_LE)";
	return false;
}

int64_t steadyNs() {
	return std::chrono::nanoseconds(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// An ALSA device.
class AlsaCard : public host_audio::Card {
public:
	/// False, with the reason in whyNot, or on stderr if that is null, if it can't be opened as the ring needs it.
	/// name: the card's, for people. isRate: whether the reason is its rate.
	bool open(char const* device, std::string const& name, std::string* whyNot, bool& isRate);

	long take(host_audio::Period& period) override {
		// Waits until the card has room for a period, so that it is copied out of the ring only then. A write that waited
		// for the room would have copied the period a period's time (0.73 ms) before the card needed it, and an engine that
		// rendered it in that time was late (docs/audits/hardware-timing.md, risk 6). What ends the wait early (the card ran
		// dry, or is gone) the write that follows meets too, and handles.
		if (!period.again()) {
			sent_ = 0;
			if (shape_.isPaced()) {
				if (int64_t const due = takes_.due(); due > steadyNs()) {
					std::this_thread::sleep_until(std::chrono::steady_clock::time_point{std::chrono::nanoseconds{due}});
				}
			}
		}
		if (!period.again() || full_) {
			if (snd_pcm_wait(pcm_, kLongestWaitMs) == 0) { // no room in all that time, and no error
				return ++silentWaits_ < kSilentWaits ? -EAGAIN : lost();
			}
			silentWaits_ = 0;
		}
		if (shape_.isPaced() && !period.again()) {
			takes_.taking(steadyNs());
		}
		// Never waits (the device is non-blocking). A write may take a part: the rest goes at the next offer.
		void const* const frames = shape_.isTheRings() ? period.frames() : laidOut(period);
		long const n = snd_pcm_writei(pcm_, static_cast<uint8_t const*>(frames) + sent_ * frameBytes_, frames_ - sent_);
		full_ = n >= 0 || n == -EAGAIN;
		if (n > 0) {
			failures_ = 0;
			sent_ += (size_t)n;
			return sent_ == frames_ ? (long)kPeriod : -EAGAIN;
		}
		if (++failures_ == kMostFailures) {
			return lost();
		}
		if (n == -EPIPE) {
			return snd_pcm_prepare(pcm_) < 0 ? lost() : -EPIPE;
		}
		// What ALSA can't recover from: the card unplugged (-ENODEV).
		return full_ || snd_pcm_recover(pcm_, (int)n, 1) >= 0 ? -EAGAIN : lost();
	}

	void close() override {
		// Not on a card that is gone: there is nothing to wait for. Else what it has is played out (up to 6 ms), but a card
		// that says nothing any more isn't waited for longer than this.
		if (!gone_ && snd_pcm_drain(pcm_) == -EAGAIN) {
			constexpr int kLongestDrainMs = 100;
			for (int ms = 0; ms < kLongestDrainMs && snd_pcm_state(pcm_) == SND_PCM_STATE_DRAINING; ms++) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}
		snd_pcm_close(pcm_);
		pcm_ = nullptr;
	}

	[[nodiscard]] Shape const& shape() const { return shape_; }
	/// Its buffer as ALSA gave it, in frames of its own; 0 with none open.
	[[nodiscard]] unsigned bufferFrames() const { return pcm_ != nullptr ? bufferFrames_ : 0; }

	/// The pairs of outputs for tracks: none with four, since on the EVO 4 the second two are its loopback.
	[[nodiscard]] unsigned trackPairs() const {
		return shape_.channels <= 4 ? 0 : std::min((shape_.channels - 2) / 2, host_audio::TrackRing::kMaxPairs);
	}

	/// And host_audio::framesInCard()'s. In frames of the ring, as the card clock counts them: a converted card's own made so,
	/// and with them what the converter holds.
	long queued() override {
		snd_pcm_sframes_t frames = 0;
		if (pcm_ == nullptr || snd_pcm_delay(pcm_, &frames) != 0) {
			return -1;
		}
		return shape_.isConverted() ? std::lround(double(frames) * kSampleRate / shape_.rate + converter_.held()) : long(frames);
	}

private:
	static constexpr int kLongestWaitMs = 100;
	static constexpr int kSilentWaits = 5;   ///< In a row, half a second: the card says nothing any more. Its stalls are 3 ms
	static constexpr int kMostFailures = 8;  ///< Writes that failed in a row, with no frame taken between: it won't play again

	/// Given up, though it may still be plugged in: the player ends, and the keeper closes it and looks for a card again.
	long lost() {
		gone_ = true;
		return -ENODEV;
	}

	/// The period as the card takes it: the mix, then each track pair, and the other channels as open() left them, silent.
	void const* laidOut(host_audio::Period& period) {
		if (!period.again()) { // else it is as it was laid out for the card the first time
			int32_t const* const mix = period.frames();
			switch (sampleBytes_) {
			case 4: layOut<4>(mix, period.place()); break;
			case 3: layOut<3>(mix, period.place()); break;
			default: layOut<2>(mix, period.place()); break;
			}
		}
		else {
			period.frames(); // offered again: the levels count it
		}
		return laidOut_.data();
	}
	template <size_t Bytes>
	void layOut(int32_t const* mix, uint32_t place) {
		if (shape_.isConverted()) {
			frames_ = converter_.begin();
		}
		// The mix is copied by now: its tracks, which the engine wrote after it, are the likelier to be there.
		host_audio::TrackRing& tracks = host_audio::trackRing();
		unsigned const pairs = tracks.pairs();
		bool const whole = pairs > 0 && tracks.take(place);
		layOutPair<Bytes>(0, [&](size_t i) { return mix[i * kRingChannels]; }, [&](size_t i) { return mix[i * kRingChannels + 1]; });
		for (unsigned pair = 0; pair < pairs; pair++) {
			int32_t const* const samples = tracks.pair(pair, place);
			if (whole) {
				layOutPair<Bytes>(pair + 1, [&](size_t i) { return host_audio::TrackRing::load(&samples[i * 2]); },
				                  [&](size_t i) { return host_audio::TrackRing::load(&samples[i * 2 + 1]); });
			}
			else {
				layOutPair<Bytes>(pair + 1, [](size_t) { return 0; }, [](size_t) { return 0; });
			}
		}
	}
	/// Two channels of the period, left(i) and right(i) for each frame.
	template <size_t Bytes, typename Left, typename Right>
	void layOutPair(unsigned pair, Left left, Right right) {
		if (shape_.isConverted()) {
			int32_t converted[host_audio::RateConverter::kMostOut * 2];
			converter_.pair(pair, left, right, converted);
			putPair<Bytes>(pair, frames_, [&](size_t i) { return converted[i * 2]; }, [&](size_t i) { return converted[i * 2 + 1]; });
		}
		else {
			putPair<Bytes>(pair, kPeriod, left, right);
		}
	}
	template <size_t Bytes, typename Left, typename Right>
	void putPair(unsigned pair, size_t frames, Left left, Right right) {
		uint8_t* to = laidOut_.data() + pair * 2 * Bytes;
		size_t const step = frameBytes_; // in locals, or they are read again after every byte written
		for (size_t i = 0; i < frames; i++, to += step) {
			put<Bytes>(to, left(i));
			put<Bytes>(to + Bytes, right(i));
		}
	}
	/// Little-endian, as this machine is: the sample's top bytes are its last. The rest are left out, as the master recorder
	/// does for its 24 bits.
	template <size_t Bytes>
	static void put(uint8_t* to, int32_t sample) {
		std::memcpy(to, reinterpret_cast<uint8_t const*>(&sample) + sizeof(int32_t) - Bytes, Bytes);
	}

	snd_pcm_t* pcm_ = nullptr;
	Shape shape_{};
	unsigned bufferFrames_ = 0;
	size_t sampleBytes_ = 0;
	size_t frameBytes_ = 0;
	host_audio::RateConverter converter_;
	std::vector<uint8_t> laidOut_; ///< A period in the card's shape, if that isn't the ring's
	// take()'s, from one offer to the next.
	size_t frames_ = kPeriod; ///< The period's, as the card takes them
	size_t sent_ = 0;         ///< Those it has taken
	host_audio::PacedTakes takes_;
	bool full_ = false;   ///< The last write found no room for all of it: the next offer waits, though it is the same period
	int silentWaits_ = 0;
	int failures_ = 0;
	bool gone_ = false; ///< The player's, then close()'s once it has ended
};
AlsaCard alsaCard;

bool AlsaCard::open(char const* device, std::string const& name, std::string* whyNot, bool& isRate) {
	gone_ = full_ = false;
	frames_ = kPeriod;
	sent_ = 0;
	takes_ = {};
	silentWaits_ = failures_ = 0;
	isRate = false;
	if (whyNot != nullptr) {
		snd_lib_error_set_handler(&noAlsaLine);
	}
	int err = snd_pcm_open(&pcm_, device, SND_PCM_STREAM_PLAYBACK, 0);
	if (whyNot != nullptr) {
		snd_lib_error_set_handler(nullptr); // ALSA's own again
	}
	if (err < 0) {
		if (whyNot != nullptr) {
			*whyNot = snd_strerror(err);
		}
		else {
			std::fprintf(stderr, "host_audio: open %s: %s\n", device, snd_strerror(err));
		}
		pcm_ = nullptr;
		return false;
	}
	if (std::string reason; !askShape(pcm_, device, name, shape_, reason, isRate)) {
		if (whyNot != nullptr) {
			*whyNot = reason;
		}
		else {
			std::fprintf(stderr, "host_audio: %s: %s\n", device, reason.c_str());
		}
		snd_pcm_close(pcm_);
		pcm_ = nullptr;
		return false;
	}
	sampleBytes_ = (size_t)snd_pcm_format_physical_width(shape_.format) / 8;
	frameBytes_ = sampleBytes_ * shape_.channels;
	size_t const mostFrames = shape_.isConverted() ? host_audio::RateConverter::kMostOut : kPeriod;
	laidOut_.assign(shape_.isTheRings() ? 0 : frameBytes_ * mostFrames, 0);
	if (shape_.isConverted()) {
		converter_.start(1 + trackPairs());
	}
	snd_pcm_hw_params_t* hw;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(pcm_, hw);
	snd_pcm_hw_params_set_access(pcm_, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
	snd_pcm_hw_params_set_format(pcm_, hw, shape_.format);
	snd_pcm_hw_params_set_channels(pcm_, hw, shape_.channels);
	unsigned rate = shape_.rate;
	snd_pcm_hw_params_set_rate_near(pcm_, hw, &rate, nullptr);
	snd_pcm_uframes_t period = shape_.period;
	snd_pcm_hw_params_set_period_size_near(pcm_, hw, &period, nullptr);
	snd_pcm_uframes_t buffer = shape_.buffer();
	snd_pcm_hw_params_set_buffer_size_near(pcm_, hw, &buffer);
	err = snd_pcm_hw_params(pcm_, hw);
	bool const other = rate != shape_.rate || period != shape_.period;
	if (err >= 0 && !other && (shape_.isConverted() || shape_.isPaced())) {
		// Woken only when there is room for a whole period, so that none is taken from the engine before it can go. And a card
		// that is paced starts when its buffer is full, since it is filled hardly faster than it plays.
		snd_pcm_sw_params_t* sw;
		snd_pcm_sw_params_alloca(&sw);
		snd_pcm_sw_params_current(pcm_, sw);
		snd_pcm_sw_params_set_avail_min(pcm_, sw, mostFrames);
		if (shape_.isPaced()) {
			snd_pcm_sw_params_set_start_threshold(pcm_, sw, buffer - mostFrames);
		}
		err = snd_pcm_sw_params(pcm_, sw);
	}
	if (err < 0 || other) {
		char const* const why = err < 0 ? snd_strerror(err) : "got other values";
		if (whyNot != nullptr) {
			*whyNot = "won't take " + std::to_string(shape_.rate) + " Hz in " + std::to_string(shape_.period)
			          + "-frame periods: " + why;
		}
		else {
			std::fprintf(stderr, "host_audio: %s won't take %u Hz in %lu-frame periods (%s)\n", device, shape_.rate,
			             (unsigned long)shape_.period, why);
		}
		snd_pcm_close(pcm_);
		pcm_ = nullptr;
		return false;
	}
	bufferFrames_ = (unsigned)buffer;
	snd_pcm_nonblock(pcm_, 1); // from here on a card that hangs holds neither the player nor the stop
	std::string special =
	    shape_.isTheRings() ? "" : ", " + std::to_string(shape_.channels) + " channels of " + snd_pcm_format_name(shape_.format);
	if (shape_.isConverted()) {
		special += ", converted from " + std::to_string(kSampleRate) + " Hz";
	}
	if (shape_.isPaced()) {
		special += ", the shortest period it has: heard later than with " + std::to_string(kPeriod);
	}
	std::printf("host_audio: %s at %u Hz, DMA period %lu frames, card buffer %lu frames, TX ring %d frames%s\n", device,
	            rate, (unsigned long)period, (unsigned long)buffer, SSI_TX_BUFFER_NUM_SAMPLES, special.c_str());
	return true;
}

/// A device that a USB interface plays through.
struct Interface {
	std::string device; ///< ALSA's name for it, "hw:XR18"
	std::string name;   ///< The card's, for people
	unsigned outputs = 0;
	std::string whyNot{}; ///< Why it can't play, once that is known
	bool isRate = false;  ///< Whether that is its rate
};

/// The USB interfaces plugged in that have a playback device. Each card's controls are opened to be read only, for its
/// name and its devices: nothing is changed.
std::vector<Interface> interfaces() {
	std::vector<Interface> found;
	for (int card = -1; snd_card_next(&card) == 0 && card >= 0;) {
		snd_ctl_t* ctl = nullptr;
		if (snd_ctl_open(&ctl, ("hw:" + std::to_string(card)).c_str(), SND_CTL_READONLY) < 0) {
			continue;
		}
		snd_ctl_card_info_t* info;
		snd_ctl_card_info_alloca(&info);
		if (snd_ctl_card_info(ctl, info) == 0 && std::string(snd_ctl_card_info_get_driver(info)) == "USB-Audio") {
			snd_pcm_info_t* pcm;
			snd_pcm_info_alloca(&pcm);
			for (int device = -1; snd_ctl_pcm_next_device(ctl, &device) == 0 && device >= 0;) {
				snd_pcm_info_set_device(pcm, (unsigned)device);
				snd_pcm_info_set_subdevice(pcm, 0);
				snd_pcm_info_set_stream(pcm, SND_PCM_STREAM_PLAYBACK);
				if (snd_ctl_pcm_info(ctl, pcm) == 0) {
					std::string const id = snd_ctl_card_info_get_id(info);
					found.push_back({.device = "hw:" + id + (device > 0 ? "," + std::to_string(device) : ""),
					                 .name = snd_ctl_card_info_get_name(info)});
				}
			}
		}
		snd_ctl_close(ctl);
	}
	return found;
}

/// Finds the outputs this interface would play with, or why it can't. It isn't waited for if it is in use.
void measure(Interface& interface) {
	snd_pcm_t* pcm = nullptr;
	snd_lib_error_set_handler(&noAlsaLine);
	int const err = snd_pcm_open(&pcm, interface.device.c_str(), SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
	snd_lib_error_set_handler(nullptr);
	if (err < 0) {
		interface.whyNot = snd_strerror(err);
		return;
	}
	Shape shape;
	if (askShape(pcm, interface.device, interface.name, shape, interface.whyNot, interface.isRate)) {
		interface.outputs = shape.channels;
	}
	snd_pcm_close(pcm);
}

/// The interface at another rate that the last start met (host_audio::wrongRate()), or nothing.
std::string refusedForRate;
std::string playingName;   ///< The card's that plays, for people
std::string playingDevice; ///< And ALSA's for it

/// Opens the interface with the most outputs, or the next if it won't open. One alone is opened at once, as a device
/// that is named is.
bool openAnyInterface(std::string& whyNot) {
	std::vector<Interface> found = interfaces();
	if (found.size() > 1) {
		std::ranges::for_each(found, &measure);
		std::ranges::stable_sort(found, std::ranges::greater{}, &Interface::outputs);
	}
	bool opened = false;
	for (Interface& interface : found) {
		if (interface.whyNot.empty()
		    && alsaCard.open(interface.device.c_str(), interface.name, &interface.whyNot, interface.isRate)) {
			playingName = interface.name;
			playingDevice = interface.device;
			opened = true;
			break;
		}
	}
	std::string refused;
	for (Interface const& interface : found) {
		if (!interface.whyNot.empty()) {
			refused += (refused.empty() ? "" : "; ") + (interface.isRate ? "" : interface.name + ": ") + interface.whyNot;
			if (!opened && interface.isRate && refusedForRate.empty()) {
				refusedForRate = interface.whyNot;
			}
		}
	}
	if (opened && !refused.empty()) {
		std::printf("host_audio: passed over: %s\n", refused.c_str());
	}
	whyNot = found.empty() ? "no USB sound card is plugged in" : refused;
	return opened;
}

/// Whether the card that plays takes its frames as fast as it should. On the thread that starts the card, which reads the
/// player's counts.
host_audio::CardPace pace;

/// How far off its own rate the card is, in words that fit as well: "EVO4 plays 9.8 % slow".
std::string offItsRate(std::string const& name, double ppm) {
	double const percent = std::abs(ppm) * 1e-4;
	char text[32];
	std::snprintf(text, sizeof(text), percent < 9.95 ? "%.1f" : "%.0f", percent);
	return shortName(name) + " plays " + text + " % " + (ppm < 0 ? "slow" : "fast");
}
/// Whether the card that plays is off its rate with a shorter buffer than the default, which is asked for instead.
bool shorterBufferFailed() {
	return pace.offPpm() != 0 && alsaCard.shape().buffer() < host_audio::kCardFrames;
}
} // namespace

namespace host_audio {
bool start(char const* device, std::string* whyNot) {
	if (playing()) {
		if (whyNot != nullptr) {
			*whyNot = "playing already";
		}
		return false; // the card open stays as it is: stop() first
	}
	if (std::string(device) == "null") {
		std::printf("host_audio: no sound card (null), played at %d Hz in %lu-frame periods\n", kSampleRate,
		            (unsigned long)kPeriod);
		trackRing().start(0, 0);
		return startOn(nullCard);
	}
	refusedForRate.clear();
	if (std::string(device) == kAnyInterface) {
		std::string reason;
		if (!openAnyInterface(reason)) {
			if (whyNot != nullptr) {
				*whyNot = reason;
			}
			else {
				std::fprintf(stderr, "host_audio: %s\n", reason.c_str());
			}
			return false;
		}
	}
	else {
		std::string const name = std::string(device).substr(std::string(device).find(':') + 1); // "hw:XR18"
		bool isRate = false;
		if (!alsaCard.open(device, name, whyNot, isRate)) {
			if (isRate && whyNot != nullptr) {
				refusedForRate = *whyNot;
			}
			return false;
		}
		playingName = name;
		playingDevice = device;
	}
	pace.start(alsaCard.shape().rate, double(kPeriod) * alsaCard.shape().rate / kSampleRate);
	host_audio::trackRing().start(alsaCard.trackPairs(), uint32_t((int32_t*)getTxBufferCurrentPlace() - getTxBufferStart()) / 2);
	return startOn(alsaCard);
}

std::string const& wrongRate() {
	static std::string words; // the last answer: this is asked between any two slices of the main loop
	if (!playing()) {
		return refusedForRate;
	}
	words.clear();
	if (alsaCard.bufferFrames() == 0) {
		return words; // no card, or a test's: their pace is nobody's fault
	}
	Stats const stats = getStats();
	pace.read(clockNow(), stats.periods, stats.underruns);
	if (unsigned const rate = pace.otherRate(); rate != 0) {
		Shape const& shape = alsaCard.shape();
		if (rate == shape.otherRate) {
			// openAgain() has it
		}
		else if (rate == (unsigned)kSampleRate || rate == RateConverter::kTo) { // and says it has nothing but what it isn't at
			words = shortName(playingName) + " is at " + kiloHertz(rate) + " kHz: set it to " + kiloHertz(shape.rate);
		}
		else {
			words = atAnotherRate(playingName, rate);
		}
	}
	else if (double const ppm = pace.offPpm(); ppm != 0 && !shorterBufferFailed()) { // else it is mended, not told
		words = offItsRate(playingName, ppm) + ": replug it";
	}
	return words;
}

bool openAgain(std::string& why) {
	if (!playing() || alsaCard.bufferFrames() == 0) {
		return false;
	}
	if (unsigned const rate = pace.otherRate(); rate != 0 && rate == alsaCard.shape().otherRate) {
		foundAt = {.device = playingDevice, .rate = rate};
		why = shortName(playingName) + " is at " + kiloHertz(rate) + " kHz, not the " + kiloHertz(alsaCard.shape().rate)
		      + " it was opened at" + (rate == RateConverter::kTo ? ": DeluQ converts to that" : "");
		return true;
	}
	if (shorterBufferFailed()) {
		why = offItsRate(playingName, pace.offPpm()) + " with a buffer of " + std::to_string(cardFrames()) + " frames: "
		      + std::to_string(kCardFrames) + " from now on";
		wantedCardFrames = kCardFrames;
		return true;
	}
	return false;
}

unsigned cardFramesFrom(std::string const& setting, std::string& refused) {
	refused.clear();
	for (unsigned const frames : {kCardFrames, 96u, 64u}) {
		if (setting == std::to_string(frames)) {
			return frames;
		}
	}
	refused = "\"" + setting + "\" is no sound card buffer DeluQ plays with (128, 96, or 64 for a test), so " + std::to_string(kCardFrames) + " it is";
	return kCardFrames;
}

void setCardFrames(unsigned frames) {
	wantedCardFrames = frames;
}

unsigned cardFrames() {
	return playing() ? alsaCard.bufferFrames() : 0;
}

unsigned trackPairs() {
	return playing() ? trackRing().pairs() : 0;
}

long framesInCard() {
	return alsaCard.queued();
}
} // namespace host_audio
