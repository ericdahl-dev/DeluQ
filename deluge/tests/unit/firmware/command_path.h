// The Command path's queue (GLOSSARY.md, docs/adr/0011-commands-in-order.md): the commands (command.h) on their way from
// the surface's thread to the firmware's, in the order they were asked for. Neither thread waits for the other, and
// nothing is allocated. The front panel posts them in turn with its presses (front_panel.h); the firmware's one task
// takes them (command_path_engine.h). What it promises:
//
// - A command never runs before a press or release made before it: it carries how many PIC bytes were queued before it, and
//   is given out once the firmware has read that many (serial_ports.h). The other way round is not promised: a press may
//   run before a command asked for just before it, so a turning knob never holds up a pad. Only a command that changes
//   what a press means makes what follows wait for it (Rule::holdsWhatFollows, holding()).
// - Commands run in the order asked for, but for those that merge (Rule::Merge): a knob turned while the card is busy is
//   one command, its whole turn, whenever the card is free again.
// - A command is the song's it was asked on: when another song has taken its place, it is dropped. What the player does
//   while a song loads is asked on the one before. (Rule::toldOnceSongIsGone is the one exception.)
//
// And the way back: what the firmware's thread says for the surface to show (says()).
//
// No firmware headers.
#pragma once
#include "command.h"
#include "touch_strip_command.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace command_path {

/// What the queue gives the firmware's thread.
struct Taken {
	Command command;
	/// The song it was asked for on isn't the one that plays, or it was given up on: only with Rule::toldOnceSongIsGone
	bool songIsGone;
};

class Queue {
public:
	/// Commands that wait at most. Turns merge, so they only fill it with presses between them.
	static constexpr uint32_t kCapacity = 64;
	/// The most a merged amount holds, either way.
	static constexpr int kMostAmount = 1 << 20;

	// From the surface's thread: one thread, whichever it is.

	/// The song now playing, as a number a command is posted with: any song's is another's no more. Taken when the player
	/// asks, not when the command is posted, which can be later.
	[[nodiscard]] uint32_t song() const { return song_.load(std::memory_order_acquire); }

	/// Queues a command asked for on that song, behind the PIC bytes queued so far (serial_ports::Plug::queuedBytes()). False
	/// if the queue is full: to be posted again later, and what follows it too. With no task to take it (Queue::open()) it
	/// is forgotten, and that is true.
	bool post(Command command, uint32_t song, uint32_t afterPicBytes) {
		if (!open_.load(std::memory_order_acquire)) {
			return true;
		}
		uint32_t const end = end_.load(std::memory_order_relaxed);
		uint32_t const begin = begin_.load(std::memory_order_acquire);
		Rule const rule = ruleOf(command);
		int* const amount = amountOf(command);
		for (uint32_t at = end; rule.merge != Rule::Merge::never && at != begin; at--) {
			Entry& waiting = entries_[(at - 1) % kCapacity];
			if (waiting.afterPicBytes != afterPicBytes || waiting.song != song) {
				break; // A press between, or a song
			}
			if (rule.merge == Rule::Merge::addWithinEdit && ruleOf(waiting.command).merge == Rule::Merge::never) {
				break;
			}
			if (sameTarget(waiting.command, command)) {
				if (merge(waiting, *amount, rule.merge)) {
					return true;
				}
				break; // The firmware has just taken it
			}
		}
		if (end - begin == kCapacity) {
			return false;
		}
		Entry& entry = entries_[end % kCapacity];
		entry.command = command;
		entry.song = song;
		entry.afterPicBytes = afterPicBytes;
		entry.amount.store(amount != nullptr ? *amount : 0, std::memory_order_relaxed);
		end_.store(end + 1, std::memory_order_release);
		if (rule.holdsWhatFollows) {
			heldUntil_ = end + 1;
			heldSince_ = -1; // The next holding() starts the clock
		}
		return true;
	}

	/// Whether a command posted holds what follows it back still: nothing is to be sent the firmware meanwhile. Once the
	/// firmware's thread has taken it, it reads nothing before it has done it. now: seconds, on any steady clock. The firmware
	/// may take no commands for long (a song that loads while another plays waits for the player): one that has held for
	/// kLongestHold and isn't being done is given up on, and what follows it goes on.
	bool holding(double now) {
		if (heldUntil_ && int32_t(begin_.load(std::memory_order_acquire) - *heldUntil_) >= 0) {
			heldUntil_.reset();
		}
		if (!heldUntil_) {
			return false;
		}
		if (heldSince_ < 0) {
			heldSince_ = now;
		}
		if (now - heldSince_ < kLongestHold) {
			return true;
		}
		int waiting = 0; // Its amount: what holds never merges
		if (entries_[(*heldUntil_ - 1) % kCapacity].amount.compare_exchange_strong(waiting, kGivenUp,
		                                                                           std::memory_order_acq_rel)) {
			heldUntil_.reset();
		}
		return heldUntil_.has_value();
	}
	static constexpr double kLongestHold = 0.5;

	// From the firmware's thread.

	/// The next command to run, if there is one and the firmware has read the PIC bytes before it
	/// (serial_ports::picBytesRead()). Those of songs gone, or given up on, are dropped on the way, but for those whose rule
	/// says otherwise. At most kCapacity steps. It is the next until done() is called.
	std::optional<Taken> next(uint32_t picBytesRead) {
		uint32_t const end = end_.load(std::memory_order_acquire);
		uint32_t begin = begin_.load(std::memory_order_relaxed);
		for (; begin != end; begin_.store(++begin, std::memory_order_release)) {
			Entry& entry = entries_[begin % kCapacity];
			bool gone = entry.song != song_.load(std::memory_order_relaxed)
			            || entry.amount.load(std::memory_order_acquire) == kGivenUp;
			if (!gone && int32_t(picBytesRead - entry.afterPicBytes) < 0) {
				return std::nullopt;
			}
			int const amount = entry.amount.exchange(kTaken, std::memory_order_acq_rel);
			gone |= amount == kGivenUp;
			if (gone && !ruleOf(entry.command).toldOnceSongIsGone) {
				continue;
			}
			Taken taken{entry.command, gone};
			if (int* const its = amountOf(taken.command); its != nullptr) {
				*its = amount;
			}
			return taken;
		}
		return std::nullopt;
	}
	/// The one next() gave is done.
	void done() { begin_.store(begin_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
	/// It can't be done now: next() gives it again. Only for one without an amount.
	void notNow() {
		entries_[begin_.load(std::memory_order_relaxed) % kCapacity].amount.store(0, std::memory_order_release);
	}
	/// Whether a turn of Master is waiting whose turn it is: what is held as it was made has to be held until it is taken
	/// (turns_in_order.h).
	[[nodiscard]] bool masterWaits(uint32_t picBytesRead) const {
		uint32_t const end = end_.load(std::memory_order_acquire);
		for (uint32_t at = begin_.load(std::memory_order_relaxed); at != end; at++) {
			Entry const& entry = entries_[at % kCapacity];
			if (int32_t(picBytesRead - entry.afterPicBytes) < 0) {
				return false; // It and those behind it came after a press that isn't read yet
			}
			if (std::holds_alternative<TurnMaster>(entry.command)) {
				return true;
			}
		}
		return false;
	}
	/// next() and done().
	std::optional<Taken> take(uint32_t picBytesRead) {
		auto const taken = next(picBytesRead);
		if (taken) {
			done();
		}
		return taken;
	}

	/// Another song has taken the last one's place: the commands asked for until now are dropped.
	void newSong() { song_.fetch_add(1, std::memory_order_acq_rel); }

	/// From any thread: whether someone takes commands.
	bool isOpen() const { return open_.load(std::memory_order_acquire); }
	/// Someone takes commands from now on; what was asked for before is forgotten.
	void open() {
		dropAll();
		open_.store(true, std::memory_order_release);
	}
	/// Nobody takes them any more: those waiting are dropped, and so is what is posted from now on.
	void close() {
		open_.store(false, std::memory_order_release);
		dropAll();
	}

private:
	static constexpr int kGivenUp = INT_MIN + 1; ///< An amount of a command the surface gave up on
	static constexpr int kTaken = INT_MIN; ///< An amount the firmware has taken: nothing merges into it any more

	struct Entry {
		Command command{};
		uint32_t song = 0;
		uint32_t afterPicBytes = 0;
		std::atomic<int> amount{0}; ///< The command's, as merged since: both threads change it while it waits
	};

	static bool merge(Entry& waiting, int amount, Rule::Merge how) {
		int before = waiting.amount.load(std::memory_order_relaxed);
		int after = 0;
		do {
			if (before == kTaken) {
				return false;
			}
			after = how == Rule::Merge::latest
			            ? amount
			            : int(std::clamp<int64_t>(int64_t(before) + amount, -kMostAmount, kMostAmount));
		} while (!waiting.amount.compare_exchange_weak(before, after, std::memory_order_acq_rel));
		return true;
	}

	void dropAll() {
		newSong();
		begin_.store(end_.load(std::memory_order_acquire), std::memory_order_release);
	}

	std::array<Entry, kCapacity> entries_{}; ///< Entry n is at n % kCapacity
	std::atomic<uint32_t> begin_{0};         ///< Entries taken or dropped, ever: the firmware's thread writes it
	std::atomic<uint32_t> end_{0};           ///< Entries queued, ever: the surface's thread writes it
	std::atomic<uint32_t> song_{0};          ///< Counts the songs, written by the firmware's thread
	std::atomic<bool> open_{false};
	double heldSince_ = -1;             ///< The surface's thread's: when holding() was first asked of the last that holds
	std::optional<uint32_t> heldUntil_; ///< The surface's thread's: entries to be taken or dropped before more is sent
};

/// The one between the surface and the running firmware.
inline Queue& queue() {
	static constinit Queue theQueue;
	return theQueue;
}

/// What the firmware's thread says of the engine for the surface to show, as often as its task runs.
struct Says {
	std::optional<touch_strip_command::RowPlace> rows; ///< Where the view that is up is among its rows, if it has any
	bool selects = false; ///< Whether a track can be selected (SelectTrack) as things are
	bool operator==(Says const&) const = default;
};
namespace detail {
/// Says as bits, read and written whole: selects in bit 15; bit 31 with rows, those below in bits 16-30, above in 0-14.
inline std::atomic<uint32_t> saidBits{0};
} // namespace detail

/// The firmware's thread.
inline void say(Says const& what) {
	uint32_t bits = what.selects ? 0x8000u : 0;
	if (what.rows) {
		auto const clamp = [](int rows) { return uint32_t(std::clamp(rows, 0, 0x7FFF)); };
		bits |= 0x80000000u | clamp(what.rows->below) << 16 | clamp(what.rows->above);
	}
	detail::saidBits.store(bits, std::memory_order_release);
}
/// From any thread: what the firmware's thread last said.
inline Says says() {
	uint32_t const bits = detail::saidBits.load(std::memory_order_acquire);
	Says what{.rows = std::nullopt, .selects = (bits & 0x8000u) != 0};
	if ((bits & 0x80000000u) != 0) {
		what.rows = touch_strip_command::RowPlace{int(bits >> 16 & 0x7FFF), int(bits & 0x7FFF)};
	}
	return what;
}

} // namespace command_path
