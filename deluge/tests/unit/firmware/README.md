# The firmware, built for the tests

`InstrumentTests` (`../instruments`) and `ParameterTests` (`../parameters`) are built on everything the firmware runs
above its hardware, compiled from `src/deluge` as it is, with stand-ins for what's below it. A test then reaches
the firmware's own instruments, clips, song, playback, action logger and UI, not copies or placeholders of them.

## Where it builds

Only where the tests build 32-bit: on Linux, as in CI (`tests/CMakeLists.txt` adds `-m32` there). The firmware's
kit, clip, note row and drum sources cast pointers to 32-bit integers, so they don't compile for a 64-bit host
such as macOS. CTest runs both binaries with the other tests.

## Host profiles

Each test executable links one host profile (`CMakeLists.txt`): what the firmware runs on in that executable. All of
them build in one build folder; `DELUGE_HOST_AUDIO_ENGINE` and `DELUGE_HOST_MAIN_LOOP` only turn executables on.

| Profile | Executables | Firmware it adds | What stands in |
| --- | --- | --- | --- |
| instrument | `InstrumentTests`, `ParameterTests` | nothing | audio engine, codec, USB audio, scheduler, the host clock stepped (`host_clock_stepped.cpp`: it stands still unless a test steps it), start-up, card, encoders; the tests' display; the allocator is the parameter tests' mock |
| engine | `RenderSpike` (`DELUGE_HOST_AUDIO_ENGINE`) | `audio_engine.cpp` | the codec is the Codec ring (`codec_ring.cpp`), played to an ALSA card (`host_audio_alsa.cpp`), the host clock is real (`host_clock_real.cpp`), the scheduler's clock reads it (`host_system_clock.cpp`), the MIDI and gate output timer arms silently and never fires (nothing dispatches interrupts on the real clock), nothing connected over USB or serial, and the allocator is the firmware's own, in the Deluge's memory mapped at its addresses (`host_memory.cpp`); otherwise as instrument |
| headless | `HeadlessTests` (`DELUGE_HOST_MAIN_LOOP`) | `audio_engine.cpp`, `deluge.cpp`, the task scheduler, `hid/encoders.cpp` | the hardware with nothing connected (`host_hardware.cpp`), the card a disk image (`host_card.cpp`), whose sample clusters the card reader reads on a thread of its own and hands back on the firmware's, as the SD interrupt does (`card_reader.h`), the host clock real, the timers set up as main.c does, the scheduler's clock on it (`host_clock.cpp`), the firmware's own allocator as in the engine profile (`host_memory.cpp`); the display is the firmware's own OLED, which also keeps its popups' text (`popup_display.cpp`). Its thread is real-time while the main loop runs, with a guard against spinning (`host_realtime.h`, `docs/adr/0009-firmware-thread-real-time-with-a-spin-guard.md`) |
| bounce | `deluq-bounce`, `BounceTests` (`DELUGE_HOST_MAIN_LOOP`, `../bounce`) | as headless | as headless, but the codec is the offline codec (`host_audio_offline.cpp`, in place of the Codec ring, its cards and `host_clock.cpp`'s OS timer): no sound card; the engine's frames are taken as fast as it renders them, and the scheduler's clock follows them while they are taken (GLOSSARY "Offline codec") |

`RenderSpike` always runs on the engine profile: the clock runs, the firmware's real audio engine is linked, and USB
and the serial ports answer as with nothing connected. That is a deliberate change from the old build without
flags, where it rendered on what is now the instrument profile (no audio engine, the clock standing still, its own
`spike_host.cpp`). Its offline render is unchanged: one voice, its WAV is byte-identical to the old build's (MD5
`d182a9d3cc2b13e34a7ee1d012c4d9ee` for both), with the same peak (1501).

What every profile shares is the common host library (`HostCommon`): the host's time (`host_time.cpp`: the timers'
registers and the interrupt controller, on the host clock, below), the serial ports module (`serial_ports.cpp`, below),
the drivers' stand-ins (`unbuilt_drivers.cpp`), the DSP and allocator ones, `host_services.cpp`, the encoders' pins
(`host_encoder_pins.cpp`), the version and the parameter tests' allocator. The encoders' pins are what `readInput()`
answers for the six encoders' quadrature pins: at rest, both low, unless a turn is asked for
(`host_encoder_pins::turn()`, e.g. with a Push 2 encoder's turns from the front panel, `front_panel.h`), which they make one pin change
each time the firmware has read both of that encoder's pins, four a detent. Only the headless profile builds
`hid/encoders.cpp`, which polls them; the others never read them. The firmware's sources are compiled once:
`HostedFirmware` (an archive of what every profile runs), and `FirmwareAudioEngine` and `FirmwareMainLoop` (objects,
for the profiles that run them). A stand-in that differs by profile is a file of that profile's, never an `#if`.

## Adding a file

Each source is listed once, in the place for its kind:

| The new file | Where it goes |
| --- | --- |
| A test, `*_tests.cpp`, in `../headless`, `../surface`, `../share_sync`, `../bench`, `../bounce` or `../../threads` | nowhere: that folder's suite builds every `*_tests.cpp` in it, found at the next build |
| A source of the surface adapter or the HDMI screen | `../surface/surface_library.cmake`. The engine, the kiosk, the page shots, `SurfaceTests` and `ThreadTests` link that library, and get the files they reach |
| Host code every profile runs | `HostCommon`, in `CMakeLists.txt` here |
| Host code for the start-up and scheduler (headless, bench and bounce) | `headless_host_SOURCES` there. If the bounce needs its own in place of it, take it out of `bounce_host_SOURCES` too |
| Host code for the sound card (engine and headless) | `sound_card_SOURCES` there |
| A stand-in for the profiles with no start-up (instrument and engine) | `no_start_up_SOURCES` there |

Some lists are still written out, since each line is a choice. `ThreadTests` names the host modules, and the other suites'
tests, that it runs under ThreadSanitizer. `InstrumentTests` and `ParameterTests` list their tests as upstream does, so an
upstream sync merges them. A test in this folder goes to the suite whose profile it needs, by name. A test whose file isn't
named `*_tests.cpp` isn't built.

CppUTest runs a suite's files last listed first. `HeadlessTests`' tests share one running firmware, and some pass only
in the order they have now, so `../headless/CMakeLists.txt` keeps that order. A new test there needs no line: it runs
after them.

## What's built, and what stands in for the rest

<<<<<<< harness
The bullets below describe the instrument profile, which the other two build on; the table above says what the engine
and headless profiles add or answer otherwise.

- **The firmware's** (instrument profile). `CMakeLists.txt` builds every source under `src/deluge` but start-up
  (`deluge.cpp`), the firmware's own allocator, the drivers, the encoders' interrupts, the debug port and the audio
  engine, which the codec drives; and builds FatFs, the firmware's `printf` and the virtual analog oscillators
  (`src/dsp`), NE10's int32 FFTs (`src/NE10`: wavetables, sample pitch detection) and the DX7 operators' kernel. On an
  ARM host those last two are the Deluge's own NEON; elsewhere they are the C that NE10 and the DX7 engine have beside
  it, under the NEON's names (`host_dsp_c.cpp`). That's the song, clips, instruments, sounds, parameters, playback,
  MIDI input, the MIDI engine, the UI and what it draws into. The UI's objects (the views, the sound editor, the
  browsers) are the firmware's, made by their own constructors, so what the firmware reads of them is what it reads on
  the device. The linker takes from all of it what the tests reach.
- **Stand-ins, written out.** What those sources refer to and isn't built is in the `unbuilt_*.cpp` files, one for each
  part of the firmware left out: start-up, the scheduler, the allocator's fast paths, the audio engine, the drivers,
  the SD card below its file system, and, on a host that isn't ARM, the live pitch shifter's and the supersaw's NEON.
  Each function has the firmware's signature, declared by the firmware's own header, so a change to one stops the
  build; each variable its type and the value the firmware gives it.
- **What a stand-in does** (instrument profile). A question about the hardware is answered as the hardware answers
  with nothing connected: no card is in, there's no USB controller, and with no codec no audio runs, so the audio
  routine has nothing to render, no gate is scheduled and no voice starts: a note waits for a render to start it in.
  What's sent to hardware with nothing on the other end goes nowhere: with nothing plugged into the serial ports, what
  the firmware writes to one is gone at once, and the CV outputs' DAC and the output pins take what they're given. The host clock stands still unless a test steps it, so
  the scheduler's clock reads 0, and no timer is set up, so the timers' registers read 0. Anything else fails the test
  which calls it, naming the function (`unbuilt.h`).
- **Time.** One host module owns the Deluge's timers and interrupts (`host_time.h`): every counter the firmware can see
  (the MTU2 timers' registers, the OS timer, the scheduler's clock) comes from one host clock, real or stepped by
  linking (the profiles above), and interrupt dispatch calls the handler of each interrupt timer that's due, on the
  thread which dispatches (`docs/adr/0002-interrupt-dispatch-on-the-firmware-thread.md`). `host_time_tests.cpp`, built
  into `InstrumentTests`, tests it on the stepped clock. A running clock's counter is worked out as the firmware reads
  it (`TCNT` is a call here: `docs/adr/0010-running-counters-are-read-on-demand.md`), and `delayMS()` is the host's own.
- **The serial ports** (`serial_ports.h`, every profile). One module owns the PIC link and the MIDI port: the
  firmware's TX buffers and positions, space reporting, flush, an RX queue, the TX tap and the OLED's frames; the
  firmware's C functions for them are one-line forwards into it. It plays the PIC chip's own answers (its version at
  start-up), whatever is connected. What's at the far end of a serial port item is whoever holds its `Plug`: nothing
  (the nothing-connected adapter), a test peer (`../headless/serial_test_peer.h`) or the surface adapter
  (`../surface/surface_link.h`). OLED frames are copied as the firmware queues them, so its select over the PIC link
  never starts (`docs/adr/0001-oled-frames-copied-at-enqueue.md`). Headless start-up (`host_main::boot()`) does
  deluge_main()'s PIC handshake after the timers are set up: the module's answer waits the moment the request is
  flushed, and `boot()` aborts if it doesn't. `PIC::read()`'s own timeout works too, since the fast timer counts on
  the host clock: start-up's 0x8000 counts give up after 63 ms with nothing to read.
=======
- **The firmware's.** `CMakeLists.txt` builds every source under `src/deluge` but start-up (`deluge.cpp`), the
  firmware's own allocator, the drivers, the encoders' interrupts, the debug port and the audio engine, which the
  codec drives; and builds FatFs, the firmware's `printf` and the virtual analog oscillators (`src/dsp`). That's the
  song, clips, instruments, sounds, parameters, playback, MIDI input, the MIDI engine, the UI and what it draws into.
  The UI's objects (the views, the sound editor, the browsers) are the firmware's, made by their own constructors, so
  what the firmware reads of them is what it reads on the device. The linker takes from all of it what the tests
  reach.
- **Stand-ins, written out.** What those sources refer to and isn't built is in the `unbuilt_*.cpp` files, one for
  each part of the firmware left out: start-up, the scheduler, the allocator's fast paths, the audio engine, the
  drivers, the SD card below its file system, and ARM-only signal processing. Each function has the firmware's
  signature, declared by the firmware's own header, so a change to one stops the build; each variable its type and
  the value the firmware gives it.
- **What a stand-in does.** A question about the hardware is answered as the hardware answers with nothing
  connected: no card is in, there's no USB controller, and with no codec no audio runs, so the audio routine has
  nothing to render, no gate is scheduled and no voice starts, a note waiting for a render to start it in. What's
  sent to hardware with nothing on the other end goes nowhere: what the display and the serial ports send, and what
  the CV outputs' DAC and the output pins are given. The timers don't run, so the scheduler's clock and the timers'
  registers read 0. Anything else fails the test which calls it, naming the function (`unbuilt.h`).
- **The card routine.** The writer runs the card routine (`routineForSD()`) every 256 bytes it writes, and on the
  device MIDI input arrives there. A test saving a song can run its own there (`firmware_host::card_routine`, which
  `saveWhile()` in `tests/unit/instruments/song_files.h` sets), to send input partway through the write.
>>>>>>> upstream 65351ac67461cd24e3d1851d2dde9fa07f88354d
- **Start-up.** Each runner first sets what the firmware's start-up sets before anything runs
  (`firmware_host::startAsTheFirmwareDoes()`): each parameter's range and neutral value, which the patcher renders
  from (`functionsInit()`), a device's settings as blank flash leaves them (`FlashStorage::resetSettings()`), and the
  community features' defaults.
  The headless profiles read the settings as start-up does (`FlashStorage::readSettings()`), from the settings' flash
  (`host_flash.h`): a sector in memory behind the flash driver's functions (`host_hardware.cpp`), blank unless a file
  keeps it. `deluq` opens one, `DELUQ_SETTINGS`; a thread of its own saves to it, so no disk holds the firmware's
  thread up. The other profiles save no settings, and the driver's functions are stand-ins there.
- **The display.** `test_display.cpp` (instrument and engine profiles) points the firmware's `display` at the tests'
  own, as start-up points it at the OLED or seven-segment display: it keeps an error, or a popup and its text, for
  the test to read and fails on anything else shown. Like the OLED, it chooses English, so the firmware's strings can
  be read.
- **What a test sets and reads.** `firmware_host.h`: the error the display last showed, the last popup's text, no
  UI shown, a UI open over the root one as while a song is written, playback running on the internal clock,
  ticks past its last event, a USB host's multitrack session (`usbMultitrackSession()`), which no host has started
  unless a test says so, and the tasks the firmware schedules to run once, which a test can collect and run
  (`OnceTasks`).
- **Portability.** The firmware's sources build for the host as they are, but for three lines: `std::max` given
  both an `int32_t` and a `long` (`gui/ui/ui.cpp`), a header of the firmware's C library (`rhythm.h`), and the byte
  swaps, which are ARM instructions on the device and the compiler's builtins elsewhere (`util/functions.h`).
  `model/sync.cpp` is built without `IN_UNIT_TESTS`, which would switch it to the unit tests' mocks.
- **The headless display.** The headless profile's display (`popup_display.h`) is a subclass of the firmware's OLED: it
  draws as the OLED does, and puts the popup that shows, as text, in the popup part of the engine-state snapshot
  (`popup_text.h`), which any thread reads without holding up the firmware's. Some of the firmware calls the OLED's
  static functions, past any subclass, so a task on the scheduler asks the OLED every 15 ms what shows; a popup
  started that way is there with no text, for the reader to show the OLED's picture instead. The console's messages
  and the boxes drawn into a view's own picture aren't popups and aren't there.
- **Host headers.** `host/` has the headers the firmware takes from its hardware layer: interrupt masking which
  does nothing (no interrupt preempts on the host), the chip's memory map without the uncached mirror of its memory,
  which a host doesn't have, the timers with their registers in the host's memory, and NEON intrinsics from SIMDe.
- **The version.** `CMakeLists.txt` fills the firmware's own version templates (`util/firmware_version.h.in`,
  `version/`) with the version in the top-level `CMakeLists.txt`, as a release build does. A song is saved with it,
  and a load converts files from older firmware by it, so a song the tests save loads as one from this firmware.
- **The allocator** (instrument profile) is `../parameters/mocks/memory.cpp`, which can fail a chosen allocation, and
  checks frees and each block it's asked the size of. The engine and headless profiles build the firmware's own
  (`memory/`), on the Deluge's memory mapped where its linker script puts it (`host_memory.cpp`), so samples, delay
  and reverb get memory as on the Deluge, and cached sample clusters are stolen back under pressure.

## Destruction and leaks

Each test destroys the song it made, as the firmware does when it replaces one: the undo history first, then the
song, which destroys its clips, instruments and drums. Each binary's runner then checks two things after every test
(`leak_checks.h`):

- The firmware has no more allocated than when the test began.
- No sound is left in the audio engine's list of them, which each `Sound` joins and leaves.

A baseline an instrument didn't free, or a sound which stayed in the list, fails every test. The binaries leave
without running global destructors, which reach the SD card: the firmware never exits.

A test which reaches firmware that isn't built fails with `Unbuilt firmware function called: <name>`: the test
went somewhere it shouldn't, or reached the hardware. A firmware change which makes the built sources call
something new that isn't built stops the link with an undefined reference: add a stand-in for it, with the
firmware's signature, to the file for its part. One which builds what a stand-in defines stops it with a multiple
definition: delete the stand-in.
