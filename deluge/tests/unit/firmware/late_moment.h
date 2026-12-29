// The first late moment since the start (Dex 5iefgla6): what held the engine up when the sound card was first given a
// period it hadn't rendered yet. The status line says that it happened within its 300 s, not when, nor whether the audio
// routine worked all that time or was kept off the CPU.
//
// Watch is told of every call of the audio routine, on the engine's thread, and keeps the longest of the last 10 to 20 ms:
// a call is noticed late only at its end, or at the end of one after it. At the first late period it keeps that call for
// good, for the thread that writes the status line to say. Nothing here allocates, locks or waits. What the kernel counts
// for the thread (page faults, preemptions) costs a system call, so it is read every 10 ms and after a call that took over
// a millisecond with the gap before it, not after each: the figures then are of up to 10 ms more than the call.
// Pure: no firmware headers, and the time is given to it.
#pragma once
#include <cstdint>
#include <optional>

namespace late_moment {

/// What the kernel counts for the engine's thread, since it started.
struct Usage {
	uint32_t pageFaults = 0;  ///< All of them
	uint32_t fromStorage = 0; ///< Those that waited for the storage
	uint32_t preempted = 0;   ///< Times it was taken off the CPU with work to do (involuntary context switches)
	friend Usage operator-(Usage const& now, Usage const& before) {
		return {.pageFaults = now.pageFaults - before.pageFaults,
		        .fromStorage = now.fromStorage - before.fromStorage,
		        .preempted = now.preempted - before.preempted};
	}
};

/// A call of the audio routine. Times in seconds, of any one clock.
struct Call {
	double end;           ///< When it returned
	double gap;           ///< From the end of the one before to its start
	double took;          ///< From its start to its end
	double onCpu;         ///< The thread's CPU time in both
	uint64_t framesTaken; ///< What the sound card had taken in all at its end
	uint64_t latePeriods; ///< The late periods counted by then
};

/// The first late moment: the longest call shortly before the first late period was noticed.
struct Moment {
	double ago = 0; ///< How long before it was noticed the call began
	double gap = 0, took = 0, onCpu = 0;
	uint32_t framesTaken = 0; ///< By the sound card, in the gap and the call: about 44 a millisecond, unless it takes them in a bunch
	Usage used;               ///< In usedOver seconds, which the call is in
	double usedOver = 0;
	uint64_t latePeriods = 0; ///< In all, up to 50 ms after it was noticed
};

class Watch {
public:
	explicit Watch(Usage (*read)()) : read_(read) {}

	/// From now on: the late periods and the frames taken so far. A moment kept is forgotten.
	void start(uint64_t latePeriods, uint64_t framesTaken) {
		*this = Watch(read_);
		watching_ = true;
		lateBefore_ = latePeriods;
		framesBefore_ = framesTaken;
		usage_ = read_();
	}
	void stop() { watching_ = false; }

	/// After each call. True once: this is when the first late period was noticed.
	bool called(Call const& call) {
		if (!watching_) {
			return false;
		}
		uint64_t const late = call.latePeriods - lateBefore_;
		if (moment_) {
			if (call.end <= noticedAt_ + kOneMoment) {
				moment_->latePeriods = late;
			}
			return false;
		}
		Held held{.end = call.end,
		          .gap = call.gap,
		          .took = call.took,
		          .onCpu = call.onCpu,
		          .framesTaken = uint32_t(call.framesTaken - framesBefore_)};
		framesBefore_ = call.framesTaken;
		if (usageAt_ == 0) {
			usageAt_ = call.end - held.whole();
		}
		bool const due = call.end - usageAt_ >= kReadEvery;
		if (due || late != 0 || held.whole() > kLong) {
			Usage const now = read_();
			held.used = now - usage_;
			held.usedOver = call.end - usageAt_;
			usage_ = now;
			usageAt_ = call.end;
		}
		if (held.whole() >= longest_.whole()) {
			longest_ = held;
		}
		if (late != 0) {
			Held const& worst = before_.whole() > longest_.whole() ? before_ : longest_;
			Held const& counted = worst.usedOver > 0 ? worst : held;
			moment_ = Moment{.ago = call.end - worst.end + worst.took,
			                 .gap = worst.gap,
			                 .took = worst.took,
			                 .onCpu = worst.onCpu,
			                 .framesTaken = worst.framesTaken,
			                 .used = counted.used,
			                 .usedOver = counted.usedOver,
			                 .latePeriods = late};
			noticedAt_ = call.end;
			return true;
		}
		if (due) {
			before_ = longest_;
			longest_ = {};
		}
		return false;
	}

	[[nodiscard]] std::optional<Moment> const& first() const { return moment_; }

private:
	static constexpr double kReadEvery = 0.010; ///< Three times what the ring holds
	static constexpr double kLong = 0.001;      ///< Longer than nearly all calls with their gaps
	static constexpr double kOneMoment = 0.050;
	struct Held {
		double end = 0, gap = 0, took = 0, onCpu = 0;
		uint32_t framesTaken = 0;
		Usage used{};
		double usedOver = 0; ///< 0: not read after this one
		[[nodiscard]] double whole() const { return gap + took; }
	};
	Usage (*read_)();
	bool watching_ = false;
	uint64_t lateBefore_ = 0, framesBefore_ = 0;
	Usage usage_{};      ///< As last read,
	double usageAt_ = 0; ///< then; 0: at start(), before the first call
	Held longest_{}, before_{}; ///< Since the last 10 ms ended, and in the 10 ms before
	double noticedAt_ = 0;
	std::optional<Moment> moment_;
};

} // namespace late_moment
