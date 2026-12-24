// The sound cards the Codec ring (codec_ring.h) plays to: the EVO 4 (or any ALSA device), and "null", no card at a card's
// pace.
#include "host_audio.h"
#include "definitions.h"
#include "definitions_cxx.hpp"

#include <alsa/asoundlib.h>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <string>

namespace {
constexpr snd_pcm_uframes_t kPeriod = host_audio::Period::kFrames;
constexpr unsigned kCardChannels = host_audio::Period::kChannels;

/// "null": no card, at a card's pace. The player sleeps until each period's time, counted from the first, as a card's
/// clock would hold it.
class NullCard : public host_audio::Card {
public:
	void reset() { frames_ = 0; }
	long take(host_audio::Period& period) override {
		period.frames(); // played as the wait below goes by
		if (frames_ == 0) {
			clock_gettime(CLOCK_MONOTONIC, &start_);
		}
		frames_ += host_audio::Period::kFrames;
		// Whole seconds, then the rest in nanoseconds: no product that overflows, however long it plays.
		uint64_t const ns = (uint64_t)start_.tv_nsec + frames_ % kSampleRate * 1000000000ull / kSampleRate;
		timespec due{.tv_sec = start_.tv_sec + (time_t)(frames_ / kSampleRate) + (time_t)(ns / 1000000000ull),
		             .tv_nsec = (long)(ns % 1000000000ull)};
		while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, nullptr) == EINTR) {
		}
		return host_audio::Period::kFrames;
	}

private:
	timespec start_{};
	uint64_t frames_ = 0; ///< Since reset()
};
NullCard nullCard;

// ALSA's own line on stderr for an error ("ALSA lib ... Cannot get card index for EVO4"), dropped: a caller that tries
// again every few seconds (whyNot given) says it itself, once.
void noAlsaLine(char const* /*file*/, int /*line*/, char const* /*function*/, int /*err*/, char const* /*format*/, ...) {
}

/// An ALSA device: the EVO 4.
class AlsaCard : public host_audio::Card {
public:
	/// False, with the reason in whyNot, or on stderr if that is null, if it can't be opened as the ring needs it.
	bool open(char const* device, std::string* whyNot);

	long take(host_audio::Period& period) override {
		// Waits until the card has room for a period, so that it is copied out of the ring only then. A write that waited
		// for the room would have copied the period a period's time (0.73 ms) before the card needed it, and an engine that
		// rendered it in that time was late (docs/audits/hardware-timing.md, risk 6). What ends the wait early (the card ran
		// dry, or is gone) the write that follows meets too, and handles; so with a card that says nothing for this long.
		constexpr int kLongestWaitMs = 100;
		if (!period.again()) {
			snd_pcm_wait(pcm_, kLongestWaitMs);
		}
		long const n = snd_pcm_writei(pcm_, period.frames(), kPeriod);
		if (n == -EPIPE) {
			snd_pcm_prepare(pcm_);
			return -EPIPE;
		}
		if (n < 0) {
			// What ALSA can't recover from: the card unplugged (-ENODEV).
			gone_ = snd_pcm_recover(pcm_, (int)n, 1) < 0;
			return gone_ ? -ENODEV : -EAGAIN;
		}
		return n;
	}

	void close() override {
		if (!gone_) {
			snd_pcm_drain(pcm_); // not on a card that is gone: there is nothing to wait for
		}
		snd_pcm_close(pcm_);
		pcm_ = nullptr;
	}

private:
	snd_pcm_t* pcm_ = nullptr;
	bool gone_ = false; ///< The player's, then close()'s once it has ended
};
AlsaCard alsaCard;

bool AlsaCard::open(char const* device, std::string* whyNot) {
	gone_ = false;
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
	snd_pcm_hw_params_t* hw;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(pcm_, hw);
	snd_pcm_hw_params_set_access(pcm_, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
	snd_pcm_hw_params_set_format(pcm_, hw, SND_PCM_FORMAT_S32_LE);
	snd_pcm_hw_params_set_channels(pcm_, hw, kCardChannels);
	unsigned rate = kSampleRate;
	snd_pcm_hw_params_set_rate_near(pcm_, hw, &rate, nullptr);
	snd_pcm_uframes_t period = kPeriod;
	snd_pcm_hw_params_set_period_size_near(pcm_, hw, &period, nullptr);
	snd_pcm_uframes_t buffer = kPeriod * 4;
	snd_pcm_hw_params_set_buffer_size_near(pcm_, hw, &buffer);
	err = snd_pcm_hw_params(pcm_, hw);
	if (err < 0 || rate != (unsigned)kSampleRate || period != kPeriod) {
		char const* const why = err < 0 ? snd_strerror(err) : "got other values";
		if (whyNot != nullptr) {
			*whyNot = std::string("won't take ") + std::to_string(kSampleRate) + " Hz in " + std::to_string(kPeriod)
			          + "-frame periods: " + why;
		}
		else {
			std::fprintf(stderr, "host_audio: %s won't take %d Hz in %lu-frame periods (%s)\n", device, kSampleRate,
			             (unsigned long)kPeriod, why);
		}
		snd_pcm_close(pcm_);
		pcm_ = nullptr;
		return false;
	}
	std::printf("host_audio: %s at %u Hz, DMA period %lu frames, card buffer %lu frames, TX ring %d frames\n", device,
	            rate, (unsigned long)period, (unsigned long)buffer, SSI_TX_BUFFER_NUM_SAMPLES);
	return true;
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
		nullCard.reset();
		return startOn(nullCard);
	}
	return alsaCard.open(device, whyNot) && startOn(alsaCard);
}
} // namespace host_audio
