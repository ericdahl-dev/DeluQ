#include "fake_alsa.h"
#include <alsa/asoundlib.h>
#include "OSLikeStuff/timers_interrupts/clock_type.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <chrono>
#include <thread>
#include <utility>

// The player's calls come between its thread's start and its end, so no lock: ThreadSanitizer would say if it weren't so.
namespace {
fake_alsa::Script script;
std::vector<std::string> callsMade;
size_t written = 0;
char thePcm; // what a snd_pcm_t* points to
char theCtl; // and a snd_ctl_t*
fake_alsa::Card theOpenCard;              // the card the PCM is of
fake_alsa::Card theCtlCard;               // the card the controls are of
snd_pcm_format_t theFormat = SND_PCM_FORMAT_UNKNOWN;
unsigned theChannels = 0;
std::vector<unsigned char> lastWritten;
std::vector<unsigned char> allTaken;
bool nonblocking = false;
bool isSilent() {
	return script.fallsSilent && written >= script.writes.size();
}
/// What waits for a card that says nothing gives up after this.
long waitInVain() {
	if (nonblocking) {
		return -EAGAIN;
	}
	std::this_thread::sleep_for(std::chrono::seconds(2));
	return -EIO;
}
std::chrono::steady_clock::time_point paceStart;
std::atomic<uint64_t> itsTicks{0};
double itsTicksLeft = 0;

/// The card a device's name is of: "hw:XR18", "hw:XR18,0" or "hw:1".
fake_alsa::Card const* cardOf(std::string device) {
	device = device.substr(device.find(':') + 1);
	device = device.substr(0, device.find(','));
	for (size_t i = 0; i < script.cards.size(); i++) {
		if (device == script.cards[i].id || device == std::to_string(i)) {
			return &script.cards[i];
		}
	}
	return nullptr;
}
fake_alsa::Shape const* shapeIn(snd_pcm_format_t format) {
	for (auto const& shape : theOpenCard.shapes) {
		if (shape.format == format) {
			return &shape;
		}
	}
	return nullptr;
}
void note(std::string call) {
	callsMade.push_back(std::move(call));
}
} // namespace

namespace fake_alsa {
void start(Script with) {
	script = std::move(with);
	written = 0;
	callsMade.clear();
	callsMade.reserve(256);
	lastWritten.clear();
	allTaken.clear();
	nonblocking = false;
}
uint64_t ticks() {
	return itsTicks;
}
std::vector<unsigned char> const& taken() {
	return allTaken;
}
std::vector<unsigned char> const& lastPeriod() {
	return lastWritten;
}
std::vector<std::string> const& calls() {
	return callsMade;
}
} // namespace fake_alsa

extern "C" {
int snd_pcm_open(snd_pcm_t** pcm, char const* name, snd_pcm_stream_t stream, int mode) {
	note(std::string("open ") + name + (stream == SND_PCM_STREAM_PLAYBACK ? " playback " : " capture ")
	     + std::to_string(mode));
	if (script.openResult < 0) {
		return script.openResult;
	}
	theOpenCard = {};
	if (!script.cards.empty()) {
		fake_alsa::Card const* const card = cardOf(name);
		if (card == nullptr || !card->playback) {
			return -ENOENT;
		}
		if (card->openResult < 0) {
			return card->openResult;
		}
		theOpenCard = *card;
	}
	paceStart = std::chrono::steady_clock::now();
	*pcm = reinterpret_cast<snd_pcm_t*>(&thePcm);
	return 0;
}
int snd_pcm_close(snd_pcm_t*) {
	note("close");
	return 0;
}
int snd_pcm_drain(snd_pcm_t*) {
	note("drain");
	return nonblocking ? -EAGAIN : isSilent() ? int(waitInVain()) : 0; // -EAGAIN: under way
}
int snd_pcm_drop(snd_pcm_t*) {
	note("drop");
	return 0;
}
// Asked while a drain that doesn't wait goes on.
snd_pcm_state_t snd_pcm_state(snd_pcm_t*) {
	return isSilent() ? SND_PCM_STATE_DRAINING : SND_PCM_STATE_SETUP;
}
int snd_pcm_nonblock(snd_pcm_t*, int nonblock) {
	nonblocking = nonblock != 0;
	return 0;
}
int snd_pcm_prepare(snd_pcm_t*) {
	note("prepare");
	return script.prepareResult;
}
int snd_pcm_wait(snd_pcm_t*, int timeout) {
	note("wait " + std::to_string(timeout));
	if (isSilent()) {
		std::this_thread::sleep_for(std::chrono::milliseconds(timeout));
		return 0;
	}
	return 1;
}
snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t*, void const* data, snd_pcm_uframes_t frames) {
	note("write " + std::to_string(frames));
	auto const* const bytes = static_cast<unsigned char const*>(data);
	lastWritten.assign(bytes, bytes + frames * theChannels * (size_t)snd_pcm_format_physical_width(theFormat) / 8);
	if (script.pace > 0) {
		std::this_thread::sleep_until(paceStart + std::chrono::duration<double>(double((written + 1) * frames) / script.pace));
	}
	if (isSilent()) {
		return waitInVain();
	}
	long const answer = std::min(written < script.writes.size() ? script.writes[written++] : script.then, long(frames));
	if (answer > 0 && script.byItself > 0) {
		itsTicksLeft += double(answer) / script.byItself * DELUGE_CLOCKS_PER;
		auto const whole = uint64_t(itsTicksLeft);
		itsTicksLeft -= double(whole);
		itsTicks += whole;
	}
	if (answer > 0) {
		allTaken.insert(allTaken.end(), lastWritten.begin(), lastWritten.begin() + answer * long(lastWritten.size() / frames));
	}
	return answer;
}
// Not written down: only the pad latency measurement asks, after each write.
int snd_pcm_delay(snd_pcm_t*, snd_pcm_sframes_t* frames) {
	*frames = script.delay;
	return script.delayResult;
}
int snd_pcm_recover(snd_pcm_t*, int err, int silent) {
	note("recover " + std::to_string(err) + " " + std::to_string(silent));
	return err == -EINTR || err == -EPIPE || err == -ESTRPIPE ? 0 : err; // the errors it handles
}
size_t snd_pcm_hw_params_sizeof() {
	return 16;
}
int snd_pcm_hw_params_any(snd_pcm_t*, snd_pcm_hw_params_t*) {
	return 0;
}
int snd_pcm_hw_params_set_access(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_access_t access) {
	note(access == SND_PCM_ACCESS_RW_INTERLEAVED ? "interleaved" : "another access");
	return 0;
}
int snd_pcm_hw_params_set_format(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_format_t format) {
	theFormat = format;
	note(format == SND_PCM_FORMAT_S32_LE     ? "S32_LE"
	     : format == SND_PCM_FORMAT_S24_3LE  ? "S24_3LE"
	     : format == SND_PCM_FORMAT_S16_LE   ? "S16_LE"
	                                         : "another format");
	return 0;
}
int snd_pcm_hw_params_set_channels(snd_pcm_t*, snd_pcm_hw_params_t*, unsigned channels) {
	theChannels = channels;
	note("channels " + std::to_string(channels));
	return 0;
}
int snd_pcm_hw_params_set_rate_near(snd_pcm_t*, snd_pcm_hw_params_t*, unsigned* rate, int*) {
	note("rate " + std::to_string(*rate));
	*rate = script.rate != 0 ? script.rate : *rate;
	return 0;
}
int snd_pcm_hw_params_set_period_size_near(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_uframes_t* frames, int*) {
	note("period " + std::to_string(*frames));
	*frames = script.period != 0 ? script.period : *frames;
	return 0;
}
int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_uframes_t* frames) {
	note("buffer " + std::to_string(*frames));
	return 0;
}
int snd_pcm_hw_params(snd_pcm_t*, snd_pcm_hw_params_t*) {
	note("params");
	return script.paramsResult < 0 ? script.paramsResult : theOpenCard.paramsResult;
}
size_t snd_pcm_sw_params_sizeof() {
	return 16;
}
int snd_pcm_sw_params_current(snd_pcm_t*, snd_pcm_sw_params_t*) {
	return 0;
}
int snd_pcm_sw_params_set_avail_min(snd_pcm_t*, snd_pcm_sw_params_t*, snd_pcm_uframes_t frames) {
	note("woken for " + std::to_string(frames));
	return 0;
}
int snd_pcm_sw_params_set_start_threshold(snd_pcm_t*, snd_pcm_sw_params_t*, snd_pcm_uframes_t frames) {
	note("starts at " + std::to_string(frames));
	return 0;
}
int snd_pcm_sw_params(snd_pcm_t*, snd_pcm_sw_params_t*) {
	note("software params");
	return 0;
}
// What asks, and changes nothing: the shape the card plays in. As ALSA has it, an answer goes by what was narrowed down
// before it: here only the format, which the channels depend on.
int snd_pcm_hw_params_test_rate(snd_pcm_t*, snd_pcm_hw_params_t*, unsigned rate, int) {
	return rate >= theOpenCard.lowestRate && rate <= theOpenCard.highestRate ? 0 : -EINVAL;
}
int snd_pcm_hw_params_get_rate_min(snd_pcm_hw_params_t const*, unsigned* rate, int*) {
	*rate = theOpenCard.lowestRate;
	return 0;
}
int snd_pcm_hw_params_get_rate_max(snd_pcm_hw_params_t const*, unsigned* rate, int*) {
	*rate = theOpenCard.highestRate;
	return 0;
}
int snd_pcm_hw_params_set_rate(snd_pcm_t* pcm, snd_pcm_hw_params_t* hw, unsigned rate, int dir) {
	return snd_pcm_hw_params_test_rate(pcm, hw, rate, dir);
}
int snd_pcm_hw_params_test_format(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_format_t format) {
	return shapeIn(format) != nullptr ? 0 : -EINVAL;
}
int snd_pcm_hw_params_set_format_mask(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_format_mask_t* mask) {
	std::memcpy(&theFormat, mask, sizeof(theFormat));
	return 0;
}
size_t snd_pcm_format_mask_sizeof() {
	return 16;
}
void snd_pcm_format_mask_none(snd_pcm_format_mask_t*) {
}
void snd_pcm_format_mask_set(snd_pcm_format_mask_t* mask, snd_pcm_format_t format) {
	std::memcpy(static_cast<void*>(mask), &format, sizeof(format));
}
int snd_pcm_hw_params_get_channels_max(snd_pcm_hw_params_t const*, unsigned* channels) {
	fake_alsa::Shape const* const shape = shapeIn(theFormat);
	*channels = shape != nullptr ? shape->channels : 0;
	return shape != nullptr ? 0 : -EINVAL;
}
int snd_pcm_hw_params_test_period_size(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_uframes_t frames, int) {
	return frames >= theOpenCard.shortestPeriod ? 0 : -EINVAL;
}
int snd_pcm_hw_params_get_period_size_min(snd_pcm_hw_params_t const*, snd_pcm_uframes_t* frames, int*) {
	*frames = theOpenCard.shortestPeriod;
	return 0;
}
int snd_pcm_format_physical_width(snd_pcm_format_t format) {
	return format == SND_PCM_FORMAT_S32_LE ? 32 : format == SND_PCM_FORMAT_S24_3LE ? 24 : 16;
}
char const* snd_pcm_format_name(snd_pcm_format_t format) {
	return format == SND_PCM_FORMAT_S32_LE ? "S32_LE" : format == SND_PCM_FORMAT_S24_3LE ? "S24_3LE" : "S16_LE";
}
// The cards plugged in, and what each says of itself.
int snd_card_next(int* card) {
	*card = *card + 1 < (int)script.cards.size() ? *card + 1 : -1;
	return 0;
}
int snd_ctl_open(snd_ctl_t** ctl, char const* name, int mode) {
	fake_alsa::Card const* const card = cardOf(name);
	if (mode != SND_CTL_READONLY || card == nullptr) {
		note("controls opened to be changed");
		return -EACCES;
	}
	theCtlCard = *card;
	*ctl = reinterpret_cast<snd_ctl_t*>(&theCtl);
	return 0;
}
int snd_ctl_close(snd_ctl_t*) {
	return 0;
}
size_t snd_ctl_card_info_sizeof() {
	return 16;
}
int snd_ctl_card_info(snd_ctl_t*, snd_ctl_card_info_t*) {
	return 0;
}
char const* snd_ctl_card_info_get_id(snd_ctl_card_info_t const*) {
	return theCtlCard.id.c_str();
}
char const* snd_ctl_card_info_get_name(snd_ctl_card_info_t const*) {
	return theCtlCard.name.c_str();
}
char const* snd_ctl_card_info_get_driver(snd_ctl_card_info_t const*) {
	return theCtlCard.driver.c_str();
}
int snd_ctl_pcm_next_device(snd_ctl_t*, int* device) {
	*device = *device < 0 && theCtlCard.playback ? 0 : -1;
	return 0;
}
size_t snd_pcm_info_sizeof() {
	return 16;
}
void snd_pcm_info_set_device(snd_pcm_info_t*, unsigned) {
}
void snd_pcm_info_set_subdevice(snd_pcm_info_t*, unsigned) {
}
void snd_pcm_info_set_stream(snd_pcm_info_t*, snd_pcm_stream_t) {
}
int snd_ctl_pcm_info(snd_ctl_t*, snd_pcm_info_t*) {
	return 0;
}
char const* snd_strerror(int errnum) {
	return std::strerror(-errnum);
}
int snd_lib_error_set_handler(snd_lib_error_handler_t handler) {
	note(handler != nullptr ? "own error lines" : "ALSA's error lines");
	return 0;
}
}
