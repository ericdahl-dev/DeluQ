// What a slow render is made of on the machine it runs on (docs/studies/multicore.md, "Slow windows"): the card's song rendered
// offline a window at a time, as song_render_tests.cpp does, with the core's own counters read before the song tick, the
// held-back note starts and the render, and after them. A line for each window goes to HEADLESS_SLOW_WINDOWS (a CSV);
// docs/studies/multicore/slow-windows.py reads it. Runs only when that is set, with HEADLESS_CARD.
//   HEADLESS_SLOW_CPU  the CPU this thread renders on.
//   HEADLESS_SLOW_COUNTERS=1  the core's counters too; otherwise only the times.
//   HEADLESS_PACE  sleep: each window starts when the sound card would want it, asleep until then (as live);
//                  spin: the same times, awake until then, so the core never idles;
//                  none: one after another.
// The counters need no rights beyond perf_event_paranoid 2: this thread's own, in user space. Where there are none (a virtual
// machine, qemu) they are 0 and the times still count.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "headless_env.h"
#include "headless_song.h"
#include "host_realtime.h"
#include "offline_render.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "util/waves.h"
#ifdef DELUQ_LANES
#include "voice_lanes.h"
#endif
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <linux/perf_event.h>
#include <optional>
#include <sched.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
constexpr int kCounters = 7;
/// ARM's own event numbers on ARM (Cortex-A53 TRM, "Events"); a PC has only the first two here.
constexpr std::array<uint64_t, kCounters> kArmEvents{0x11, 0x08, 0x01, 0x03, 0x17, 0x05, 0x10};
constexpr char const* kNames = "cycles,instructions,l1i_miss,l1d_miss,l2_miss,dtlb_miss,mispredicted";

/// This thread's counters, all started and read together.
class Counters {
public:
	explicit Counters(bool wanted) {
		if (!wanted) {
			return;
		}
		for (int i = 0; i < kCounters; i++) {
			perf_event_attr a{};
			a.size = sizeof a;
#if defined(__arm__)
			a.type = PERF_TYPE_RAW;
			a.config = kArmEvents[i];
#else
			if (i > 1) {
				break;
			}
			a.type = PERF_TYPE_HARDWARE;
			a.config = i == 0 ? PERF_COUNT_HW_CPU_CYCLES : PERF_COUNT_HW_INSTRUCTIONS;
#endif
			a.exclude_kernel = 1;
			a.exclude_hv = 1;
			a.disabled = i == 0;
			a.read_format = PERF_FORMAT_GROUP;
			int const fd = static_cast<int>(syscall(SYS_perf_event_open, &a, 0, -1, leader_, 0));
			if (fd < 0) {
				break; // more than the core has at once: the rest stay 0
			}
			leader_ = leader_ < 0 ? fd : leader_;
			open_++;
		}
		if (leader_ >= 0) {
			ioctl(leader_, PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
		}
	}
	[[nodiscard]] int open() const { return open_; }
	[[nodiscard]] std::array<uint64_t, kCounters> read() const {
		std::array<uint64_t, kCounters + 1> got{};
		std::array<uint64_t, kCounters> values{};
		if (leader_ >= 0 && ::read(leader_, got.data(), sizeof(uint64_t) * (open_ + 1)) > 0) {
			std::copy_n(got.begin() + 1, open_, values.begin());
		}
		return values;
	}

private:
	int leader_ = -1;
	int open_ = 0;
};
struct Window {
	int frames, voices, switches, late;
	std::array<float, 3> us; ///< The tick, the notes it held back, the render
	std::array<uint32_t, kCounters> tick, render;
};
} // namespace

TEST_GROUP(SlowWindows){};

TEST(SlowWindows, TheCardsSongWithTheCoresCounters) {
	char const* const path = std::getenv("HEADLESS_SLOW_WINDOWS");
	if (path == nullptr || std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	using Clock = std::chrono::steady_clock;
	bootOnce();
	loadHeadlessSong();
	char const* const wanted = std::getenv("HEADLESS_PACE");
	std::string const pace = wanted != nullptr ? wanted : "sleep";
	double const seconds = envSeconds("HEADLESS_RENDER_SECONDS", 30);
	auto const most = static_cast<size_t>(std::clamp(envSeconds("HEADLESS_RENDER_WINDOW", 32), 4., 128.));
	AudioEngine::audioRoutineLocked = true;
	playbackHandler.setupPlaybackUsingInternalClock();
	jcong = 380116160;
	auto const total = static_cast<uint64_t>(seconds * 44100);
	std::vector<Window> windows;
	windows.reserve(total / 8);
	// Only this thread, once the others are made: with the whole process on one CPU the clock's thread (ADR 0003) shares it and
	// interrupts nearly every window.
	if (char const* const cpu = std::getenv("HEADLESS_SLOW_CPU"); cpu != nullptr) {
		cpu_set_t set;
		CPU_ZERO(&set);
		CPU_SET(std::atoi(cpu), &set);
		CHECK_EQUAL(0, sched_setaffinity(0, sizeof set, &set));
	}
	Counters const counters(std::getenv("HEADLESS_SLOW_COUNTERS") != nullptr);
	// As live: SCHED_FIFO 40, and the lanes' helpers after it. Not where this thread never sleeps: its guard would stop that.
	std::optional<host_realtime::FirmwareThread> realtime;
	if (pace == "sleep") {
		realtime.emplace();
	}
	auto const since = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<float, std::micro>(b - a).count(); };
	auto const less = [](auto const& a, auto const& b) {
		std::array<uint32_t, kCounters> d{};
		for (int i = 0; i < kCounters; i++) {
			d[i] = static_cast<uint32_t>(b[i] - a[i]);
		}
		return d;
	};
	auto const began = Clock::now();
	uint64_t frames = 0;
	while (frames < total) {
		CHECK(offline_render::readWhatWasAskedFor());
		auto const due = began + std::chrono::nanoseconds(static_cast<int64_t>(frames * 1'000'000'000 / 44100));
		bool const late = pace != "none" && Clock::now() > due;
		if (pace == "sleep") {
			std::this_thread::sleep_until(due);
		}
		else if (pace == "spin") {
			while (Clock::now() < due) {}
		}
		rusage before{}, after{};
		getrusage(RUSAGE_THREAD, &before);
		AudioEngine::voices_started_this_render = 0;
		AudioEngine::voiceStartTimeThisRender = 0;
		size_t length = most;
		auto const c0 = counters.read();
		auto const t0 = Clock::now();
		AudioEngine::tickSongFinalizeWindows(length);
		auto const t1 = Clock::now();
		DeferredNoteOns::sendWhatCanStart();
		auto const t2 = Clock::now();
		auto const c2 = counters.read();
		auto const before2 = Clock::now();
		AudioEngine::renderAudio(length);
		auto const t3 = Clock::now();
		auto const c3 = counters.read();
		getrusage(RUSAGE_THREAD, &after);
		AudioEngine::sideChainHitPending = 0;
		AudioEngine::audioSampleTimer += length;
		AudioEngine::i2sRXBufferPos += length * NUM_MONO_INPUT_CHANNELS * sizeof(int32_t);
		if (AudioEngine::i2sRXBufferPos >= reinterpret_cast<uintptr_t>(getRxBufferEnd())) {
			AudioEngine::i2sRXBufferPos -= SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS * sizeof(int32_t);
		}
		windows.push_back({static_cast<int>(length), AudioEngine::getNumVoices(),
		                   static_cast<int>(after.ru_nivcsw - before.ru_nivcsw), late ? 1 : 0,
		                   {since(t0, t1), since(t1, t2), since(before2, t3)}, less(c0, c2), less(c2, c3)});
		frames += length;
	}
	playbackHandler.endPlayback();
	AudioEngine::audioRoutineLocked = false;

	std::FILE* const file = std::fopen(path, "w");
	CHECK(file != nullptr);
	std::fputs("frames,voices,switches,late,tick_us,notes_us,render_us", file);
	for (char const* const part : {"tick", "render"}) {
		std::string names = kNames;
		names = "," + names;
		for (size_t at = 0; (at = names.find(',', at)) != std::string::npos; at += std::strlen(part) + 2) {
			names.replace(at, 1, std::string(",") + part + "_");
		}
		std::fputs(names.c_str(), file);
	}
	std::fputs("\n", file);
	for (Window const& w : windows) {
		std::fprintf(file, "%d,%d,%d,%d,%.1f,%.1f,%.1f", w.frames, w.voices, w.switches, w.late, w.us[0], w.us[1], w.us[2]);
		for (auto const& part : {w.tick, w.render}) {
			for (uint32_t const value : part) {
				std::fprintf(file, ",%u", static_cast<unsigned>(value));
			}
		}
		std::fputs("\n", file);
	}
	CHECK_EQUAL(0, std::fclose(file));
	printf("\n%zu windows, pace %s, %d counters, %s\n", windows.size(), pace.c_str(), counters.open(),
	       host_realtime::stats().realtime ? "real-time" : "an ordinary thread");
#ifdef DELUQ_LANES
	printf("%s\n", voice_lanes::describe().c_str());
#endif
}
