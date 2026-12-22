// The offline codec (the bounce profile, Dex liw2iywv): the SSI's DMA rings with no sound card behind them, and the OS
// timer the scheduler keeps its clock on. audio_engine.cpp is built unchanged and renders into the TX ring ahead of the
// DMA position, as on the Deluge; here the "DMA" takes what it has rendered at once, every time the engine asks where
// the DMA is, and hands it to a sink. It always leaves the engine the same room to render into (kRoom frames) with the
// rest of the ring queued, so the engine never sees itself falling behind.
//
// The clock: while frames are being taken, the OS timer (the scheduler's getSystemTime() and getSystemTicks()) moves
// only with them, 1/44100 s a frame, so every task and the engine's own render-cost figures (getSystemTicks() around a
// render: 0) see the song's time, not the wall's, however fast or slow the host renders. Before and after, and while
// the DMA holds, it runs at real time from where it was. The running clocks (the MTU2 timers: delayMS(), PIC::read())
// stay on the real host clock (host_clock_real.cpp).
//
// The scheduler's idle hook (idle()) moves that clock on to the next task when nothing is due.
//
// On the firmware's thread only: take() and the engine run on the same thread (the bounce's).
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>

namespace host_audio_offline {
/// The room the engine is given to render into, in frames; the rest of the 128-frame ring is queued.
constexpr uint32_t kRoom = 32;

/// What takes the frames: interleaved L, R, as the engine wrote them to the ring (32-bit, the codec's left-justified
/// 24 bits in the top).
using Sink = std::function<void(int32_t const* frames, size_t count)>;

/// From now on, the engine's frames go to the sink, up to this many more; then the DMA holds (no room) until take()
/// is called again. Until the first take(), the DMA holds: the engine renders nothing.
void take(uint64_t frames, Sink sink);
/// Frames taken since the program started.
uint64_t taken();
/// Whether the DMA holds: the frames asked for are all taken.
bool holding();
/// The scheduler's idle hook (TaskManager::idleHook) while bouncing: nothing is due for this long. While frames are
/// taken, the clock is moved on by that much at once (the clock stands still otherwise, so waiting would be for
/// ever; at least 10 us, so a due task that isn't ready yet becomes so); else the thread sleeps for it, at most 180 us, as host_main.cpp's own hook.
void idle(double secondsUntilDue);
} // namespace host_audio_offline
