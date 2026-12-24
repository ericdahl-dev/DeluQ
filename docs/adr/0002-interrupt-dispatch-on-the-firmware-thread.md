# 0002: Interrupt dispatch runs on the firmware's thread; only counters are published from another

Date: 2026-12-12. Ticket peuaufx3 (one host time module). The counters' thread was removed on 2026-12-24: ADR 0010
supersedes that part. Interrupt dispatch stands as decided here.

## Context

On the Deluge an interrupt preempts whatever runs, except where the firmware masks it: `Song::renderAudio()` masks
everything below `RENDER_INTERRUPT_MASK`, and `CriticalSectionGuard` masks all of them. On the host those guards do
nothing (`host/timers_interrupts/timers_interrupts.h`), and a second thread can't stop the firmware's thread while a
handler runs. A handler such as `midiAndGateTimerGoneOff()` changes the audio engine's scheduled outputs and the MIDI
output buffers that the audio routine changes too.

The firmware also polls the running clocks' counters (`*TCNT[TIMER_SYSTEM_SLOW]`) in busy-waits (`delayMS()`,
`OLED::freezeWithError()`), where no host code runs: plain memory reads that the host can't intercept.

## Decision

- **Interrupt dispatch** (`host_time::dispatchInterrupts()`) runs the handlers on the thread that calls it, and the
  host calls it only on the firmware's own thread, where the firmware is between its own steps: the stepped host
  clock's `step()` in tests; in the headless profile the MIDI/gate host timer ticket (pv7czb8k) chooses the point,
  e.g. a scheduler task. It never runs on the ALSA thread and takes no lock. Dispatch doesn't nest
  (`intc_func_active`).
- **The running clocks' counters** are a pure function of the host clock, so the real host clock's adapter publishes
  them from a thread of its own every 100 us once start-up has set them up (at SCHED_FIFO 1, catching up in
  bounded steps since ADR 0003); the firmware only reads them.
  Each counter is an aligned 16-bit halfword, stored with one relaxed atomic store, and we rely on the host (ARMv7,
  x86) making an aligned halfword access single-copy atomic, so the firmware's plain volatile reads never see half
  of an update.

## Consequences

- No handler races the audio routine, and the guards can stay no-ops.
- An interrupt is late by up to the time to the next dispatch; an interrupt timer started between two dispatches
  counts from the earlier one, or from its setup (`setupTimerWithInterruptHandler()`) if none has run since, so it
  can fire early by that much (the MIDI/gate handler sends only what's due and re-arms, so an early call sends
  nothing).
- `delayMS()` ends on the real clock if the publishing thread runs at least every ~240 us (8 slow counts); if it is
  held off longer at the wrong moment, the wait runs one more 16-bit wrap of the slow timer (about 2 s). On the shared
  board it was, about 100 times a second: ADR 0003 changes the publisher so it can't.
- The engine profile (RenderSpike) sets no timer up, so its counters read 0 as before and its render is unchanged.

## Update, 2026-12-21 (Dex exz8vwb8)

The headless profile's point is a task of the firmware's scheduler (`usb_midi_link.cpp`, priority 1, about every half
millisecond), so the MIDI/gate output timer sends the MIDI the engine queues (USB MIDI out). It runs only while USB
MIDI out is on (`HEADLESS_USB_MIDI`, on unless 0): nothing else on the board listens. Until then nothing dispatched it
outside the stepped host clock's tests.
