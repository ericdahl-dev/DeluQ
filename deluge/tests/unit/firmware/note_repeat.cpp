#include "note_repeat.h"
#include <algorithm>
#include <type_traits>
#include <utility>

namespace note_repeat {
namespace {
/// Each rate's steps in a half note: 1/4 is 2, 1/4t 3... Whole numbers, so steps of any length (1/32t at a coarse
/// resolution is a fraction of a tick) are found without rounding one from another, and never drift.
constexpr int kStepsPerHalfNote[kRates] = {2, 3, 4, 6, 8, 12, 16, 24};
/// The swung tick count can come out a tick lower than it just was, where one half of a swung pair of notes is worked
/// out from its start and the other from its end. The song jumping back (restarted, or the count-in over) is more.
constexpr int64_t kTickJitter = 2;
/// Runs a press waits (about 50 ms) for the firmware to release a pad the front panel pressed: its release is on the
/// way over the PIC link, and after the press it would end the note. And runs a press or release waits for the
/// firmware to read the PIC bytes that wait (it reads them every 5-10 ms), since a button before it may be among them.
constexpr int kMaxPressWait = 50;
/// The least time a repeat is released ahead of its step while recording: more than the 2 ms the firmware's scheduler
/// leaves between runs at most (note_repeat_engine.cpp), so one always falls in it.
constexpr int64_t kLeadMicroseconds = 3000;

int64_t floorDivide(int64_t a, int64_t b) {
	int64_t const q = a / b;
	return a % b != 0 && (a < 0) != (b < 0) ? q - 1 : q;
}
} // namespace

int64_t Repeater::Grid::floor(int rate) const {
	return floorDivide(tick * kStepsPerHalfNote[rate], 2 * int64_t(ticksPerQuarter));
}
int64_t Repeater::Grid::played(int rate) const {
	// Half a step, and a 64th (a sixteenth of a quarter note), both in ticks * kStepsPerHalfNote
	int64_t const early = std::min<int64_t>(ticksPerQuarter, int64_t(ticksPerQuarter) * kStepsPerHalfNote[rate] / 16);
	return floorDivide(tick * kStepsPerHalfNote[rate] + early, 2 * int64_t(ticksPerQuarter));
}
int64_t Repeater::Grid::soon(int rate) const {
	return Grid{tick + lead(rate), ticksPerQuarter}.floor(rate);
}
int64_t Repeater::Grid::before(int rate) const {
	// A step begun less than a tick (at 96 a quarter note) ago is still to come: at a finer resolution the first run
	// after the song starts may see it a tick or two in
	return floorDivide((tick - aTick() + 1) * kStepsPerHalfNote[rate] - 1, 2 * int64_t(ticksPerQuarter));
}
int64_t Repeater::Grid::aTick() const {
	// About 6 ms at 100 BPM, whatever the resolution: the runs, a millisecond or two apart, must see it
	return std::max(1, ticksPerQuarter / 96);
}
int64_t Repeater::Grid::lead(int rate) const {
	int64_t const ticks = tickMicroseconds > 0 ? (kLeadMicroseconds + tickMicroseconds - 1) / tickMicroseconds : 0;
	// Never more than half a step: with the most swing a step's ticks can go by in less than 3 ms, and a longer lead
	// would release the pad for a step after the next one, skipping those between
	int64_t const halfAStep = ticksPerQuarter / kStepsPerHalfNote[rate];
	return std::max(aTick(), std::min(ticks, halfAStep));
}

bool Repeater::push(Command const& command) {
	size_t const sent = sent_.load(std::memory_order_relaxed);
	if (sent - taken_.load(std::memory_order_acquire) == kRing) {
		return false;
	}
	ring_[sent % kRing] = command;
	sent_.store(sent + 1, std::memory_order_release);
	return true;
}

void Repeater::send(Command command) {
	waiting_.push_back(command);
	flush();
}

void Repeater::flush() {
	while (!waiting_.empty() && push(waiting_.front())) {
		waiting_.pop_front();
	}
}

Repeater::Held* Repeater::find(Pad pad) {
	auto const end = held_.begin() + heldCount_;
	auto const it = std::find_if(held_.begin(), end, [pad](Held const& h) { return h.pad == pad; });
	return it != end ? &*it : nullptr;
}

void Repeater::forget(Held* held) {
	std::move(held + 1, held_.data() + heldCount_, held);
	heldCount_--;
}

Repeater::Grid Repeater::grid(Moment const& moment) const {
	return {moment.playing ? moment.tick : moment.tick - origin_, moment.ticksPerQuarter, moment.tickMicroseconds};
}

void Repeater::run(Port& port) {
	Moment const moment = port.now();
	if (moment.ticksPerQuarter <= 0) {
		return;
	}
	followClock(moment);
	// Before the commands: one may release the pad whose note is to be ended
	if (!moment.noteView) {
		if (wasNoteView_ && heldCount_ > 0) {
			port.endNotes();
		}
		for (size_t i = heldCount_; i-- > 0;) {
			held_[i].repeating = false;
			if (held_[i].released) {
				forget(&held_[i]); // Its press would be another view's, and its release has been played
			}
		}
	}
	size_t const sent = sent_.load(std::memory_order_acquire);
	blocked_ = false;
	for (size_t taken = taken_.load(std::memory_order_relaxed); taken != sent; taken++) {
		Command const& command = ring_[taken % kRing];
		bool const press = command.kind == Command::Kind::press || command.kind == Command::Kind::adopt;
		bool const forgotten = press && std::make_signed_t<size_t>(forgetUntil_ - taken) > 0;
		// A press forgotten isn't held, so its release does nothing
		if (!forgotten && !obey(command, port, moment)) {
			blocked_ = true;
			break;
		}
		taken_.store(taken + 1, std::memory_order_release);
	}
	wasNoteView_ = moment.noteView;
	repeat(port, moment);
	inNoteView_.store(moment.noteView, std::memory_order_release);
}

void Repeater::followClock(Moment const& moment) {
	bool const jumpedBack = moment.tick < lastTick_ - kTickJitter;
	if (moment.playing != wasPlaying_ || (moment.playing && jumpedBack)) {
		if (!moment.playing) {
			origin_ = moment.tick; // The next repeat is a whole step after the stop
		}
		Grid const now = grid(moment);
		// The song's grid begins: a step exactly now, its first, is played
		bool const restarted = moment.playing && wasPlaying_; // As the count-in's end does
		int64_t const last = Grid{lastTick_, moment.ticksPerQuarter}.floor(rate_);
		for (size_t i = 0; i < heldCount_; i++) {
			Held& held = held_[i];
			if (restarted && !held.released && held.step > last) {
				held.step = now.floor(rate_); // Pressed early for the step that is the first one now
				continue;
			}
			int64_t const step = moment.playing ? now.before(rate_) : now.floor(rate_);
			held.step = held.released ? now.floor(rate_) : step; // One released is pressed at once
			held.opens = moment.playing;
		}
		lastTick_ = moment.tick;
	}
	lastTick_ = std::max(lastTick_, moment.tick);
	wasPlaying_ = moment.playing;
}

bool Repeater::waitForPic(Port& port) {
	if (port.picPending() && picWaited_ < kMaxPressWait) {
		picWaited_++;
		return true;
	}
	picWaited_ = 0;
	return false;
}

bool Repeater::obey(Command const& command, Port& port, Moment const& moment) {
	using Kind = Command::Kind;
	Held* held = find(command.pad);
	switch (command.kind) {
	case Kind::on:
		for (size_t i = 0; i < heldCount_ && command.value && !on_; i++) {
			held_[i].repeating = held_[i].note;
			if (!held_[i].released) {
				held_[i].step = grid(moment).played(rate_);
			}
		}
		on_ = command.value;
		return true;
	case Kind::rate:
		rate_ = std::min<int>(command.value, kRates - 1);
		for (size_t i = 0; i < heldCount_; i++) {
			// One released for a step the new rate may not have is pressed by the next tick, not a long step later
			held_[i].step = held_[i].released ? grid(moment).soon(rate_) : grid(moment).floor(rate_);
		}
		return true;
	case Kind::press:
	case Kind::adopt: {
		bool const adopted = command.kind == Kind::adopt;
		if (held != nullptr || heldCount_ == kMaxHeld) {
			return true;
		}
		if (!adopted) {
			if (waitForPic(port)) {
				return false;
			}
			if (port.isPressed(command.pad) && pressWaited_ < kMaxPressWait) {
				pressWaited_++;
				return false;
			}
			if (!port.play(command.pad, command.value)) {
				return false;
			}
			pressWaited_ = 0;
		}
		if (heldCount_ == 0 && !moment.playing) {
			origin_ = moment.tick; // With no song to be in time with, the first pad held starts the grid
		}
		held_[heldCount_++] = {.pad = command.pad,
		                       .velocity = command.value,
		                       .adopted = adopted,
		                       .seen = !adopted,
		                       .note = moment.mayRepeat,
		                       .repeating = moment.mayRepeat,
		                       .released = false,
		                       .opens = false,
		                       .step = grid(moment).played(rate_)};
		return true;
	}
	case Kind::velocity:
		if (held != nullptr) {
			held->velocity = command.value;
		}
		return true;
	case Kind::release:
		if (held == nullptr) {
			return true;
		}
		if (!held->adopted && !held->released && (waitForPic(port) || !port.play(held->pad, 0))) {
			return false;
		}
		forget(held);
		return true;
	case Kind::releaseAll:
		while (heldCount_ > 0) {
			Held& last = held_[heldCount_ - 1];
			if (!last.adopted && !last.released && !port.play(last.pad, 0)) {
				return false;
			}
			heldCount_--;
		}
		on_ = false;
		return true;
	}
	return true;
}

// A repeat releases its pad on the step and presses it again at once, so the firmware never starts a note of the clip's
// in the pad's place. Recording, it releases the pad a tick before: on the step, the release would end the note the
// loop's last pass recorded there, not the one before it. A run too late for that plays no repeat: the note goes on.
void Repeater::repeat(Port& port, Moment const& moment) {
	int64_t const step = grid(moment).floor(rate_);
	int64_t const soon = grid(moment).soon(rate_);
	for (size_t i = 0; i < heldCount_; i++) {
		Held& held = held_[i];
		if (!held.released) {
			bool const pressed = port.isPressed(held.pad);
			held.seen |= pressed;
			if (held.seen && !pressed) {
				held.repeating = false; // Released some other way: nothing here may press it again
			}
			bool const opens = std::exchange(held.opens, false);
			int64_t const due = moment.recording ? soon : step;
			if (due <= held.step) {
				continue;
			}
			bool const tooLate = moment.recording && step > held.step && !opens;
			// However many steps went by, one repeat: no burst after a late run or a pause
			held.step = tooLate ? step : due;
			held.released = !tooLate && on_ && held.seen && held.repeating && moment.mayRepeat && port.play(held.pad, 0);
		}
		// With repeat off meanwhile the note is only held again, at once
		// An adopted pad's release may be among the commands that wait, and already played by the front panel
		bool const mayBeLetGo = held.adopted && blocked_;
		if (held.released && (step >= held.step || !on_) && moment.mayRepeat && !mayBeLetGo
		    && port.playRepeat(held.pad, held.velocity, kStepsPerHalfNote[rate_])) {
			held.released = false;
			held.step = std::max(held.step, step);
		}
	}
}

void Repeater::stop(Port& port) {
	taken_.store(sent_.load(std::memory_order_acquire), std::memory_order_release);
	for (size_t i = 0; i < heldCount_; i++) {
		if (!held_[i].adopted && !held_[i].released) {
			port.play(held_[i].pad, 0);
		}
	}
	heldCount_ = 0;
	on_ = false;
	inNoteView_.store(false, std::memory_order_release);
}

Repeater& surfaceRepeater() {
	static Repeater theRepeater;
	return theRepeater;
}

} // namespace note_repeat
