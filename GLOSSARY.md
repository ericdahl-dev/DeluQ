# Glossary

Terms for the Deluge port's host layer (`deluge/tests/unit/{firmware,instruments,parameters,render_spike,headless}`).
The firmware under `deluge/src` is upstream code and keeps its own names.

**Host layer**
Everything the port gives the firmware in place of the Deluge's hardware and start-up, so the firmware's own sources
run on a Linux host unchanged. Lives in `deluge/tests/unit/firmware` and is linked into each test executable built on
the firmware (InstrumentTests, ParameterTests, RenderSpike, HeadlessTests; SurfaceTests links none of it).
_Avoid_: harness (that's the whole repo), shim, mocks.

**Stand-in**
A function or variable the host layer defines in place of firmware that isn't built, with the firmware's own
signature, type and value. The file names lean one way, not strictly: an `unbuilt_*.cpp` file is mostly stand-ins that
fail the test that reaches them (`unbuilt.h`), but also holds answers that need no host, such as the drivers' no-ops
and nothing-connected answers (`unbuilt_drivers.cpp`); a `host_*.cpp` file does the job on the host (the codec through
ALSA, the card as a disk image, the timers and interrupts on the host clock) or answers as the hardware does with
nothing connected. `test_display.cpp` is neither: it is the tests' own display, which the instrument and engine
profiles point the firmware at.
_Avoid_: stub, fake, mock (the parameter tests' allocator is the only mock).

**Host profile**
The set of stand-ins and extra firmware one kind of test executable runs on, chosen at link time: each executable
built on the firmware links exactly one. Three exist, each a CMake target (`deluge_host_profile()` in
`unit/firmware/CMakeLists.txt`): instrument, `HostInstrumentProfile` (InstrumentTests, ParameterTests: no audio
engine, no scheduler, the tests' display), engine, `HostEngineProfile` (RenderSpike: the firmware's audio engine
through ALSA) and headless, `HostHeadlessProfile` (HeadlessTests: the firmware's start-up, scheduler and audio
engine). A build flag turns executables on; it never changes a profile.
_Avoid_: build mode, configuration, "the main-loop build" (a build folder holds every profile).

**Common host library**
The part of the host layer every profile shares (`HostCommon`): the drivers', DSP and allocator stand-ins, the host
services and the version. A stand-in goes here only if every profile answers the same.
_Avoid_: FirmwareHost (the old single library, one profile per build folder).

**Extra firmware library**
Firmware sources built apart from `HostedFirmware` (what every profile runs), for the profiles that run them:
`FirmwareAudioEngine` (the audio engine: engine and headless profiles) and `FirmwareMainLoop` (start-up, the task
scheduler and the encoders' file: headless profile). Built from `src/deluge` unchanged, like `HostedFirmware`; not
part of the host layer.
_Avoid_: host library (that's `HostCommon`, the host layer's own).

**Encoders' pins**
The host layer's stand-in for the Deluge's six rotary encoders as the firmware reads them: two quadrature pins each,
A and B, on port 1 (`readInput()`), which `hid/encoders.cpp` polls and decodes. A turn asked for in detents (from any
thread, e.g. a Push 2 encoder's from the surface core) walks the pins round the quadrature cycle, one pin change each
time the firmware has read both pins, four a detent (`host_encoder_pins.{h,cpp}`, common host library).
_Avoid_: encoder shim, fake encoder, the encoders' interrupts (the host never sets them up).

**Host clock**
The one clock every counter the firmware can see comes from on the host: the MTU2 timers' registers, the OS timer and
the scheduler's clock (`host_time::now()`, in ticks of the Deluge's 33.33 MHz peripheral clock since the program
started). Each executable links one of its two adapters: the **real host clock** (`host_clock_real.cpp`, the host's
monotonic clock: engine and headless profiles) or the **stepped host clock** (`host_clock_stepped.cpp`, which moves
only when a test steps it: instrument profile, where time otherwise stands still).
_Avoid_: system clock, wall clock, fake clock, mock clock.

**Interrupt dispatch**
What stands in for the Deluge's interrupt controller (`host_time::dispatchInterrupts()`): it counts each interrupt
timer the firmware has started on to the host clock and calls the handler registered for each one that is due and
enabled, on the calling thread, never nested. It never preempts: a handler runs only where the host dispatches
(ADR 0002).
_Avoid_: ISR emulation, interrupt simulation, timer thread for dispatch itself (a host timer, e.g. the MIDI/gate host
timer of ticket pv7czb8k, may run on a thread of its own and choose when the firmware's thread dispatches).
