// A firmware freeze (FREEZE_WITH_ERROR, Dex 1xh6b3ca) on the host, as on the Deluge (OLED::freezeWithError(),
// hid/display/oled.cpp): the error shows, a press of the select encoder resumes, and a popup says to save. The panel here
// is the PIC's plug, on a thread of its own as the surface runner has it; the runner with the Push 2's Master button is
// surface_runner_midi_tests.cpp, the program's stop deluq_instance_tests.cpp.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
#include "engine_late.h"
#include "freeze_wait.h"
#include "hid/button.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "host_audio.h"
#include "host_main.h"
#include "host_stop.h"
#include "popup_text.h"
#include "processing/engines/audio_engine.h"
#include "scheduler_api.h"
#include "serial_ports.h"
#include "serial_test_peer.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <ctime>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>
extern "C" {
#include "drivers/ssi/ssi.h"
}

// The buttons-and-pads task (deluge.cpp's registerTasks()).
void readButtonsAndPadsOnce();
extern bool sdRoutineLock;
namespace AudioEngine {
extern bool audioRoutineLocked;
}

using deluge::hid::display::OLED;
using popup_text::Kind;

namespace {
using Image = std::array<uint8_t, 768>;
using namespace std::chrono_literals;

/// The error screen as the Deluge draws it: the lines and places are oled.cpp's.
Image errorScreen(char const* code) {
	deluge::hid::display::oled_canvas::Canvas canvas;
	canvas.clear();
	int32_t const top = OLED_MAIN_TOPMOST_PIXEL;
	auto const line = [&](char const* text, int32_t x, int32_t row) {
		canvas.drawString(text, x, top + row * kTextSpacingY, kTextSpacingX, kTextSizeYUpdated);
	};
	line("Error:", 0, 0);
	line(code, 7 * kTextSpacingX, 0);
	line("Press select knob to", 0, 1);
	line("attempt resume. Then", 0, 2);
	line("save to new file.", 0, 3);
	Image image{};
	std::copy_n(&canvas.hackGetImageStore()[0][0], image.size(), image.begin());
	return image;
}

double threadCpuSeconds() {
	timespec now{};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

/// Waits up to this long for it to hold: a minute, far more than a busy machine takes.
bool soon(std::function<bool()> const& holds, std::chrono::milliseconds most = 60s) {
	auto const until = std::chrono::steady_clock::now() + most;
	while (!holds()) {
		if (std::chrono::steady_clock::now() >= until) {
			return false;
		}
		std::this_thread::sleep_for(5ms);
	}
	return true;
}
bool frozenShows() {
	return popup_text::slot().read().kind == Kind::freeze;
}

/// Someone at the panel, on a thread of its own: at each freeze, for as many as there are, waits this long, presses
/// the select encoder and lets it go. The freeze shows a moment before the firmware starts to wait, and a press in
/// that moment is taken for one from before the freeze: so a player still frozen after a second presses again.
class Player {
public:
	Player(int freezes, std::chrono::milliseconds wait) : thread_([this, freezes, wait] {
		serial_ports::Plug pic(serial_ports::Item::pic);
		ready_ = true;
		uint32_t last = popup_text::slot().read().changes;
		for (int i = 0; i < freezes; i++) {
			if (!soon([&last] {
				    auto const now = popup_text::slot().read();
				    return now.kind == Kind::freeze && now.changes != last;
			    })) {
				return;
			}
			last = popup_text::slot().read().changes;
			std::this_thread::sleep_for(wait);
			auto const over = [&last] { return !frozenShows() || popup_text::slot().read().changes != last; };
			do {
				serial_test_peer::press(pic, deluge::hid::button::SELECT_ENC);
				serial_test_peer::release(pic, deluge::hid::button::SELECT_ENC);
			} while (!soon(over, 1s));
			seen_++;
		}
		soon([] { return !frozenShows(); }); // plugged until the press is read: unplugging drops it
	}) {
		soon([this] { return ready_.load(); });
	}
	/// How many freezes it saw and ended.
	int done() {
		thread_.join();
		return seen_;
	}

private:
	std::atomic<bool> ready_{false};
	std::atomic<int> seen_{0};
	std::thread thread_;
};
} // namespace

TEST_GROUP(FirmwareFreeze) {
	void setup() override {
		bootOnce();
		freeze_wait::enable(nullptr);
	}
	void teardown() override {
		freeze_wait::disable();
		host_audio::silence(false);
		host_audio::stop();
		display->cancelPopup();
		std::this_thread::sleep_for(50ms); // the stop thread done with a signal sent
		host_stop::reset();
	}
};

// The error is on the OLED, as a frame the panel gets, and in the popup slot with its code and what to do. The end of
// the press that caused the freeze (a release: 252, then the button) and another button's press don't resume it; a
// press of the select encoder does, and the popup that says to save shows.
TEST(FirmwareFreeze, TheErrorShowsUntilTheSelectEncoderIsPressedThenTheFirmwareResumes) {
	bool shown = false;
	bool stillFrozen = false;
	bool gotFrame = false;
	std::string text;
	serial_ports::OledFrame frame{};
	std::atomic<bool> plugged{false};
	std::thread panel([&] {
		serial_ports::Plug pic(serial_ports::Item::pic);
		plugged = true;
		shown = soon(frozenShows);
		text = popup_text::slot().read().text.data();
		gotFrame = pic.takeFrame(frame);
		serial_test_peer::release(pic, deluge::hid::button::SELECT_ENC);
		serial_test_peer::press(pic, deluge::hid::button::SHIFT);
		serial_test_peer::release(pic, deluge::hid::button::SHIFT);
		std::this_thread::sleep_for(100ms);
		stillFrozen = frozenShows();
		serial_test_peer::press(pic, deluge::hid::button::SELECT_ENC);
		soon([] { return !frozenShows(); }); // plugged until the press is read: unplugging drops it
	});
	soon([&] { return plugged.load(); });
	freezeWithError("TEST");
	panel.join();
	CHECK(shown);
	STRCMP_EQUAL("TEST: press Master, save to new file", text.c_str());
	CHECK(gotFrame);
	CHECK(frame == errorScreen("TEST"));
	CHECK(stillFrozen);
	CHECK(popup_text::slot().read().kind == Kind::popup);
	STRCMP_EQUAL("Resumed. Save to new file, then reboot", popup_text::slot().read().text.data());
	CHECK(OLED::isPopupPresent());
}

namespace {
int freezesLeft = 0;
double cpuFrozen = 0;
/// A freeze as deep as one can be: with the audio routine under way and the card's routine locked.
void freezeWithLocksHeld() {
	if (freezesLeft == 0) {
		return;
	}
	freezesLeft--;
	bool const audio = std::exchange(AudioEngine::audioRoutineLocked, true);
	bool const card = std::exchange(sdRoutineLock, true);
	double const cpu = threadCpuSeconds();
	freezeWithError("TEST");
	cpuFrozen += threadCpuSeconds() - cpu;
	AudioEngine::audioRoutineLocked = audio;
	sdRoutineLock = card;
}
} // namespace

// Frozen twice, inside the scheduler's audio task, with the locks held: each time the select encoder resumes it, the
// thread sleeps meanwhile, the main loop then runs on with the audio routine called as often as before, and neither the
// routine's worst call nor its longest gap has the wait in it.
TEST(FirmwareFreeze, TheMainLoopRunsOnAfterAFreezeInTheAudioTaskAndAnotherOne) {
	CHECK(host_audio::start("null"));
	host_main::run(0.2);
	host_main::resetAudioRoutineTiming();
	auto const hooks = host_main::audioRoutineHooks();
	cpuFrozen = 0;
	freezesLeft = 2;
	Player player(2, 600ms);
	// Before the routine, in its task: the wait falls in the gap between two calls, which must not have it
	host_main::setAudioRoutineHooks(&freezeWithLocksHeld, nullptr);
	host_main::run(2.0);
	host_main::setAudioRoutineHooks(hooks.before, hooks.after);
	int const seen = player.done();
	CHECK_EQUAL(2, seen);
	CHECK_EQUAL(0, freezesLeft);
	CHECK(cpuFrozen < 0.3); // of 1.2 s frozen
	CHECK(host_main::audioRoutineTiming().longestGapSeconds < 0.4);
	CHECK(host_main::audioRoutineTiming().worstSeconds < 0.4);
	host_main::resetAudioRoutineTiming();
	double const ran = host_main::run(0.5);
	CHECK(host_main::audioRoutineTiming().calls / ran > 200);
}

namespace {
/// Freezes with these bytes on the PIC link, the first read by the buttons task (which reads one a run), and the rest
/// sent a moment into the freeze: whether it was still frozen after them. A press then ends it.
bool stillFrozenAfter(std::vector<uint8_t> const& before, std::vector<uint8_t> const& during) {
	std::atomic<bool> queued{false};
	bool stillFrozen = false;
	std::thread panel([&] {
		serial_ports::Plug pic(serial_ports::Item::pic);
		pic.exchange(before, {});
		queued = true;
		soon(frozenShows);
		std::this_thread::sleep_for(50ms);
		pic.exchange(during, {});
		std::this_thread::sleep_for(50ms);
		stillFrozen = frozenShows();
		serial_test_peer::press(pic, deluge::hid::button::SELECT_ENC);
		soon([] { return !frozenShows(); });
	});
	soon([&] { return queued.load(); });
	readButtonsAndPadsOnce();
	freezeWithError("TEST");
	panel.join();
	return stillFrozen;
}
constexpr uint8_t kSelect = deluge::hid::button::SELECT_ENC;
constexpr uint8_t kRelease = 252; // pic.h, NEXT_PAD_OFF: the next button is let go
} // namespace

// A freeze can come between a release's two bytes: the select encoder's own release, half read, doesn't resume it.
TEST(FirmwareFreeze, AReleaseHalfReadBeforeTheFreezeDoesNotResumeIt) {
	CHECK(stillFrozenAfter({kRelease}, {kSelect}));
}

// A press from before the freeze, not read yet, was not an answer to it.
TEST(FirmwareFreeze, APressFromBeforeTheFreezeDoesNotResumeIt) {
	CHECK(stillFrozenAfter({kRelease, kSelect, kSelect, kRelease, kSelect}, {}));
}

// With the seven-segment emulation on, whose own freeze spins and heeds no stop, the same.
TEST(FirmwareFreeze, TheSevenSegmentEmulationResumesToo) {
	deluge::hid::display::swapDisplayType();
	CHECK(display->have7SEG());
	Player player(1, 0ms);
	freezeWithError("TEST");
	int const seen = player.done();
	display->cancelPopup();
	deluge::hid::display::swapDisplayType();
	host_main::run(0.1); // the host's display in place of the firmware's
	CHECK_EQUAL(1, seen);
}

// A stop asked for while frozen ends the wait with no press, and once one has been asked for no freeze waits.
TEST(FirmwareFreeze, AStopEndsTheWait) {
	std::thread asker([] {
		soon(frozenShows);
		kill(getpid(), SIGTERM);
	});
	freezeWithError("TEST");
	asker.join();
	CHECK(host_stop::requested());
	auto const before = std::chrono::steady_clock::now();
	freezeWithError("TEST");
	CHECK(std::chrono::steady_clock::now() - before < 500ms);
}

namespace {
/// A card that keeps the left channel of what it is sent, as fast as it comes. No engine renders: the ring holds
/// what the test put there.
class KeepingCard : public host_audio::Card {
public:
	long take(host_audio::Period& period) override {
		int32_t const* const frames = period.frames();
		constexpr unsigned long count = host_audio::Period::kFrames;
		{
			std::lock_guard const lock(mutex_);
			for (unsigned long i = 0; i < count; i++) {
				left_.push_back(frames[i * 4]);
			}
		}
		usleep(200); // not a spin on a real-time thread
		return (long)count;
	}
	/// Waits for this many more frames; everything so far.
	std::vector<int32_t> after(size_t more) {
		size_t const target = size() + more;
		soon([&] { return size() >= target; });
		std::lock_guard const lock(mutex_);
		return left_;
	}

private:
	size_t size() {
		std::lock_guard const lock(mutex_);
		return left_.size();
	}
	std::mutex mutex_;
	std::vector<int32_t> left_;
};
uint64_t latePeriods() {
	engine_late::Counts counts{};
	engine_late::read(counts);
	return counts.latePeriods;
}
} // namespace

// What a freeze sounds like. An engine that stands still leaves its last 128 frames playing round and round (a Deluge's
// buzz); silenced, the card gets them faded out within a period, then nothing but silence, and no late periods are
// counted. Let go again with the engine not back yet, the old frames don't play again.
TEST(FirmwareFreeze, TheSoundFadesToSilenceAndTheOldSoundDoesNotComeBack) {
	constexpr int32_t kTone = 1 << 28;
	constexpr size_t kRing = SSI_TX_BUFFER_NUM_SAMPLES;
	uint32_t const queued = AudioEngine::i2sTXBufferPos - (uint32_t)(uintptr_t)getTxBufferCurrentPlace();
	std::fill(getTxBufferStart(), getTxBufferEnd(), kTone);
	KeepingCard card;
	CHECK(host_audio::startOn(card));
	auto const before = card.after(4 * kRing);
	host_audio::silence(true);
	card.after(2 * kRing); // the periods under way as it was asked for, and the fade
	uint64_t const late = latePeriods();
	size_t const silentFrom = card.after(0).size();
	auto const silent = card.after(8 * kRing);
	uint64_t const lateAfter = latePeriods();
	host_audio::silence(false);
	auto const all = card.after(4 * kRing);
	host_audio::stop();
	uint32_t const start = (uint32_t)(uintptr_t)getTxBufferStart();
	AudioEngine::i2sTXBufferPos =
	    start + ((uint32_t)(uintptr_t)getTxBufferCurrentPlace() - start + queued) % (kRing * 2 * sizeof(int32_t));

	CHECK_EQUAL(kTone, before.back()); // the buzz: the ring round and round
	CHECK(std::all_of(silent.begin() + silentFrom, silent.end(), [](int32_t s) { return s == 0; }));
	CHECK(std::all_of(all.begin() + silentFrom, all.end(), [](int32_t s) { return s == 0; }));
	CHECK_EQUAL(late, lateAfter);
	// No step on the way down bigger than a 32nd of the level
	auto const quieter = std::find_if(all.begin() + kRing, all.end(), [](int32_t s) { return s != kTone; });
	for (auto s = quieter; s != all.begin() + silentFrom; ++s) {
		CHECK(*(s - 1) - *s <= kTone / 32 + 1);
	}
}
