// Note repeat (docs/push2-ux-spec.md 7.4): a held pad plays again and again at a rate, on the song's tick grid. Two
// threads meet here. The surface's says what is held and at which rate (press(), release(), setRate()...: commands in a
// lock-free ring, in order, none ever lost); the firmware's polls run(), which plays the pads through a Port (the
// firmware's own matrixDriver.padAction(), note_repeat_engine.h) with the velocity each was pressed at. No firmware
// headers: it builds wherever the surface core does.
#pragma once
#include "front_panel.h"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>

namespace note_repeat {

using front_panel::Pad;

/// The rates, by the number setRate() takes: 1/4, 1/4t, 1/8, 1/8t, 1/16, 1/16t, 1/32, 1/32t.
constexpr int kRates = 8;
constexpr int kDefaultRate = 4; ///< 1/16

/// What the firmware is doing as run() polls it.
struct Moment {
	bool noteView;           ///< Whether the pads play notes: the keyboard screen is up
	bool mayRepeat;          ///< Whether a pad played now plays a note, and not a shortcut or a root note setting
	bool playing;            ///< Whether the song's clock runs
	int64_t tick;            ///< The song's swung tick while it does; else a count running on at the song's tempo
	int32_t ticksPerQuarter; ///< Ticks in a quarter note
	bool recording;          ///< Whether the song is being recorded into
	int32_t tickMicroseconds = 0; ///< How long the song's tick lasts now, swung, in microseconds; 0 if not known
};

/// The firmware, as run() sees it. Used from the firmware's thread only.
class Port {
public:
	virtual ~Port() = default;
	virtual Moment now() = 0;
	/// Whether the firmware has the pad down.
	virtual bool isPressed(Pad pad) = 0;
	/// Presses the pad at this velocity (1-127), or releases it (0). False if the firmware can't take it now (the card
	/// routine is running): it did nothing, and is asked again.
	virtual bool play(Pad pad, int velocity) = 0;
	/// Presses the pad again for a repeat, as play() does: one on the song's grid, whose steps are this many to a half
	/// note, so a recording has it on its own step.
	virtual bool playRepeat(Pad pad, int velocity, int /*stepsPerHalfNote*/) { return play(pad, velocity); }
	/// Note view was left with pads held: ends their notes, which no release reaches from another view.
	virtual void endNotes() = 0;
	/// Whether PIC bytes wait for the firmware to read: a button pressed or released before a pad here may still be
	/// among them, and the pad mustn't overtake it (a pad after Shift is a shortcut).
	virtual bool picPending() { return false; }
};

class Repeater {
public:
	// From the surface's thread.
	/// Off, held pads stop repeating and go on sounding until they are released.
	void setOn(bool on) { send({Command::Kind::on, {}, uint8_t(on)}); }
	void setRate(int rate) { send({Command::Kind::rate, {}, uint8_t(rate)}); }
	/// Presses the pad at this velocity (1-127), then repeats it while it is held and repeat is on. With repeat off it is
	/// only held: so Note view's pads play at the velocity struck, which the PIC link can't carry.
	void press(Pad pad, uint8_t velocity) { send({Command::Kind::press, pad, velocity}); }
	/// Repeats a pad that was pressed on the front panel, not here: its release goes to the front panel too.
	void adopt(Pad pad, uint8_t velocity) { send({Command::Kind::adopt, pad, velocity}); }
	/// The velocity of a held pad's next repeats (1-127).
	void setVelocity(Pad pad, uint8_t velocity) { send({Command::Kind::velocity, pad, velocity}); }
	/// Releases a pad pressed here, or forgets an adopted one.
	void release(Pad pad) { send({Command::Kind::release, pad, 0}); }
	/// Releases every pad, and turns repeat off.
	void releaseAll() { send({Command::Kind::releaseAll, {}, 0}); }
	/// Sends on what a full ring kept waiting. Called now and then (each pump of the surface).
	void flush();
	/// Whether the firmware was in Note view at the last run(), and someone runs it. From any thread.
	bool inNoteView() const { return inNoteView_.load(std::memory_order_acquire); }

	// From the firmware's thread.
	/// Plays what is due. Polled about every millisecond.
	void run(Port& port);
	/// The presses that wait in the ring are dropped, and so are their releases: a song has just been loaded.
	void forgetPresses() { forgetUntil_ = sent_.load(std::memory_order_acquire); }
	/// When run() won't be called any more: releases every pad held here, whatever waits in the ring.
	void stop(Port& port);

private:
	struct Command {
		enum class Kind : uint8_t { on, rate, press, adopt, velocity, release, releaseAll };
		Kind kind;
		Pad pad;
		uint8_t value;
	};
	struct Held {
		Pad pad;
		uint8_t velocity;
		bool adopted;     ///< Pressed on the front panel, which releases it
		bool seen;        ///< Whether the firmware has had it down
		bool note;        ///< Whether its press played a note, not a shortcut (Shift held): only a note repeats
		bool repeating;   ///< Whether it plays again: not once Note view is left, nor if its press was no note
		bool released;    ///< Released for a repeat, at step, whose press is still to come
		bool opens;       ///< Whether the song's clock began just now: a step exactly now is played, however recorded
		int64_t step;     ///< The last grid step it played at, or is to be pressed at
	};
	/// Where the song is on the rate's grid.
	struct Grid {
		int64_t tick;
		int32_t ticksPerQuarter;
		int32_t tickMicroseconds = 0; ///< As Moment has it
		int64_t floor(int rate) const;
		/// The step a press now counts as: the next one if it is at most a 64th ahead, and half a step, else floor().
		int64_t played(int rate) const;
		int64_t soon(int rate) const;    ///< The step begun by lead(rate) from now
		/// The last step wholly before now: one begun less than a tick (at 96 a quarter note) ago is still to come
		int64_t before(int rate) const;
		int64_t aTick() const; ///< A tick at 96 a quarter note, in the song's ticks: at least one
		/// aTick(), or more where the ticks go by faster (a fast tempo, the short half of a swung pair): at least 3 ms,
		/// but no more than half a step at the rate
		int64_t lead(int rate) const;
	};

	void send(Command command);
	bool push(Command const& command);
	/// Whether a press or release has to wait (a run more) for the PIC bytes the firmware has still to read.
	bool waitForPic(Port& port);
	/// Does what a command says; false if it has to wait.
	bool obey(Command const& command, Port& port, Moment const& moment);
	void followClock(Moment const& moment);
	void repeat(Port& port, Moment const& moment);
	Held* find(Pad pad);
	void forget(Held* held);
	Grid grid(Moment const& moment) const;

	static constexpr size_t kRing = 256;
	std::array<Command, kRing> ring_{};
	std::atomic<size_t> sent_{0};  ///< Commands put in the ring, ever: the surface's thread writes it
	std::atomic<size_t> taken_{0}; ///< Commands taken out, ever: the firmware's thread writes it
	std::deque<Command> waiting_;  ///< The surface's thread's: commands the ring had no room for, in order
	std::atomic<bool> inNoteView_{false};

	// The firmware's thread's
	size_t forgetUntil_ = 0; ///< The presses among the commands before this one, as sent_ counts them, are forgotten
	static constexpr size_t kMaxHeld = size_t(front_panel::kColumns) * front_panel::kRows; ///< Every pad
	std::array<Held, kMaxHeld> held_{};                                                    ///< In the order pressed
	size_t heldCount_ = 0;
	bool on_ = false;
	int rate_ = kDefaultRate;
	bool wasPlaying_ = false;
	int64_t lastTick_ = 0;
	int64_t origin_ = 0;  ///< The tick the grid starts from while the song is stopped
	bool wasNoteView_ = false;
	bool blocked_ = false; ///< Whether a command at the ring's front still waits, and those behind it
	int pressWaited_ = 0; ///< Runs the press at the ring's front has waited for the front panel's release of its pad
	int picWaited_ = 0;   ///< Runs the press or release at the ring's front has waited for the PIC bytes before it
};

/// The one the surface plays and the firmware polls (note_repeat_engine.h).
Repeater& surfaceRepeater();

} // namespace note_repeat
