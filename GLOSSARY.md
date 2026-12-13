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
The part of the host layer every profile shares (`HostCommon`): the drivers', DSP and allocator stand-ins, the serial
ports module (the PIC link and MIDI), the host services and the version. A stand-in goes here only if every profile
answers the same.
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
only when a test steps it: instrument profile, where time otherwise stands still). The real host clock's **counter
publisher** is its thread that writes the running clocks' counters every 100 us, at SCHED_FIFO 1, catching up after a
hold-off in steps `delayMS()` can't skip (ADR 0002, 0003).
_Avoid_: system clock, wall clock, fake clock, mock clock; timer thread (for the counter publisher).

**Interrupt dispatch**
What stands in for the Deluge's interrupt controller (`host_time::dispatchInterrupts()`): it counts each interrupt
timer the firmware has started on to the host clock and calls the handler registered for each one that is due and
enabled, on the calling thread, never nested. It never preempts: a handler runs only where the host dispatches
(ADR 0002).
_Avoid_: ISR emulation, interrupt simulation, timer thread for dispatch itself (a host timer, e.g. the MIDI/gate host
timer of ticket pv7czb8k, may run on a thread of its own and choose when the firmware's thread dispatches).

**PIC link**
The serial link between the Deluge's CPU and its PIC chip, which scans the pads and buttons, drives their LEDs and
selects the OLED on its shared bus: the firmware's `UART_ITEM_PIC` serial port item, and on the host the serial ports
module's (`unit/firmware/serial_ports.h`), which also plays the PIC chip's own answers (its version at start-up).
_Avoid_: PIC UART (that's the device's hardware), the shim.

**Serial port item**
One of the firmware's serial ports, by its `UART_ITEM_*` number: the PIC's (`UART_ITEM_PIC`, which
`UART_ITEM_PIC_PADS` and `UART_ITEM_PIC_INDICATORS` name too) and MIDI's (`UART_ITEM_MIDI`). On the host each has a TX
tap and an RX queue in the serial ports module, and at most one Plug.
_Avoid_: UART, channel (the device's SCIF channel is another number).

**Plug**
The far end of one serial port item, while it lives (`serial_ports::Plug`): `exchange()` queues bytes for the firmware
to read and drains what it sent; the PIC's also takes OLED frames. Whoever constructs it is what's connected.
_Avoid_: connection, port (the serial port item is the port).

**TX tap**
Where a Plug drains what the firmware sends a serial port item: the firmware's own TX buffer, from where the far end
last drained to where the firmware last flushed. The firmware's TX space is what the tap hasn't drained.
_Avoid_: TX capture, sniffer.

**Nothing-connected adapter**
A serial port item with no Plug: what the firmware writes is gone at once, nothing arrives but the PIC chip's own
answers, and OLED frames go nowhere. Every profile starts so; it needs no code.
_Avoid_: null adapter, stub.

**Test peer**
A Plug a test holds, speaking the firmware's own encoding (`unit/headless/serial_test_peer.h`: pad and button presses
as the PIC sends them).
_Avoid_: mock PIC, fake PIC.

**Surface link**
The surface adapter (`surface::Link`, `unit/surface/surface_link.h`): the Push 2 at the far end of the PIC link. It
holds the PIC's Plug and a surface core, and moves Push 2 MIDI, sysex and display frames to and from the firmware.
_Avoid_: surface shim, bridge.

**Display writer**
What sends display frames to the Push 2 (`surface::DisplayWriter`, `unit/surface/push2_display.h`): each frame whole,
as the documented 16-byte header then 20 bulk transfers of 16 KB, a failed transfer ending that frame, and the last
frame sent again after a second with nothing new, since the Push 2 turns its display black after 2 seconds without
one. Its sink on the device is the display's bulk endpoint through libusb (`push2_usb.h`).
_Avoid_: display driver, renderer.

**Display seam**
Where the surface link's display frames go (`surface::DisplayOut`, `unit/surface/display_out.h`): each frame, as
`displayFrame()` makes it, and a tick every few milliseconds. Two adapters: the display writer (the Push 2) and the
mirror publisher (HDMI). `DisplayFanOut` passes each frame to both.
_Avoid_: frame bus, display pipeline.

**Mirror publisher**
The display seam's HDMI adapter (`surface::hdmi::MirrorPublisher`, `unit/surface/hdmi_shared.h`): writes each frame's
pixels, and four times a second the sound card's levels and a heartbeat, into the HDMI mirror's shared memory
(`/dev/shm/deluq-hdmi-mirror`) under a sequence lock. It never waits for the kiosk (ADR 0007).
_Avoid_: HDMI writer, HDMI driver.

**HDMI kiosk**
The fullscreen X11 window on the UNO Q's HDMI output that shows what the mirror publisher publishes, scaled up, with a
status line (`HdmiKiosk`, `unit/surface/hdmi_kiosk.cpp`). A process of its own, started by the desktop session at boot;
it never opens the Push 2, the sound card or the board lock (ADR 0007).
_Avoid_: HDMI display, dashboard (that's stage 2), screen.

**Level meter**
The sound card's underruns and recent peak as another thread reads them while the codec's player plays
(`host_audio::LevelMeter`, `unit/firmware/host_audio_levels.h`): the player adds to it once a period with relaxed
atomics; a reader takes the peak, which then starts again from silence.
_Avoid_: VU meter, stats (that's `host_audio::Stats`, read after the run).

**Surface runner**
The surface link on a thread of its own while the firmware runs (`surface::Runner`, `unit/surface/surface_runner.h`):
an ordinary thread (SCHED_OTHER, nice 10), below the audio thread, that opens the Push 2 and the HDMI mirror's shared
memory (each when asked), plugs the link into the PIC link if either opened, and pumps it, ticking the display seam. A
missing Push 2 is one log line.
_Avoid_: surface thread (that's the thread, not the module), daemon.

**Half-grid paging**
How the Push 2's 8x8 pads show the Deluge's main grid: one half at a time, 8 of its 16 columns, with a button that
pages to the other half (ADR 0004). The Deluge's 2 sidebar columns are not part of it: audition goes to the Push's
scene-launch buttons and mute to the upper button row.
_Avoid_: scrolling, zoom (the Deluge's own moves through time, not between halves).

**Deluge limits**
The real Deluge's voice and CPU limits. The port keeps them by default, so songs behave as on a Deluge. A host
setting can lift them; it is off by default (ADR 0004).
_Avoid_: voice cap, CPU budget.
