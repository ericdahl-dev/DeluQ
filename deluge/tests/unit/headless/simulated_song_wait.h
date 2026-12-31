// A song playing while another loads. As in simulated_main_loop.h, the scheduler and the card keep the same time.
#pragma once
#include "OSLikeStuff/scheduler_api.h"
#include "card_by_hand.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "simulated_time.h"

namespace sampled_song {
class SongWaitLoop {
public:
	SongWaitLoop() {
		active_ = this;
		task_ = addConditionalTask(&timeout, 50, &idle, "song wait timeout", RESOURCE_NONE);
		CHECK(task_ >= 0);
	}
	~SongWaitLoop() {
		if (task_ >= 0) {
			removeTask(task_);
		}
		active_ = nullptr;
	}
	void run(double seconds) { time_.run(seconds); }
	void checkWait() const { CHECK_TEXT(task_ >= 0, "Song swap timed out after 20 simulated seconds"); }

private:
	// performLoad() waits inside yield(), which checks conditional tasks when idle but skips SimulatedTime's
	// idle hook. Let the card play a little there too, well under a period per look.
	static bool idle() {
		if (!preLoadedSong || !preLoadedSongIsComplete) {
			return false;
		}
		auto& loop = *active_;
		if (loop.since_ == 0) {
			loop.since_ = getSystemTime();
		}
		loop.time_.spend(0.0002);
		return getSystemTime() - loop.since_ > 20;
	}
	static void timeout() {
		active_->task_ = -1; // the scheduler removes this one-shot task
		playbackHandler.endPlayback();
	}

	inline static SongWaitLoop* active_ = nullptr;
	CardByHand card_;
	SimulatedTime time_{[this] { card_.takePeriod(); }};
	TaskID task_;
	double since_ = 0;
};
} // namespace sampled_song
