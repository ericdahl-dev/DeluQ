#include "fake_alsa.h"
#include <alsa/asoundlib.h>
#include <cerrno>
#include <cstring>
#include <utility>

// The player's calls come between its thread's start and its end, so no lock: ThreadSanitizer would say if it weren't so.
namespace {
fake_alsa::Script script;
std::vector<std::string> log;
size_t written = 0;
char thePcm; // what a snd_pcm_t* points to
void note(std::string call) {
	log.push_back(std::move(call));
}
} // namespace

namespace fake_alsa {
void start(Script with) {
	script = std::move(with);
	written = 0;
	log.clear();
	log.reserve(256);
}
std::vector<std::string> const& calls() {
	return log;
}
} // namespace fake_alsa

extern "C" {
int snd_pcm_open(snd_pcm_t** pcm, char const* name, snd_pcm_stream_t stream, int mode) {
	note(std::string("open ") + name + (stream == SND_PCM_STREAM_PLAYBACK ? " playback " : " capture ")
	     + std::to_string(mode));
	if (script.openResult < 0) {
		return script.openResult;
	}
	*pcm = reinterpret_cast<snd_pcm_t*>(&thePcm);
	return 0;
}
int snd_pcm_close(snd_pcm_t*) {
	note("close");
	return 0;
}
int snd_pcm_drain(snd_pcm_t*) {
	note("drain");
	return 0;
}
int snd_pcm_prepare(snd_pcm_t*) {
	note("prepare");
	return 0;
}
int snd_pcm_wait(snd_pcm_t*, int timeout) {
	note("wait " + std::to_string(timeout));
	return 1;
}
snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t*, void const*, snd_pcm_uframes_t frames) {
	note("write " + std::to_string(frames));
	return written < script.writes.size() ? script.writes[written++] : -ENODEV;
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
	note(format == SND_PCM_FORMAT_S32_LE ? "S32_LE" : "another format");
	return 0;
}
int snd_pcm_hw_params_set_channels(snd_pcm_t*, snd_pcm_hw_params_t*, unsigned channels) {
	note("channels " + std::to_string(channels));
	return 0;
}
int snd_pcm_hw_params_set_rate_near(snd_pcm_t*, snd_pcm_hw_params_t*, unsigned* rate, int*) {
	note("rate " + std::to_string(*rate));
	*rate = script.rate;
	return 0;
}
int snd_pcm_hw_params_set_period_size_near(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_uframes_t* frames, int*) {
	note("period " + std::to_string(*frames));
	*frames = script.period;
	return 0;
}
int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_uframes_t* frames) {
	note("buffer " + std::to_string(*frames));
	return 0;
}
int snd_pcm_hw_params(snd_pcm_t*, snd_pcm_hw_params_t*) {
	note("params");
	return script.paramsResult;
}
char const* snd_strerror(int errnum) {
	return std::strerror(-errnum);
}
int snd_lib_error_set_handler(snd_lib_error_handler_t handler) {
	note(handler != nullptr ? "own error lines" : "ALSA's error lines");
	return 0;
}
}
