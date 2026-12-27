# Audit: the firmware's hardware-tuned timing on the UNO Q

Checked at master 0819482 (upstream DelugeFirmware ea67ca5); line numbers in host files changed since by #73 and #74 updated to master 801ef27. Date: 2026-12-21. Dex ticket cnrywwp5.

**Status, 2026-12-26 (not a new audit):** the text below is as of 2026-12-21. Summary items 1 (a song that uses a sample ends the engine) and 3 (sample streaming never runs) are long fixed: sampled synths, audio clips and streaming play, and PC suites' SampleStreaming, SampledSynth and AudioClip groups run them on a card of 32 KiB clusters in CI. The other rows were not checked again for this note.

An upstream contributor warned that the Deluge firmware is full of hand-tuned "magic numbers" set on the Deluge's
Renesas RZ/A1L (one Cortex-A9 core at 400 MHz), that 64-bit builds break its code, that NEON may be missing, and that
without a Deluge you can't tell a hardware problem from a firmware one. He suggested a stress test: the Deluge plays
about 100 raw synth voices, or 50-60 with filters, and has a limit on how many samples it can stream. This audit checks
each of those warnings against what DeluQ builds and runs on the UNO Q: the audio routine and its CPU load, the drivers,
timers and waits, and the DSP, NEON and build flags. It says where the risk is real, where the warning doesn't apply and
why, and what to measure next. Nothing here was run on the board for this audit. Each claim says how it was checked:
read in the code, found in a built binary, measured on a PC, or inferred and not run.

## Summary: the real risks, ranked

### Read this first: "0 underruns" is not proof, and the load figure is a mean

The underrun count on the status line and the dashboard counts only one kind of failure: ALSA's player thread being late
(`snd_pcm_writei()` returning `-EPIPE`, `host_audio_alsa.cpp:74-79`, read at `deluq_instance.cpp:221-225`). It can't see
the other kind, the engine being late. The player copies the next 32 frames out of the ring at `txFrame` whether or not
the engine has rendered them (`host_audio_alsa.cpp:61-70`). If the engine is behind, the player plays what the ring held
128 frames (2.9 ms) earlier: an audible glitch, counted as 0.

The engine has its own count of late renders, compiled into deluq: `noteRenderHeadroom()` (`audio_engine.cpp:970-983`)
compares the time since the last render with what was queued then, and keeps `renderHeadroom` (underruns, near misses,
fewest samples queued). Nothing on DeluQ logs it or puts it on the dashboard. The Deluge's settings menu shows it
(`menus.cpp:2133-2151`), so it can be read on the Push at the end of a run, but leaving that menu ends the engine today
(manual, known issues). That count also reads low, because the queue figure it trusts is optimistic by about 32 samples
nearly all the time (summary item 6).

So the runs on record that report 0 underruns prove only that the player kept up. ADR 0009's three runs with the
firmware's thread ordinary had worst audio-routine calls of 824, 1739 and 4361 us. The 4361 us call is longer than the
whole 128-frame ring (2.9 ms); 1739 us is more than two periods. Their underrun counts weren't recorded. That they
glitched is inferred, not run.

The headroom figures need the same care:

- The worst audio-routine call in a recent board run was 468 us (from the PM's board run; the manual records 513 us at
  6.8 % load, ADR 0009 536-702 us). Against one 32-frame period, 726 us, that is about 64 % of the period used in the
  worst case.
- That yardstick cuts both ways. The engine's real deadline is what is queued in the ring, typically about 96 samples
  (2.2 ms) and at most 128 (2.9 ms), so one 468 us call has more room than 726 us suggests. But nothing measures the gap
  between calls, which is where a late render comes from, and the queue figure is optimistic. Neither reading is
  reassurance.
- The "audio load" of about 7 % is a mean of wall-clock time: the seconds spent inside `timedAudioRoutineTask()`
  (`host_main.cpp:77-85`) over the status period (`deluq_instance.cpp:430`; the dashboard divides by the time since the
  last publish, `hdmi_shared.h:83`). It includes calls that do nothing, output, up to two renders, song ticks and any
  preemption. It is not CPU time, not scaled for the clock speed, and leaves out the other scheduler tasks, the player,
  the publisher and the surface threads. It is not what the engine culls by. A 7 % mean says nothing about a 64 % spike.

### Ranked by consequence on the board

The top risks share one cause: a host stand-in that aborts deluq when the engine reaches it. "Stand-ins that end the
engine", after the table, lists all 16 linked into deluq, ranked by how likely a normal song hits them.

1. **Loading any song that uses a sample ends the engine.** HIGH, measured on PC; inferred for the board, not tried
   there. The host's allocator is the parameter tests' mock (`tests/unit/firmware/CMakeLists.txt:109,111`), which has no
   stealable memory. Reading a sample's header loads a cluster at once; when the loader lets go of it, the firmware files
   it as stealable (`audio_file_manager.cpp:1571`), and that host stand-in aborts (`unbuilt_memory.cpp:18-23`). On the PC
   (headless profile, the one deluq links) the load stopped with "Unbuilt firmware function called: void
   GeneralMemoryAllocator::putStealableInAppropriateQueue(Stealable*)", from `Song::loadAllSamples()` via
   `load_song_ui.cpp:485`. With those two functions made to do nothing, in a scratch copy only, the next step failed:
   the mock never reports a stealable region, so `SampleCluster::getCluster()` calls `FREEZE_WITH_ERROR("invalid")`
   (`sample_cluster.cpp:190-191`), which then segfaults (item 4). The engine service restarts the engine; if the card's
   own song uses a sample, every restart ends the same way (inferred). This is not a timing constant, but it is a
   hardware stand-in, and it blocks the contributor's sample-streaming test. Filed as Dex j3j0pspo.
2. **Any sound with a delay ends the engine.** HIGH, found in the built binary, not run. A delay turned up (feedback
   above its minimum), on a sound or on the song's effects, sets up its buffer with the free function `allocLowSpeed()`
   (`dsp/delay/delay_buffer.cpp:48`, from `Delay::setupWorkingState()`; the armhf deluq's `DelayBuffer::init()` calls
   it), whose host stand-in aborts (`unbuilt_memory.cpp:9-11`). The card's song and saved preset have every delay's
   feedback at its minimum (`delayFeedback="0x80000000"`), which is why no board run has hit this. Delay is a common
   setting in presets (not yet checked against the factory presets), so this may be hit more often than samples. The
   stutter effect uses the same buffer.
3. **Behind item 1, sample streaming never runs.** HIGH, code-verified, not run (the crash comes first). The host's
   card interrupt functions do nothing (`host_card.cpp:95-102`): `sd_async_init()` never registers the firmware's
   callback, so `nextClusterRead()` (`audio_file_manager.cpp:1368-1394`), the only reader of the loading queue, is never
   called, and no queued cluster is read. A queued cluster still loads at once if something later asks for it
   immediately (`sample_cluster.cpp:208-213`), which audio clips do (`audio_clip.cpp:545,1482`), so their first clusters
   may play. Voices don't: synth and kit sample ranges, streaming ahead and the time stretcher all only enqueue
   (`multisample_range.cpp:73`, `voice_sample.cpp:417,1096`, `sample_low_level_reader.cpp:314,391`). Expected effect: a
   sound's sample is silent or stops after what was loaded, and every song load with samples waits the full 5 s at
   `load_song_ui.cpp:490` (by the code, not measured). The card image has no samples, so no board run has played one.
4. **Any firmware error ends the engine.** MED-HIGH, the segfault measured on PC (item 1's second step).
   `FREEZE_WITH_ERROR` reaches `OLED::freezeWithError()`, which reads the RZ/A1's DMA controller at its real address
   (`oled.cpp:1293`, `dmac_iodefine.h:408`); on Linux that is a segmentation fault. On the Deluge the same error shows a
   message and resumes on a press of the select knob. The host notes this already (`popup_display.cpp:118-120`). Past
   the segfault, the freeze screen then waits for the select knob in a loop with no timeout
   (`wait_for_select_encoder_press()`, `hid/display/display.cpp:98-103`); a host fix must skip that too, or the
   firmware's thread spins there for good.
5. **Any DX7 sound ends the engine, on load.** HIGH, found in the built binary, not run. When an oscillator becomes
   DX7 (a song or preset loads it, or DX7 is chosen), `Source::setOscType()` calls `ensureDxPatch()`
   (`source.cpp:338-350`), which sets up the DX7 engine with `allocMaxSpeed()` (`dsp/dx/engine.cpp:37`) and each patch
   with `allocLowSpeed()` (`engine.cpp:65`). Both are free-function host stand-ins that abort (`unbuilt_memory.cpp:9-14`),
   so the engine ends before any note plays, Mark I engine included. Behind that, the Modern engine's render calls
   `neon_fm_kernel` (`fm_op_kernel.cpp:21,44`), whose stand-in aborts too (`unbuilt_dsp.cpp:47-52`; disassembly shows
   it calling `unbuiltFirmware()`). The real assembly (`dsp/dx/neon_fm_kernel.s`) is plain ARMv7 NEON and would run on
   the A53, but assembling it alone fixes nothing: the allocator stand-ins come first.
6. **The ring position is about 32 samples behind.** MED-HIGH, read in the code, not measured. On the Deluge the DMA
   pointer moves every sample. On DeluQ the player copies frames `at` to `at + 31` out of the ring at once, blocks in
   `snd_pcm_writei()`, and only then moves `txFrame` to `at + 32` (`host_audio_alsa.cpp:61-94`, read through
   `getTxBufferCurrentPlace()` at :209); then it copies the next 32 at once. So for nearly the whole period the 32 frames
   at `txFrame` are already taken, and the engine's figure of what is queued is about 32 samples too high. That is more
   than its render safety margin of 20 (`kRenderSafetyMargin`, `audio_engine.cpp:238`) and more than the hard cull's
   16 samples above empty: what the engine takes for empty is really 32 past empty. Its own late-render count
   (`noteRenderHeadroom()`) has the same bias. Near overload the engine culls too late: a silent glitch.
   Fixed since (3cvz1lmx, ea1nswib), not yet tried on the board: the player waits for the card to have room before it
   copies a period, so the frames at the position are still the engine's to render until the position moves, and the
   queue figure is right to within a period, with no bias either way. The position still moves 32 frames at a time.
   Measured on the board (M3, 2 h of the demo song with a recorder): the card's periods do bunch. In events about 306 s
   apart, often two about 1.05 s apart, the player hears nothing from the card for 2.1 to 2.8 ms, then hands it three or
   four periods within about 15 us. The engine's own calls ran on time meanwhile, and the card's 128-frame buffer
   (2.9 ms) covered it, once with only a few frames to spare by our estimate; but the engine saw 96 frames go at once and culled a
   voice: 33 of that run's 36 culls. The engine is now shown such periods half a period apart
   (`tests/unit/firmware/ring_position.h`). What stalls the card's periods is not known. The intervals between
   events cluster at 305.2 to 305.3 s and about 1.1 s more over the 2 h, which points to a periodic job or driver on the board rather than two clocks drifting past each
   other; one of the engine's own late wake-ups fell at the same point, so it may be the 2 ms stall seen there too.
7. **The clock speed is not fixed, and the engine reads slow renders as load.** MED, inferred, not run. The board runs
   the schedutil governor from 300 MHz to 2016 MHz. The four A53s likely share one clock, which follows the busiest
   thread (the player, the counter publisher at about 5 % of a core, the surface) and which schedutil updates at most
   every `rate_limit_us`. The shared clock may sit low when the board is lightly loaded; a render at the minimum clock
   would take up to about 6.7 times as long. Whether it ever does is M2's question. The engine costs renders by
   wall-clock time (`audio_engine.cpp:1107-1108`), so a slow render, or a preempted one, raises its CPU "direness" at
   once; direness falls one step per 1/8 s, which means cheaper oscillators and filters, and possibly culled voices, for
   up to about 1.75 s. This is the real form of the "tuned at 400 MHz" warning on DeluQ.
8. **The hosted build drops two firmware flags.** MED, measured on PC. The firmware is built with `-fsigned-char` and
   `-ffast-math` (`deluge/CMakeLists.txt:163,166`); deluq with neither (`deluge/tests/CMakeLists.txt:55-61`). armhf GCC
   makes `char` unsigned. Compiled both ways at -O2 for armhf, 96 of 440 engine objects produce different code, among
   them `audio_engine.cpp`, `sound.cpp`, `voice_sample.cpp` and `song.cpp`. Whether any difference is a bug is not
   known. x86 CI has signed `char`, so CI matches the Deluge and the board doesn't: a firmware difference that would
   look like a hardware one.
   Fixed since (3lvylvm2): both flags are on, `-ffast-math` for the engine's sources only, on ARM. An offline render of the
   demo song, the same to the bit every time, is unchanged by either on armhf. With the engine's floating-point parts
   turned on (the Mutable and Digital reverbs, the VA and physical synths, the trio effect) `-ffast-math` moves single
   samples by at most 1 step of 16 bits; `-fsigned-char` moves none.
9. **Wavetables and pitch detection end the engine.** MED, read in the code and found in the binary; not reachable from
   today's card. Loading a wavetable oscillator sets up its NE10 FFTs on load (`wave_table.cpp:210,699,719`, through
   `fft_config_manager.cpp:32`), and sample pitch detection does too (`sample.cpp:1324`); their host stand-ins abort
   (`unbuilt_dsp.cpp:53-63`). A wavetable is a sample, so item 1 comes first.
10. Smaller, each MED or LOW until measured: the MIDI/gate output timer is dispatched by a scheduler task, not an
   interrupt (jitter unmeasured); the gold knobs see synthetic encoder timing and accelerate on slow turns; the physical
   engine's cost per voice on the A53 is unknown; the allocator stand-in searches every live allocation on each free.

## Where the warning doesn't apply, and why

- **No cycle-count delay loops run.** Every wait compiled and linked into deluq counts a timer register or the
  scheduler's wall time, except the freeze screen's wait for the select knob (`display.cpp:98-103`), which today the
  segfault comes before (item 4). The firmware's spin delays `delayMS()` and `delayUS()` are compiled but not linked (no
  symbol in an armhf deluq built from PR #70's branch); their callers aren't linked or reached either: `deluge_main()`,
  `setupOLED()`, `SampleCluster::ensureNoReason()` (`sample_cluster.cpp:59`, its only caller commented out),
  `CVEngine::init()` (`cv_engine.cpp:64`, which `host_main.cpp:117` skips), and pitch-detection debug code
  (`sample.cpp:1267,1317,1564,1660,1692`, under `PITCH_DETECT_DEBUG_LEVEL`).
  The ARM cycle counter read (`readCycleCounter()`, `io/debug/print.h:29-31`) is called only from `io/debug/`, which
  isn't built.
- **Timers run at the Deluge's rate on the real clock.** The host clock fills the firmware's timer registers and the
  scheduler's clock from `CLOCK_MONOTONIC`, scaled exactly to the Deluge's 33.33 MHz peripheral clock
  (`host_clock_real.cpp:37-40`). A wait of 50 ms is 50 ms at 300 MHz or 2 GHz.
- **Culling calibrates itself.** The engine measures what renders cost in "samples of time" from the same clock
  (`kSystemTicksPerSampleQ8`, `midi_queue.h:28`). Its constants (`numSamplesLimit` 80, `kCullMargin` 48, the direness
  threshold, `MIN_VOICES` 7) are in samples, not cycles, so they hold at any CPU speed, but not against DeluQ's
  32-sample ring steps (item 6). The Deluge limits are kept by default.
- **Pointers are 32-bit.** deluq is built for armhf: 32-bit pointers, as on the Deluge. The 64-bit warning applies only
  to an aarch64 build, which DeluQ doesn't make.
- **NEON is there and behaves the same.** The A53 runs AArch32 NEON with the same fixed modes as the A9 (flush to zero,
  default NaN). The firmware's fixed-point inline assembly (`smmul`, `smmla`, `ssat`, `qadd`, `vcvt` with a fraction)
  compiles to the same ARMv7 instructions. The reciprocal estimates are the A9's instructions on the board.
- **The RZ/A1 code isn't built.** The `.c` and `.cpp` files of `src/RZA1/**`, `src/deluge/drivers/**`, `memory/**` and
  `io/debug/**` are left out of the build, with their SD timeouts, SPI and UART waits, DMA spins and cache setup. Their
  inline headers still compile where included (`drivers/pic/pic.h`'s timed `PIC::read()`, the allocator's headers). The interrupt-masking assembly is
  replaced by a host header.

It does apply, in other forms:

- **The CPU speed variable is cpufreq, not the A9.** At 2016 MHz the A53 is far faster than the Deluge; at 300 MHz, right
  at its minimum clock, it may be slower (inferred, not run). See summary item 7.
- **One constant was tuned at Deluge speed.** `kMaxVoiceStartsPerRender` = 4 (`audio_engine.cpp:936`) was "measured in
  the emulator at Deluge speed". It is conservative at 2 GHz and may be too permissive at 300 MHz.
- **A9 code on an A53.** deluq is compiled with `-mcpu=cortex-a9`: instructions scheduled for an out-of-order core run on
  an in-order one. Correct, possibly slower.
- **ARM-only kernels stood in for.** The contributor's "NEON may be missing" holds in a different form: NEON is present,
  but two of the firmware's NEON kernels (DX7, NE10) are not built and abort. (For DX7 the allocator stand-ins abort
  first.)

## The table

Status words: compiled into deluq; compiled, not linked; not built; host stand-in (what it does); replaced by host
service. "Inferred, not run" marks a claim read from the code and not tried. All paths are under `deluge/`.

### Audio routine and CPU load

| File:line | Assumption | On DeluQ today | Risk | Proposed fix |
| --- | --- | --- | --- | --- |
| `tests/unit/firmware/host_audio_alsa.cpp:61-79`, `tests/unit/headless/deluq_instance.cpp:221-225` | The DMA never plays a period the engine hasn't rendered without someone noticing | Compiled into deluq. Underruns count only ALSA `-EPIPE`. The engine's own late count (`audio_engine.cpp:970-983`) is kept but not printed | HIGH: glitches go uncounted | Host: print `renderHeadroom` (underruns, near misses, min queued), max direness and culls in the status line and dashboard; add a host engine-late check in `play()` if the two disagree |
| `src/deluge/processing/engines/audio_engine.cpp:1053-1055`, `host_audio_alsa.cpp:94,209` | The DMA pointer moves every sample | Compiled into deluq. The player takes 32 frames at once and moves `txFrame` only after the write returns, so the queue figure is about 32 samples too high nearly all the time, more than the 20-sample safety margin. EVO 4 period bunching unverified | MED-HIGH: late culls near overload | Host: report the copied-through position (`at + 32`) while the player holds a period, optionally plus samples elapsed; confirm with M3 |
| `audio_engine.cpp:1107-1108`, `:193-222` | A render's wall-clock time is its CPU cost | Compiled into deluq. Wall time includes preemption and renders at a low clock | MED: spurious direness, possible culls | Fix the clock first (M2); patch only if M1 shows spurious culls |
| Board cpufreq; `tests/unit/firmware/host_main.cpp:92-106` | The CPU runs at one fixed speed | schedutil, 300-2016 MHz, not pinned; idle sleeps of at most 180 us let the clock drop | MED, inferred, not run: renders may run slow while the shared clock sits low | Performance governor for the engine service, or a uclamp minimum on the firmware's thread; decide by M2 |
| `audio_engine.cpp:936` | 4 voice starts per render, tuned at Deluge speed | Compiled into deluq. Starts are budgeted in wall time, so mostly self-calibrating; the backstop isn't | LOW: feel (a 20-note step takes 2-4 ms), not stability | Leave; revisit after M4 |
| `audio_engine.cpp:657-690` | Render sizes follow a smooth DMA pointer | 32-frame jumps make renders alternate large and small; fixed costs paid twice a period | LOW, inferred, not run | Leave |
| `host_audio_alsa.cpp:144` | (host) ALSA buffer of 128 frames behind the player | Compiled into deluq. Latency, not headroom: ring plus card about 8.3 ms on the EVO 4, measured 2026-12-25 (6-7 here before: USB holds another 128 frames) | LOW | Leave |
| `audio_engine.cpp:131-136,238,243,250,731-734` | Cull margin, render safety margin, direness threshold and decay, `MIN_VOICES` | Compiled into deluq. All in samples or sample time on the real clock | NONE | None |
| `src/deluge/io/midi/midi_queue.h:28`, `host_clock_real.cpp:37-40`, `src/OSLikeStuff/task_scheduler/task_scheduler_c_api.cpp:99-101` | System ticks are 33.33 MHz | Host clock ticks exactly 33.33 MHz from `CLOCK_MONOTONIC` | NONE | None |
| `audio_engine.cpp:1107` | A render never takes 0.5 s (`ticks << 8` in 32 bits) | Same as the Deluge; wraps only on a stall | LOW | Leave |
| `src/deluge/io/debug/log.h:38`, `audio_engine.cpp:109,1036-1041`, `tests/unit/firmware/unbuilt_memory.cpp:16` | Debug timing prints, CPU report, stack check | Compiled out (`ENABLE_TEXT_OUTPUT` unset, `REPORT_CPU_USAGE` commented out); `checkStack` is an empty host stand-in | NONE | None |
| `host_main.cpp:77-85`, `deluq_instance.cpp:430`, `tests/unit/surface/hdmi_shared.h:83` | (host) "Audio load" shows CPU headroom | A mean of wall time in the audio task; see the summary | LOW: easy to misread | Show worst call and engine-late count beside it (with M1) |
| `host_main.cpp:205` | The audio task's intervals (8, 64, 128 samples) | Compiled into deluq: 181 us, 1.45 ms, 2.9 ms; observation lag up to about 230 us after an idle | NONE | None |
| `audio_engine.cpp:534` | Physical voices are culled like any other | Compiled into deluq; same `getNumVoices()` path | LOW, inferred, not run | Check in M4 |

### Drivers, timers and waits

| File:line | Assumption | On DeluQ today | Risk | Proposed fix |
| --- | --- | --- | --- | --- |
| `tests/unit/firmware/unbuilt_memory.cpp:18-23`; `tests/unit/parameters/mocks/memory.cpp:163-166`; `src/deluge/storage/audio/audio_file_manager.cpp:1571`; `src/deluge/model/sample/sample_cluster.cpp:190-191` | The firmware's allocator keeps stealable memory (loaded clusters it can reclaim) | Host stand-ins abort when a cluster is filed as stealable; the mock never reports a stealable region. Measured on PC: any song with a sample aborts on load; with the abort removed, the next step is `FREEZE_WITH_ERROR("invalid")` and a segfault. Inferred for the board | HIGH: engine crash on any sample song | Host: give the allocator stand-in stealable clusters (queue and region), or keep clusters out of the stealable path on the host |
| `tests/unit/firmware/host_card.cpp:95-102`; `src/deluge/storage/audio/audio_file_manager.cpp:66-70,1336-1366,1368-1394` | The SD interrupt reads queued clusters | Host stand-in: does nothing; the read callback is never registered. Queued clusters (sample starts, streaming ahead in `voice_sample.cpp:417,1096` and `sample_low_level_reader.cpp:314,391`, time stretch, prefetch) are never read; clusters asked for at once still load (`sample_cluster.cpp:208-213`, audio clips). Code-verified, not run: the crash above comes first | HIGH: samples silent or cut off | Host: `sd_async` that serves the queue, reads with `pread` on a reader thread and hands completions back under the host lock |
| `src/deluge/gui/ui/load/load_song_ui.cpp:490` | Queued sample starts load within 5 s | Compiled into deluq. They never load, so every song load with samples waits the full 5 s, polling at FIFO 40 until the spin guard steps in (about 100 ms) | MED, inferred, not run | Goes with the streaming fix |
| `src/deluge/hid/display/oled.cpp:1293`; `src/RZA1/system/iodefines/dmac_iodefine.h:408` | The RZ/A1 DMA controller is at 0xE8200000 | Compiled into deluq. Reached by any `FREEZE_WITH_ERROR`, including the allocator one above; segmentation fault, service restart, unsaved song lost | MED-HIGH: crash where the Deluge recovers (segfault measured on PC) | Host: `PopupDisplay::freezeWithError` shows the error and stops cleanly with a log line, without the DMA and SPI waits or the select-knob wait below |
| `src/deluge/hid/display/display.cpp:98-103` | The freeze screen waits for a press of the select knob | Compiled into deluq: `while (true)` polling the PIC's serial port, no timeout and no timer. Not reached today: the segfault above comes first | MED: once the segfault is fixed, the firmware's thread would spin here for good under the spin guard | Fold into the freeze fix: skip this wait on the host |
| `tests/unit/headless/usb_midi_link.cpp:115` | The MIDI/gate output timer is a hardware compare-match interrupt (microseconds) | Compiled into deluq (PR #71). A scheduler task dispatches it every 0.2-0.5 ms (1 ms at most), only while USB MIDI out is on. Longer during long tasks, `yield()` or a card read | MED until measured | Measure (M9); if too loose, dispatch from the MIDI writer's clock |
| `src/deluge/hid/encoder_acceleration.h:68-69`, `tests/unit/firmware/host_encoder_pins.cpp` | Encoder edges arrive at the speed the hand turns | Host stand-in: one pin change per encoder poll (about 1 ms, `src/deluge/deluge.cpp:753`), several decoded events per Push detent. Events arrive 1-4 ms apart, well inside the 35 ms reset, so with the gold knobs' tuning (scale 0.07, cap 2.0, a user setting) the multiplier is at least 1.75 after one event and reaches the cap within the first two or three events of any turn, at any speed | MED for feel, inferred, not run | Space the synthetic edges by the Push's turn rate, or apply the Push's turn after the acceleration |
| `load_song_ui.cpp:490,549`, `src/deluge/gui/views/session_view.cpp:3891`, `src/deluge/gui/ui/audio_recorder.cpp:357`, `src/deluge/processing/stem_export/stem_export.cpp` | `TaskManager::yield()` polls; free on the Deluge | Compiled into deluq. Busy-polls with no idle hook; holds ordinary threads off its core until the spin guard (ADR 0009) | MED, known | Leave until streaming is fixed; optionally an engine patch to sleep in `yield()` |
| `host_card.cpp:31,64` | Card reads yield to audio (`yieldingRoutineForSD`) | Compiled into deluq: synchronous `pread`/`pwrite` on the firmware's thread; the yielding SD code isn't built. Page cache hides it today | LOW now, grows with streaming | Reads on the streaming fix's reader thread |
| `src/deluge/drivers/pic/pic.h:252`, `host_main.cpp:139` | The PIC answers within a timeout of fast-timer counts | Compiled into deluq. The handler returns 0 for every answer it gets, so boot waits the full 32768 counts, about 63 ms at the real rate, at any CPU speed | LOW, inferred, not run | Leave, or stop on the version answer |
| `src/deluge/util/cfunctions.c:191-204` | `delayMS()`/`delayUS()` spin on the slow and fast timers | Compiled, not linked. The counter publisher (ADR 0003) mainly serves these; its live readers are the PIC read above and `seedRandom()` | LOW: the publisher costs about 5 % of a core | Done 2026-12-24 (ADR 0010): read on demand, no publisher; `delayMS()` still not linked on master |
| `cfunctions.c:171-189` | `XTAL_SPEED_MHZ` conversions, `msToSlowTimerCount` (x33) | Compiled; used only by debug code and the freeze waits; 1-2.5 % off the exact 33.33 MHz | NONE | None |
| `tests/unit/firmware/host_clock.cpp:43`, `src/deluge/util/functions.cpp:1661` | Scheduler clock and random seed read the OS timer | Host clock at 33.33 MHz; handles the 128.9 s wrap | NONE | None |

### DSP, NEON and build flags

| File:line | Assumption | On DeluQ today | Risk | Proposed fix |
| --- | --- | --- | --- | --- |
| `src/deluge/dsp/dx/engine.cpp:37,65`; `src/deluge/processing/source.cpp:338-350`; `src/deluge/dsp/dx/fm_op_kernel.cpp:21,44`; `tests/unit/firmware/unbuilt_memory.cpp:9-14`; `unbuilt_dsp.cpp:47-52` | The DX7 engine has the firmware's allocator and the NEON kernel | Host stand-ins: abort. Any DX7 oscillator ends the engine when it is set up (on load or when chosen), at `allocMaxSpeed()`, Mark I included; the Modern engine's `neon_fm_kernel` aborts behind it. Found in the binary; not run | HIGH: engine crash | Host: free-function `allocLowSpeed()`/`allocMaxSpeed()` that allocate; build: assemble `neon_fm_kernel.s` on armhf and fence its stand-in with `!defined(__arm__)` |
| `unbuilt_dsp.cpp:53-63`; `src/deluge/model/sample/sample.cpp:1324`; `src/deluge/storage/wave_table/wave_table.cpp:210,699` | NE10 int32 FFTs exist | Host stand-in: aborts. A wavetable oscillator ends the engine on load; pitch detection too; not reachable from today's card (behind item 1) | MED: crash | Build NE10's int32 FFT on armhf; the C version on x86 |
| `CMakeLists.txt:163,166` vs `tests/CMakeLists.txt:55-61` | `char` is signed; `-ffast-math` | Not set in the hosted build. armhf `char` unsigned: 96 of 440 objects compile differently (measured on PC). Without fast-math, GCC won't vectorize float loops with NEON and float rounding differs | MED: unknown wrong sound or behavior | Add `-fsigned-char` now; `-ffast-math` only after the specs pass with it |
| `tests/spec/CMakeLists.txt:67-75`; `tests/host_architecture.cmake:5-6` | Float rounds as on the Deluge | x86 CI uses SSE float only for the VA and physical specs; the rest of the firmware does x87 float | MED, CI parity only | Global `-msse2 -mfpmath=sse` on x86 |
| `tests/unit/firmware/CMakeLists.txt:35-39` | Supersaw and live pitch shifter NEON | Built on armhf (real code on the board); host stand-ins that abort on x86 | LOW | Keep their tests in the armhf (qemu) CI job |
| `src/deluge/util/fixedpoint.h:46-150`; `src/dsp/core/fixed_point.h:472-552,972-990`; `src/dsp/core/high_word_asm.h` | ARMv7 fixed-point inline assembly | Compiled into deluq, same instructions as the Deluge; the A53 runs them alike in AArch32. x86 fallbacks match, except a NaN to q31 saturates on x86 | NONE on the board | None |
| `src/dsp/core/neon_estimates.h:26-37,159-166` | NEON reciprocal estimates as the A9 makes them | The instruction itself on the board; ARMv8 AArch32 defines the same estimate (from the spec, not tested) | NONE, inferred | None |
| `src/OSLikeStuff/timers_interrupts/timers_interrupts.h:40-52` | `CPSID`/`CPSIE` mask interrupts | Replaced by a host header (`tests/unit/firmware/host/timers_interrupts/`) | NONE | None |
| `src/dsp/fixed/osc/analog/core.h:355-357` | 128-bit aligned `vld1` | Only on a static constant table; physical string lines align themselves | LOW | None |
| `src/deluge/model/note/note.cpp:25-27` | Struct layouts as ARM EABI | Board matches (armhf). x86 `-m32` aligns 64-bit fields to 4, so CI layouts differ; the size check runs on ARM only | NONE board, LOW CI | None |
| `tests/unit/parameters/mocks/memory.cpp:34-37,163-166`; `src/deluge/model/voice/physical_pool.cpp:53` | The Deluge's allocator: fast, fixed regions | Compiled into deluq. Every allocation is a glibc `new`; free and region lookups search all live allocations, inside renders | LOW-MED: cost grows with voices | Hash map or header-tagged blocks; measure with M13 |
| `tests/unit/firmware/CMakeLists.txt:30-32`; `src/dsp/fixed/osc/physical/state.h:34-41,102`; `src/deluge/model/settings/runtime_feature_settings.cpp:216-217`; `src/deluge/deluge.cpp:800` | Physical engine budgeted on the A9 | Compiled into deluq (PR #70). Argon NEON, no ARM-only branches; fixed sizes (2016-sample string, 8 modes) are capacity, not timing. The setting gates only choosing it; a song that has it plays it. Cost per voice on the A53 unknown | MED until measured | Measure (M11); keep it off the Push mapping until then |
| `tests/CMakeLists.txt:58-60` | Code scheduled for the A9 | `-mcpu=cortex-a9 -mfpu=neon`, -O2 in every deploy and CI script | LOW: performance only | Done (ea1nswib): `-O3 -mtune=cortex-a53`, `docs/benchmarks/build-flags.md`; not `-mcpu=cortex-a53` or `neon-vfpv4`, which fuse multiply-adds and break bit parity |

### Not built

| File:line | Assumption | On DeluQ today | Risk | Proposed fix |
| --- | --- | --- | --- | --- |
| `src/RZA1/**` | SD host timeouts, OLED low level (with PR #70's new spin), interrupt controller, OS timer, MTU | Not built | NONE | None |
| `src/deluge/drivers/**` | UART flush, SSI, RSPI waits, USB, SD yields | Not built (inline headers such as `pic.h` still compile where included); most host stand-ins return at once (`unbuilt_drivers.cpp`), some abort (see the next section) | NONE | None |
| `src/deluge/memory/**`, `src/deluge/io/debug/**` | The firmware's allocator; the cycle counter (`MRC p15`, would fault in user mode) | Not built | NONE | None |
| `src/deluge/deluge.cpp`: `deluge_main()`, `setupOLED()` | GPIO, SPI and DMA setup, L2 cache setup | The file is linked (`registerTasks()` comes from it); these two functions, and `yieldingRoutineForSD()`'s `nop` spin (`deluge.cpp:1174-1176`), are compiled, not linked | NONE | None |
| `src/deluge/util/chainload.cpp` | Boot chainloading | Left out on armhf | NONE | None |

## Stand-ins that end the engine

Each host stand-in that calls `unbuiltFirmware()` aborts deluq when the engine reaches it; the engine service then
restarts the engine and unsaved work is lost. The stealable-memory queue functions end it on any song with a sample
(measured on PC). Delay is confirmed, through the free function `allocLowSpeed()`. `allocLowSpeed()` and `allocMaxSpeed()`
together are what delay, stutter, DX7 and time-stretched samples hit, so fixing those two clears all four. A wavetable
oscillator aborts on load, at its FFT setup. Tiers: A, any normal song can hit it; B, a common sound type or action;
C, an unusual action; D, reached only behind another crash or a condition false on the host. Paths are under
`deluge/src/deluge/` unless they start with `tests/`; `mem`, `dsp` and `drv` are `tests/unit/firmware/unbuilt_memory.cpp`,
`unbuilt_dsp.cpp` and `unbuilt_drivers.cpp`.

| Tier | Stand-in | Where (file:line) | Reached from | What triggers it | Proposed fix |
| --- | --- | --- | --- | --- | --- |
| A | `GeneralMemoryAllocator::putStealableInAppropriateQueue` | `mem:21` | `storage/audio/sample_folder_index.cpp:242`; `storage/audio/audio_file_manager.cpp:1499,1571,1598` | Any song or kit with a sample, on load (measured on PC) | Real stealable queues in the host allocator (Dex j3j0pspo) |
| A | `GeneralMemoryAllocator::putStealableInQueue` | `mem:18` | `storage/audio/audio_file.cpp:517`; `storage/wave_table/wave_table.cpp:1217` | A sample's last user lets go (song or preset swap, kit row unload); wavetable band data | Same (j3j0pspo) |
| A | `allocLowSpeed` (free function) | `mem:9` | `dsp/delay/delay_buffer.cpp:48` (from `Delay::setupWorkingState`, `dsp/delay/delay.cpp:42,206`); stutter's `DelayBuffer` (`model/fx/stutterer.h:62`); `dsp/dx/engine.cpp:65` | Any sound or song effect with delay above 0, at first play; stutter; each DX7 patch | Forward to `GeneralMemoryAllocator::get().alloc(size, false, false, thing)`, as the firmware's `memory/memory_allocator_interface.cpp` does |
| B | `allocMaxSpeed` (free function) | `mem:12` | `dsp/dx/engine.cpp:37` (through `getDxEngine()`; `processing/source.cpp:340` `ensureDxPatch()`; `model/voice/voice.cpp:2718`); `dsp/timestretch/time_stretcher.cpp:1230`, from `setupCrossfadeFromCache` (:1405) and `model/voice/voice_sample.cpp:689,739` | A DX7 oscillator, on load; a time-stretched sample voice crossfading from cache (behind j3j0pspo) | Forward to `alloc(size, true, false, thing)`. With `allocLowSpeed`, clears delay, stutter, DX7 and time stretch |
| B | `ne10_fft_alloc_r2c_int32` | `dsp:53` | `dsp/fft/fft_config_manager.cpp:32`, from `storage/wave_table/wave_table.cpp:210,699` and `model/sample/sample.cpp:1324` | Any wavetable oscillator, on load (`audio_file_manager.cpp:613`, `WaveTable::setup`; behind j3j0pspo) | Build NE10's int32 FFT on armhf, or a plain C FFT |
| B | `ne10_fft_r2c_1d_int32_neon` | `dsp:56` | `wave_table.cpp:586`; `sample.cpp:1531` | Wavetable setup; pitch detection | Same |
| B | `ne10_fft_c2r_1d_int32_neon` | `dsp:60` | `wave_table.cpp:719` | Wavetable band generation, on load | Same |
| B | `neon_fm_kernel` | `dsp:49` | `dsp/dx/fm_op_kernel.cpp:44,75` (`HAVE_NEON` defined at :21) | DX7 Modern engine render; behind `allocMaxSpeed` | Assemble `dsp/dx/neon_fm_kernel.s` on armhf; stand-in on x86 only |
| B | `R_SFLASH_EraseSector`, `R_SFLASH_ByteProgram` | `drv:63`, `drv:67` | `storage/flash_storage.cpp:1173-1174` `writeSettings()`, from `gui/ui/sound_editor.cpp:1036` | Leaving the settings menu (known issue in the manual) | Write the 256-byte settings block to a file on the card, or do nothing |
| C | `uartPrintlnFloat` | `drv:51` | `model/sample/sample.cpp:1726` `determinePitch()`; `gui/ui/browser/sample_browser.cpp:2225` | Auto-pitch or multisample import (the FFTs abort first) | Do nothing |
| C | `usb_audio::resolveInput` | `drv:104` | `processing/audio_output.cpp:229` | An audio track with USB input and monitoring | Return silence |
| D | `invalidate_range_all_caches` | `drv:86` | `hid/display/oled.cpp:1338`, in `freezeWithError()` | Only after the freeze segfault | Do nothing, with the host freeze fix |
| D | `usb_audio::trackDestination`, `usb_audio::mixToMonoChannel` | `drv:111`, `drv:114` | `model/song/song.cpp:2764,2778` | Only with routing to track buses, false on the host | Leave |
| D | `usb_audio::mixReverbSend` | `drv:117` | `processing/engines/audio_engine.cpp:1401` | Only with routing to track buses and sending to the host | Leave |
| D | `usb_audio::sendToHost` | `drv:121` | `audio_engine.cpp:1900` | Only when sending to the host, false on DeluQ (`tests/unit/firmware/host_engine_io.cpp:33`) | Leave |

Checked by disassembling a fresh armhf deluq built at 0819482 with -O2 (BuildID 37ad5ee96d1c606619e6a9fa8ee9cfe3ee3e1079):
exactly 16 linked functions branch to `unbuiltFirmware()`, all from the common host library. Not in deluq: the stand-ins
of `unbuilt_audio`, `unbuilt_engine_io`, `unbuilt_scheduler`, `unbuilt_startup`, `unbuilt_card`, `unbuilt_hardware`,
`unbuilt_encoders` and `unbuilt_usb_host` (other profiles only), and `usb_audio::trackBus` (dropped by the linker);
on armhf the real supersaw and live pitch shifter are built. Reverb, mod effects and kits without samples hit none of
these. Two more things end the engine without a stand-in: every `FREEZE_WITH_ERROR` (the segfault, summary item 4), and
the allocator mock's abort on freeing an unknown or interior pointer (`tests/unit/parameters/mocks/memory.cpp:115`).

## Proposed board measurements

None of these has been run. M1 comes first: without it, the others can't tell a glitch from a clean run.

1. **M1. Engine-late counter.** Print `renderHeadroom`, the most direness reached and the cull count in the status line,
   plus a host count of periods the player copied before the engine rendered them. Proves whether the engine misses its
   deadline or culls while ALSA reports 0. Needs a small host change; checkable on PC first. With no code, the engine's
   own three figures can be read today in the Deluge's settings menu on the Push at the end of a run (leaving the menu
   restarts the engine).
2. **M2. Clock speed.** Read `sched_util_clamp_min_rt_default`, schedutil's `rate_limit_us`, and sample
   `scaling_cur_freq` and `time_in_state` on the engine's core. Then 300 s of the same song under schedutil and under the
   performance governor: worst call, fewest samples queued, most direness, culls. Proves whether cpufreq is the source of
   the worst calls. Add a run with the HDMI kiosk off, for the shared L2. Board only.
3. **M3. Ring position.** Log, per audio routine call, the space, the queue, the render size, the predicted margin, the
   time since `txFrame` last moved and how far it moved. Proves how optimistic the queue figure is, and whether the
   EVO 4's USB periods bunch. Board only (EVO 4).
4. **M4. Stress test, contributor style.** Raise raw synth voices until the engine culls or glitches; again with filters
   on; then count simultaneous sample streams. Compare with the Deluge's yardstick: about 100 raw voices, 50-60 with
   filters. Run under both governors. The synth part needs M1 to mean anything; the sample part needs the
   allocator and streaming fixes first. A first pass works on the devvm; only the board's number counts.
5. **M5. Ordinary vs real-time thread.** Repeat ADR 0009's comparison (`HEADLESS_REALTIME=0`) with M1's counters.
   Proves whether the ordinary-thread runs glitched while reporting 0 underruns. Can start today with the settings menu
   reading of M1. Board only.
6. **M6. Sample songs and streaming.** Done on PC for the first step: any song with a sample aborts on load (summary
   item 1). After the allocator fix, repeat with a kit holding a WAV longer than 10 s on the `HEADLESS_CARD` image: time
   from load to ready, whether the loading queue drains, whether the pad renders past its first cluster. Then once on the
   board, to confirm the crash there. PC, then board.
7. **M7. DX7.** Load a song with a DX7 sound, or choose the DX7 oscillator, and read `journalctl -u deluq-engine`:
   expect "Unbuilt firmware function called: ... allocMaxSpeed" at setup, before any note. After the allocator fix,
   play a note on a Modern-engine patch and expect the same for `neon_fm_kernel`. PC under armhf qemu, then the board.
8. **M8. Firmware error.** Trigger `FREEZE_WITH_ERROR` from a test hook and confirm the segmentation fault. PC.
9. **M9. MIDI clock jitter.** Midihub to `aseqdump`, MIDI clock at 120 BPM for 60 s, idle and during a song load: spread
   and largest interval. Proves whether scheduler dispatch is tight enough. Board only.
10. **M10. Gold knob feel.** Log the acceleration multiplier for one slow Push turn. Proves the doubling. Board, or PC
    with a test peer.
11. **M11. Physical engine cost.** `physical_bench_spec` built for armhf, run on the board at 2016 and 300 MHz. Voices
    that fit are about 726 us / (32 x ns per sample). Board only.
12. **M12. Char signedness.** Build with `-fsigned-char`, run the five suites, and compare a `HOST_AUDIO_TAP` render of
    the same song with today's. Proves whether the 96 differing objects change the sound. PC.
13. **M13. Allocator.** 16 rapid notes on physical and sampled sounds; worst call with a hash-map allocator against
    today's. PC first.
14. **M14. Symbols on master.** `llvm-nm` on an armhf deluq at master for `delayMS`, `delayUS`, `deluge_main` before
    trimming the counter publisher. PC.

## Follow-up work

Suggested tickets:

| Title | Priority | What |
| --- | --- | --- |
| Sample songs without a crash: stealable memory in the host allocator | urgent | Already filed as Dex j3j0pspo, with a fix lane running on branch `j3j0pspo-host-memory`. Gives the allocator stand-in stealable clusters, so a song with a sample loads; then M6 |
| Delay, stutter, DX7 and time stretch without a crash | urgent | Free-function `allocLowSpeed()` and `allocMaxSpeed()` that allocate through the host allocator |
| Engine-late count on the status line and dashboard | urgent | Print `renderHeadroom`, most direness, culls, and a host engine-late count (M1) |
| Sample streaming on the host | urgent | After the allocator fix: `sd_async` that serves the loading queue from a reader thread; removes the 5 s load wait |
| DX7 NEON kernel on armhf | urgent | After the allocator stand-ins: assemble `neon_fm_kernel.s` on armhf; keep the stand-in for x86 only |
| `-fsigned-char` in the hosted build | done (3lvylvm2) | One line in `tests/CMakeLists.txt`; then M12 |
| Firmware errors without RZ/A1 registers | urgent | `freezeWithError` on the host shows the error and stops cleanly, skipping the DMA waits and the select-knob wait |
| Settings menu without flash | this_week | Settings written to a file on the card (or not at all) instead of the `R_SFLASH` stand-ins |
| Clock speed for the engine service | this_week | Performance governor or a uclamp minimum, decided by M2 |
| Contributor-style stress test | this_week | Script M4; run after the engine-late count and the allocator and streaming fixes |
| NE10 FFTs on armhf | this_week | Build NE10's int32 FFT; unblocks wavetable oscillators and pitch detection |
| Honest ring position | done (3cvz1lmx) | A period is copied when the card has room for it; bunched periods are shown to the engine half a period apart (item 6) |
| Allocator stand-in lookups | someday | Hash map or tagged blocks in `mocks/memory.cpp` |
| SSE float on x86 CI | someday | Global `-msse2 -mfpmath=sse` so CI rounds as the Deluge |
| Gold knob edge pacing | someday | Space synthetic encoder edges by the Push's turn rate, if M10 confirms |
| `-ffast-math` check | done (3lvylvm2) | On for the engine's sources on ARM; at most 1 step of 16 bits (item 8) |
| Counter publisher trim | done 2026-12-24 | Removed: the counters are read on demand (ADR 0010) |
