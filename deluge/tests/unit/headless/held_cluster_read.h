// A read of a sample cluster held on the card reader's thread, for the tests of what the firmware's thread does meanwhile.
#pragma once
#include "CppUTest/TestHarness.h"
#include "host_card.h"
#include "host_main.h"
#include "processing/engines/audio_engine.h"
#include "storage/audio/audio_file_manager.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

/// While one lives: the next read of a sample cluster is held until the audio routine has run 20 more times.
class HeldRead {
public:
	/// inTheWait, if given, is called once, as the audio routine begins for the first time while the read is held.
	explicit HeldRead(void (*inTheWait)() = nullptr, bool fails = false) : were_(host_main::audioRoutineHooks()) {
		calls_ = 0;
		begun_ = over_ = ran_ = false;
		inTheWait_ = inTheWait;
		fails_ = fails;
		host_main::setAudioRoutineHooks(
		    [] {
			    if (begun_ && !over_ && inTheWait_ != nullptr) {
				    auto* const call = inTheWait_;
				    inTheWait_ = nullptr;
				    call();
			    }
			    calls_++;
		    },
		    were_.after);
		host_card::setBeforeClusterRead(&hold);
	}
	~HeldRead() {
		end();
		host_card::setBeforeClusterRead(nullptr);
		host_main::setAudioRoutineHooks(were_.before, were_.after);
	}
	HeldRead(HeldRead const&) = delete;
	HeldRead& operator=(HeldRead const&) = delete;

	/// Hands the clusters asked for to the card reader, and returns once it holds the first.
	static void begin() {
		audioFileManager.loadAnyEnqueuedClusters();
		for (int ms = 0; ms < 10000 && !begun_; ms++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		CHECK_TRUE_TEXT(begun_, "the card reader was given no read");
	}
	/// Runs the audio routine, as the main loop does, until the read is let go. Whether the routine could run 20 times.
	static bool end() {
		while (begun_ && !over_) {
			AudioEngine::runRoutine();
			std::this_thread::yield();
		}
		return ran_;
	}

private:
	static bool hold() {
		if (begun_.exchange(true)) {
			return true;
		}
		uint32_t const from = calls_;
		for (int ms = 0; ms < 10000 && calls_ < from + 20; ms++) { // the limit only ends a run that fails
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ran_ = calls_ >= from + 20;
		over_ = true;
		return !fails_;
	}
	static inline std::atomic<uint32_t> calls_;
	static inline std::atomic<bool> begun_;
	static inline std::atomic<bool> over_;
	static inline std::atomic<bool> ran_;
	static inline std::atomic<bool> fails_;
	static inline void (*inTheWait_)() = nullptr; ///< The firmware's thread
	host_main::AudioRoutineHooks were_;
};
