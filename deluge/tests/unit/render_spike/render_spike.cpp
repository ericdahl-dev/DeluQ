// Spike: the firmware's blank synth plays middle C for 2 s (then 1 s of release) into a WAV, rendered by the
// firmware's own Song::renderAudio() in blocks of 128 samples, as the audio engine renders. Prints how long the
// render took against real time, so the CPU headroom on this host can be read off.
#include "CppUTest/CommandLineTestRunner.h"
#include "CppUTest/TestHarness.h"
#include "instruments.h"
#include "leak_checks.h"
#include "host_audio.h"
#include <sys/mman.h>
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <alsa/asoundlib.h>
#include <iterator>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <vector>

namespace {
constexpr int32_t kRate = 44100;
constexpr size_t kBlock = 128;

double nowSeconds() {
	timespec ts{};
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// The audio engine's last stage (audio_engine.cpp): the neutral post-FX master volume, then
// AUDIO_OUTPUT_GAIN_DOUBLINGS (8) doublings, saturating, as the codec gets it. No master effects before it.
int32_t engineOutput(int32_t sample) {
	constexpr int64_t kNeutralMasterVolume = 167763968;
	int64_t adjusted = ((int64_t)sample * kNeutralMasterVolume) >> 32;
	return (int32_t)std::clamp<int64_t>(adjusted << 8, INT32_MIN, INT32_MAX);
}

void writeWav(const char* path, const std::vector<int16_t>& lr) {
	FILE* f = std::fopen(path, "wb");
	CHECK(f != nullptr);
	auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
	auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
	uint32_t dataBytes = lr.size() * 2;
	std::fwrite("RIFF", 1, 4, f); u32(36 + dataBytes); std::fwrite("WAVEfmt ", 1, 8, f);
	u32(16); u16(1); u16(2); u32(kRate); u32(kRate * 4); u16(4); u16(16);
	std::fwrite("data", 1, 4, f); u32(dataBytes);
	std::fwrite(lr.data(), 2, lr.size(), f);
	std::fclose(f);
}
} // namespace

TEST_GROUP(RenderSpike){};

TEST(RenderSpike, BlankSynthMiddleCToWav) {
	// Setting the instruments up already calls AudioEngine::routine(), which this offline render never set up (no
	// init()): keep the routine locked while they're set up, as LiveEngine does.
	AudioEngine::audioRoutineLocked = true;
	Instruments world;
	AudioEngine::audioRoutineLocked = false;
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* stack = world.stack(memory)
	                  ->addTimelineCounter(world.synth_clip)
	                  ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
	int16_t mpe[kNumExpressionDimensions] = {0, 0, 0};

	std::vector<int16_t> out;
	std::array<StereoSample, kBlock> buffer{};
	std::array<int32_t, kBlock * 2> reverb{};
	const size_t totalBlocks = (3 * kRate) / kBlock;
	const size_t offBlock = (2 * kRate) / kBlock;
	double renderTime = 0, worstBlock = 0;
	int32_t peak = 0;

	// RENDER_VOICES notes at once (default 1, middle C), a semitone apart upward from C2 (36).
	const char* voicesEnv = std::getenv("RENDER_VOICES");
	const int32_t numNotes = std::clamp(voicesEnv ? std::atoi(voicesEnv) : 1, 1, 64);
	// A synth plays 8 voices by default (Sound::maxVoiceCount); allow one per note, up to the 64 tested.
	world.synth->maxVoiceCount = std::max<int32_t>(numNotes, 8);
	for (int32_t i = 0; i < numNotes; i++) {
		world.synth->sendNote(stack, true, 36 + i, mpe, 0, 100, 0, 0, 0);
	}
	size_t voicesSounding = world.synth->voices().size();
	for (size_t b = 0; b < totalBlocks; b++) {
		if (b == offBlock) {
			for (int32_t i = 0; i < numNotes; i++) {
				world.synth->sendNote(stack, false, 36 + i, mpe, 0, 64, 0, 0, 0);
			}
		}
		buffer.fill(StereoSample{});
		reverb.fill(0);
		double t0 = nowSeconds();
		currentSong->renderAudio(buffer, reverb.data(), 0);
		double dt = nowSeconds() - t0;
		renderTime += dt;
		worstBlock = std::max(worstBlock, dt);
		for (auto& s : buffer) {
			// q31 to 16-bit, as the codec gets the top bits.
			int32_t l = engineOutput(s.l) >> 16, r = engineOutput(s.r) >> 16;
			peak = std::max({peak, std::abs(l), std::abs(r)});
			out.push_back((int16_t)std::clamp(l, -32768, 32767));
			out.push_back((int16_t)std::clamp(r, -32768, 32767));
		}
	}
	const char* path = std::getenv("RENDER_WAV") ? std::getenv("RENDER_WAV") : "render_spike.wav";
	writeWav(path, out);
	double audioSeconds = (double)totalBlocks * kBlock / kRate;
	printf("\n%d notes, %u voices sounding", (int)numNotes, (unsigned)voicesSounding);
	printf("\nrendered %.2f s of audio in %.3f s CPU (%.1f%% of real time); worst block %.3f ms of %.3f ms; "
	            "peak %d of 32767; wrote %s\n",
	            audioSeconds, renderTime, 100.0 * renderTime / audioSeconds, worstBlock * 1e3,
	            1e3 * kBlock / kRate, peak, path);
	CHECK(peak > 0);
}

// Live: with RENDER_LIVE set to an ALSA device (e.g. hw:EVO4), render in real time to it, 128 frames a period as
// the Deluge renders, and count underruns. Plays a C minor arpeggio, an eighth note at 120 BPM, for RENDER_SECONDS
// (default 8). The EVO 4 takes 4 channels of S32 (outputs 1-2, then its loopback pair): q31 goes straight to 1-2.
TEST(RenderSpike, LiveToAlsa) {
	const char* device = std::getenv("RENDER_LIVE");
	if (device == nullptr) {
		return;
	}
	const char* secondsEnv = std::getenv("RENDER_SECONDS");
	const double seconds = secondsEnv ? std::atof(secondsEnv) : 8.0;
	constexpr unsigned kChannels = 4;
	constexpr unsigned kPeriods = 3;

	snd_pcm_t* pcm = nullptr;
	int err = snd_pcm_open(&pcm, device, SND_PCM_STREAM_PLAYBACK, 0);
	if (err < 0) {
		FAIL(snd_strerror(err));
	}
	snd_pcm_hw_params_t* hw;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(pcm, hw);
	snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
	snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE);
	snd_pcm_hw_params_set_channels(pcm, hw, kChannels);
	unsigned rate = kRate;
	snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr);
	snd_pcm_uframes_t period = kBlock;
	snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr);
	snd_pcm_uframes_t bufferSize = period * kPeriods;
	snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &bufferSize);
	err = snd_pcm_hw_params(pcm, hw);
	if (err < 0) {
		FAIL(snd_strerror(err));
	}
	printf("\nlive on %s: %u Hz, period %lu frames, buffer %lu frames (%.1f ms)\n", device, rate,
	       (unsigned long)period, (unsigned long)bufferSize, 1e3 * bufferSize / rate);

	Instruments world;
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* stack = world.stack(memory)
	                  ->addTimelineCounter(world.synth_clip)
	                  ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
	int16_t mpe[kNumExpressionDimensions] = {0, 0, 0};
	constexpr int32_t kArpeggio[] = {48, 51, 55, 60, 63, 67, 72, 67, 63, 60, 55, 51};
	const size_t stepBlocks = (size_t)(0.25 * kRate / kBlock);

	std::array<StereoSample, kBlock> buffer{};
	std::array<int32_t, kBlock * 2> reverb{};
	std::vector<int32_t> interleaved(kBlock * kChannels);
	const size_t totalBlocks = (size_t)(seconds * kRate / kBlock);
	int32_t sounding = -1;
	size_t underruns = 0, lateBlocks = 0;
	double worstBlock = 0, renderTime = 0;
	const double budget = (double)kBlock / kRate;

	for (size_t b = 0; b < totalBlocks; b++) {
		if (b % stepBlocks == 0) {
			if (sounding >= 0) {
				world.synth->sendNote(stack, false, sounding, mpe, 0, 64, 0, 0, 0);
			}
			sounding = (b + stepBlocks < totalBlocks) ? kArpeggio[(b / stepBlocks) % std::size(kArpeggio)] : -1;
			if (sounding >= 0) {
				world.synth->sendNote(stack, true, sounding, mpe, 0, 100, 0, 0, 0);
			}
		}
		buffer.fill(StereoSample{});
		reverb.fill(0);
		double t0 = nowSeconds();
		currentSong->renderAudio(buffer, reverb.data(), 0);
		double dt = nowSeconds() - t0;
		renderTime += dt;
		worstBlock = std::max(worstBlock, dt);
		lateBlocks += dt > budget ? 1 : 0;
		for (size_t i = 0; i < kBlock; i++) {
			interleaved[i * kChannels + 0] = engineOutput(buffer[i].l);
			interleaved[i * kChannels + 1] = engineOutput(buffer[i].r);
			interleaved[i * kChannels + 2] = 0;
			interleaved[i * kChannels + 3] = 0;
		}
		const int32_t* p = interleaved.data();
		snd_pcm_uframes_t left = kBlock;
		while (left > 0) {
			snd_pcm_sframes_t n = snd_pcm_writei(pcm, p, left);
			if (n == -EPIPE) {
				underruns++;
				snd_pcm_prepare(pcm);
				continue;
			}
			if (n < 0) {
				n = snd_pcm_recover(pcm, (int)n, 1);
				if (n < 0) {
					FAIL(snd_strerror((int)n));
				}
				continue;
			}
			p += n * kChannels;
			left -= n;
		}
	}
	// Play the last note's release out: a voice still sounding when the synth is torn down crashes the teardown.
	for (size_t extra = 0; !world.synth->voices().empty() && extra < (size_t)(2 * kRate / kBlock); extra++) {
		buffer.fill(StereoSample{});
		reverb.fill(0);
		currentSong->renderAudio(buffer, reverb.data(), 0);
		for (size_t i = 0; i < kBlock; i++) {
			interleaved[i * kChannels + 0] = engineOutput(buffer[i].l);
			interleaved[i * kChannels + 1] = engineOutput(buffer[i].r);
		}
		if (snd_pcm_writei(pcm, interleaved.data(), kBlock) == -EPIPE) {
			underruns++;
			snd_pcm_prepare(pcm);
		}
	}
	snd_pcm_drain(pcm);
	snd_pcm_close(pcm);
	printf("played %.1f s live: render %.1f%% of real time, worst block %.3f ms of %.3f ms, %zu blocks over budget, "
	       "%zu underruns\n",
	       seconds, 100.0 * renderTime / seconds, worstBlock * 1e3, budget * 1e3, lateBlocks, underruns);
}

// The firmware's own audio engine (audio_engine.cpp, unchanged), playing through ALSA: with RENDER_ENGINE set to a
// device (e.g. hw:EVO4), AudioEngine::routine() runs in a loop as the firmware's scheduler runs it, rendering into
// the SSI TX ring that host_audio_alsa.cpp plays. Same arpeggio as LiveToAlsa, for RENDER_SECONDS (default 8).
TEST(RenderSpike, LiveEngine) {
	const char* device = std::getenv("RENDER_ENGINE");
	if (device == nullptr) {
		return;
	}
	const char* secondsEnv = std::getenv("RENDER_SECONDS");
	const double seconds = secondsEnv ? std::atof(secondsEnv) : 8.0;

	// On the Deluge the engine is set up at boot, before any song; here the song comes first (Instruments), and
	// setting it up already calls AudioEngine::routine(). Keep the engine locked until init() has run.
	AudioEngine::audioRoutineLocked = true;
	Instruments world;
	AudioEngine::init();
	AudioEngine::audioRoutineLocked = false;
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* stack = world.stack(memory)
	                  ->addTimelineCounter(world.synth_clip)
	                  ->addOtherTwoThingsButNoNoteRow(world.synth, &world.synth_clip->paramManager);
	int16_t mpe[kNumExpressionDimensions] = {0, 0, 0};
	constexpr int32_t kArpeggio[] = {48, 51, 55, 60, 63, 67, 72, 67, 63, 60, 55, 51};

	// The engine thread at real-time priority below the player's, as the firmware's audio routine runs above all else.
	const bool engineRealtime = host_audio::makeRealtime(70);
	mlockall(MCL_CURRENT | MCL_FUTURE); // no page faults mid-render, where allowed (CAP_IPC_LOCK)
	CHECK(host_audio::start(device));
	const double t0 = nowSeconds();
	int32_t sounding = -1;
	size_t step = 0, routines = 0;
	double worstRoutine = 0, routineTime = 0;
	while (true) {
		double now = nowSeconds() - t0;
		if (now >= step * 0.25) {
			if (sounding >= 0) {
				world.synth->sendNote(stack, false, sounding, mpe, 0, 64, 0, 0, 0);
				sounding = -1;
			}
			if (now < seconds) {
				sounding = kArpeggio[step % std::size(kArpeggio)];
				world.synth->sendNote(stack, true, sounding, mpe, 0, 100, 0, 0, 0);
			}
			step++;
		}
		if (now >= seconds && world.synth->voices().empty()) {
			break;
		}
		double r0 = nowSeconds();
		AudioEngine::routine();
		double dr = nowSeconds() - r0;
		routineTime += dr;
		worstRoutine = std::max(worstRoutine, dr);
		routines++;
		timespec nap{0, 500000}; // the scheduler comes back to the engine about this often
		nanosleep(&nap, nullptr);
	}
	host_audio::stop();
	const double elapsed = nowSeconds() - t0;
	auto const& stats = host_audio::getStats();
	printf("real-time: engine %s, player %s\n", engineRealtime ? "yes" : "no", stats.realtime ? "yes" : "no");
	printf("engine played %.1f s: %zu routines, engine %.1f%% of real time, worst routine %.3f ms, %zu periods, "
	       "%zu underruns\n",
	       elapsed, routines, 100.0 * routineTime / elapsed, worstRoutine * 1e3, stats.periods, stats.underruns);
}

int main(int argc, char** argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash must not swallow what was printed
	firmware_host::startAsTheFirmwareDoes();
	int result = CommandLineTestRunner::RunAllTests(argc, argv);
	firmware_host::exitWithoutDestroyingTheFirmware(result);
}
