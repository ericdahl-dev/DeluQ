# Glossary

Terms for the Deluge port's host layer (`deluge/tests/unit/{firmware,instruments,parameters,render_spike,headless}`).
The firmware under `deluge/src` is upstream code, plus the engine patch series, and keeps its own names.

**Host layer**
Everything the port gives the firmware in place of the Deluge's hardware and start-up, so the firmware's own sources
run on a Linux host unchanged. Lives in `deluge/tests/unit/firmware` and is linked into each test executable built on
the firmware (InstrumentTests, ParameterTests, RenderSpike, HeadlessTests; SurfaceTests links none of it).
_Avoid_: harness (that's the whole repo), shim, mocks.

**Stand-in**
A function or variable the host layer defines in place of firmware that isn't built, with the firmware's own
signature, type and value. The file names lean one way, not strictly: an `unbuilt_*.cpp` file is mostly stand-ins that
fail the test that reaches them (`unbuilt.h`), but also holds answers that need no host, such as the drivers' no-ops
and nothing-connected answers (`unbuilt_drivers.cpp`); a `host_*.cpp` file does the job on the host (the sound card
through ALSA, the SD card as a disk image, the timers and interrupts on the host clock) or answers as the hardware does with
nothing connected. `test_display.cpp` is neither: it is the tests' own display, which the instrument and engine
profiles point the firmware at.
_Avoid_: stub, fake, mock (the parameter tests' allocator is the only mock).

**Host profile**
The set of stand-ins and extra firmware one kind of test executable runs on, chosen at link time: each executable
built on the firmware links exactly one. Four exist, each a CMake target (`deluge_host_profile()` in
`unit/firmware/CMakeLists.txt`): instrument, `HostInstrumentProfile` (InstrumentTests, ParameterTests: no audio
engine, no scheduler, the tests' display), engine, `HostEngineProfile` (RenderSpike: the firmware's audio engine
through ALSA), headless, `HostHeadlessProfile` (HeadlessTests: the firmware's start-up, scheduler and audio
engine) and bounce, `HostBounceProfile` (deluq-bounce, BounceTests: the headless profile with the offline codec). A
build flag turns executables on; it never changes a profile.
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
thread, e.g. a Push 2 encoder's from the front panel) walks the pins round the quadrature cycle, one pin change each
time the firmware has read both pins, four a detent (`host_encoder_pins.{h,cpp}`, common host library). In the engine
the black encoders' turns are given as detents, one a poll, and their pins rest. A turn from the front panel comes in order
with its presses (`turns_in_order.h`): it begins after those before it have been read, and a button's press or release, or a
pad's release, is read after the turns before it. A pad's press waits for no turn.
_Avoid_: encoder shim, fake encoder, the encoders' interrupts (the host never sets them up).

**Settings' flash**
The sector of the Deluge's flash memory its settings are in, on the host (`host_flash.h`, headless profiles): in memory
behind the flash driver's functions, so the firmware's own `readSettings()` and `writeSettings()` run unchanged, and
kept over a restart in the **settings file** (`DELUQ_SETTINGS`, on the board `~/deluq-kiosk/settings.flash`), which a
thread of its own writes. With no file open it is blank at every start.
_Avoid_: config file, EEPROM, flash card (the card is the SD card's image).

**Factory colors**
The Push 2's own LED palette, entries 1 to 63, as it holds it after a power cycle. DeluQ sets those entries to the
Deluge's colors while it runs and puts the factory colors back at a clean stop. Learned once from a read with none of
DeluQ's colors in it (`push_palette.h`), and kept in `DELUQ_PUSH_PALETTE` (`push_palette_file.h`).
_Avoid_: stock palette, Ableton's colors (Live may load its own).

**Card settings**
The settings the Deluge keeps on its card, not in its flash: the `SETTINGS` folder (community features, MIDI devices,
MIDI Follow, mic velocity, the performance view's defaults, favorites). A deploy carries them from the old card image to
the new one (`scripts/card-settings.py`).
_Avoid_: settings file (that is the settings' flash's), config.

**Host clock**
The one clock every counter the firmware can see comes from on the host: the MTU2 timers' registers, the OS timer and
the scheduler's clock (`host_time::now()`, in ticks of the Deluge's 33.33 MHz peripheral clock since the program
started). Each executable links one of its two adapters: the **real host clock** (`host_clock_real.cpp`, the host's
monotonic clock, or on 32-bit ARM Linux such as the UNO Q the ARM generic timer's counter read in user space:
engine and headless profiles) or the **stepped host clock** (`host_clock_stepped.cpp`, which moves
only when a test steps it: instrument profile, where time otherwise stands still). The running clocks'
counters are worked out from it as the firmware reads them (ADR 0010).
_Avoid_: system clock, wall clock, fake clock, mock clock.

**Simulated time**
A test's clock for the task scheduler and the engine's own timing of its renders (`SimulatedTime`,
`deluge/tests/unit/firmware/simulated_time.h`): it moves only as the scheduler idles, and the test's sound card takes its
periods by it. For what the engine does by the clock, the same on any machine; not for whether it is fast enough.
_Avoid_: fake clock, mock clock.

**Firmware thread**
The thread that calls `host_main::run()`: the firmware's scheduler and every task of it, the audio routine among them.
SCHED_FIFO 40 while the main loop runs, between the sound card's thread (80) and every ordinary thread, where the
host allows it (`host_realtime.h`, ADR 0009).
_Avoid_: main thread (it is, but that says nothing), audio thread (the sound card's).

**Spin guard**
What makes a real-time thread ordinary once it has used 100 ms of CPU without sleeping (RLIMIT_RTTIME and a SIGXCPU
handler, `host_realtime.h`), so firmware code that polls can't hold every ordinary thread off its core. The firmware
thread is real-time again from its next sleep in the main loop (ADR 0009).
_Avoid_: watchdog (it ends nothing), throttling (the kernel's own limits on real-time threads, different ones).

**Interrupt dispatch**
What stands in for the Deluge's interrupt controller (`host_time::dispatchInterrupts()`): it counts each interrupt
timer the firmware has started on to the host clock and calls the handler registered for each one that is due and
enabled, on the calling thread, never nested. It never preempts: a handler runs only where the host dispatches
(ADR 0002).
_Avoid_: ISR emulation, interrupt simulation, timer thread for dispatch itself (a host timer, e.g. the MIDI/gate host
timer of ticket pv7czb8k, may run on a thread of its own and choose when the firmware's thread dispatches).
With USB MIDI out on, a task of the firmware's scheduler dispatches about every half millisecond
(`usb_midi_link.cpp`), so the MIDI/gate output timer sends the engine's queued MIDI.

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

**Pads in hand**
The pads that wait on the PIC link taken several at a time, every millisecond (`unit/firmware/pic_pads.h`), through the
firmware's own reader and in order, where its buttons-and-pads task alone takes a byte every 5 ms. Buttons stay that task's.
_Avoid_: pad queue (the link's is the only one).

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
The firmware's end of the surface adapter (`surface::Link`, `unit/surface/surface_link.h`): the Push 2 played as the
Deluge's front panel. It holds a front panel over the PIC's Plug and the encoders' pins, on which the Push session plays,
and says what the firmware has shown since the last look. It knows nothing of the Push 2's MIDI, and draws nothing.
_Avoid_: surface shim, bridge.

**Push session**
Everything true between plugging a Push 2 in and unplugging it (`surface::PushSession`, `unit/surface/push_session.h`):
its start (User mode, the identity, every light, the palette), what its controls do (the surface core), Setup's light, its
pictures and the goodbye. Pure: bytes, what the firmware shows and the time in; messages out. Each port opened has a number of its own,
and a new number means nothing is known of the Push 2: what the last one held is released, and it gets the whole start.
_Avoid_: connection (one port's part of it), Push driver.

**Front panel**
The module that plays the Deluge's front panel in the Deluge's own terms (`front_panel::FrontPanel`,
`unit/firmware/front_panel.h`): press and release a button or a pad, turn an encoder, and read the mirror. The seam
between the surface core (Push 2 terms) and the firmware. Two adapters: `PicFrontPanel`, the one place the PIC's
encoding lives, which queues presses, turns and the command path's commands in one
ordered queue and plays them through a `PicPort` (the real one, `PlugPort` in `front_panel_plug.h`, is the PIC's Plug,
the encoders' pins and the command path's queue); and the panel peer
(`unit/surface/panel_peer.h`), which records the verbs for the surface core's tests.
_Avoid_: PIC emulator, front panel shim.

**Push screen**
What keeps the Push 2's display showing the latest picture (`surface::PushScreen`, `unit/surface/push_screen.h`): a
picture in, and on a thread of its own it draws the frame, sends it and sends it again when it's due, so the surface runner's
pump never waits on USB. A picture shown while the display is busy waits in one slot, replaced by a newer one
(and counted). Its sink on the device is the display's bulk endpoint through libusb (`surface::DisplaySink`,
`push2_usb.h`).
_Avoid_: display thread, render thread, display driver.

**Display writer**
The Push screen's work without its thread or clock (`surface::DisplayWriter`, `unit/surface/push2_display.h`): each
frame whole, as the documented 16-byte header then 20 bulk transfers of 16 KB, a failed transfer ending that frame, and
the last frame sent again after a second with nothing new, since the Push 2 turns its display black after 2 seconds
without one. It's told the time, and says when it next has something to send. Only the Push screen uses it.
_Avoid_: display driver, renderer.

**Display frame**
The Push 2 display's 327,680 bytes for one picture, mask applied (`surface::DisplayFrame`,
`unit/surface/push2_frame.h`): the one place the format is written. The Push screen keeps one and draws each picture on it.

**Push pictures**
The part of the Push session that draws (`surface::PushPictures`, `unit/surface/push_pictures.h`): the OLED or the Mix
page, and over either the WAV take's tag and banner, as one picture of 960x160 pixels. Drawn once for the Push screen and
the mirror publisher, and given out only when it has changed or a display is new.
_Avoid_: frame bus, display pipeline.

**Mirror publisher**
The HDMI mirror's engine side (`surface::hdmi::MirrorPublisher`, `unit/surface/hdmi_shared.h`): writes each of the Push
pictures, four times a second the sound card's levels and a heartbeat, and ten times a second the dashboard's data, into
the HDMI mirror's shared memory (`/dev/shm/deluq-hdmi-mirror-20`: the layout's version is in the name) under a sequence
lock. It never waits for the kiosk (ADR 0007).
_Avoid_: HDMI writer, HDMI driver.

**HDMI kiosk**
The fullscreen X11 window on the UNO Q's HDMI output that shows what the mirror publisher publishes: the mirror, scaled
up, and the dashboard under it, or a status line on a short screen (`HdmiKiosk`, `unit/surface/hdmi_kiosk.cpp`). A
process of its own, started at boot by the kiosk-only session (or, after `hdmi-kiosk.sh desktop`, by the desktop session); it never opens the Push 2, the sound card or the
board lock (ADR 0007, ADR 0008).
_Avoid_: HDMI display, dashboard (that's the part under the mirror), screen.

**Dashboard**
The part of the HDMI kiosk's page under the mirror (`surface::hdmi::Dashboard`, `unit/surface/hdmi_dashboard.h`): the
song, the track last worked on, tempo, position, loads, underruns, output level and a meter per track. Read-only.
_Avoid_: status page, stats screen.

**Engine status**
The engine's state as another thread reads it without touching the song (`engine_status`,
`unit/firmware/engine_status.h`): collected ten times a second by a task on the firmware's scheduler, published through
a latest-value slot. A first, small slice of what the snapshot will hold.
_Avoid_: snapshot (that's the surface API's, below), song info.

**Kiosk-only session**
The X session the UNO Q boots into after `hdmi-kiosk.sh kiosk-only` (lightdm's `deluq-kiosk` session,
`kiosk-only-session.sh`): X with blanking off and the HDMI kiosk alone, started again whenever it ends; no desktop, no
window manager (ADR 0008).
_Avoid_: kiosk mode (ambiguous with ADR 0007's kiosk over the desktop).

**Engine service**
`deluq-engine.service` on the UNO Q: the engine started at boot, as `deluq` (a DeluQ instance) with the Push 2 and the
HDMI mirror, under the board lock, playing until the service is stopped (ADR 0008, amended for drxaap06).
_Avoid_: engine daemon.

**Bounce**
A song rendered to a WAV file by an engine of its own (`deluq-bounce`, `unit/bounce`, run by `scripts/bounce.sh`), in
a process apart from the engine service's, on a snapshot of the card image, faster than real time (Dex liw2iywv).
_Avoid_: export, offline render, stem export (the Deluge's own, which writes to the card).

**Track files**
What a bounce writes in place of the mix with `--tracks` (`track_files.h`): a folder with a WAV for each track that sounds, one for the
reverb and one for HAZE's return, all from one render, equally long. The tracks and HAZE add up to the mix ahead of the
reverb. A kit is a WAV for each of its drums that sounds.
_Avoid_: stems (the firmware's own export, which renders each by itself).

**Loop** (of a clip, in an export)
A WAV of one clip of the song view as it sounds once it has gone round before (`clip_loops.h`, `--clips`). It lasts a whole
number of **rounds**, each the clip's own length, until all in the clip comes round together (`clip_rounds.h`).
_Avoid_: stem, sample, pattern.

**Whole kit** (of an export)
A kit as one WAV or loop beside its drums', there only if it has effects over all its drums, which can't be split: the drums are without them. Used in place of the
drums, never with them; muted in the Live set.
_Avoid_: kit bus, kit mix.

**Return** (of an export)
What the song's reverb and HAZE give back: `REVERB.WAV` and `HAZE.WAV` at full length, and together a loop for each section, as all its clips send to them.
_Avoid_: wet, send.

**Live set** (of an export)
The file for Ableton Live in an export with loops (`live_set.h`): the song view as Live's Session view, a track per track, a kit as a group of its drums, a scene per section, and the loops
as audio clips. `REPORT.TXT` beside it says what became of each track.
_Avoid_: project, template (none is used: `live_set_xml.cpp` writes all of it).

**Offline codec**
The bounce profile's stand-in for the Codec ring and the OS timer (`host_audio_offline.h`): it takes what the
engine renders the moment the engine asks where the DMA is, always leaving it the same room, and while it takes
frames the scheduler's clock moves only with them (and to the next task's time when nothing is due), so the song's
length and the engine's render-cost figures don't depend on the wall's time. It has no card. Its rings are the Codec ring's memory
(`ring_memory.h`); nothing else of the Codec ring is in a bounce.
_Avoid_: fake DMA, null sound card.

**DeluQ instance**
The engine put together and run (`deluq::Instance`, `unit/headless/deluq_instance.h`): the firmware booted, the card's
song loaded, the sound card kept open (the sound card keeper), the surface runner started, then `run()` until its time
is up or a clean stop is asked for, then `stop()`, which gives a report. `deluq` (`deluq_main.cpp`), the engine
service's program, runs one until SIGTERM; HeadlessPlayback tests one on the board.
_Avoid_: headless session, engine session.

**Sound card keeper**
What keeps the sound card open for a DeluQ instance (`SoundCardKeeper`, `unit/headless/sound_card_keeper.h`): it tries
the card at the start and every 5 s while it isn't there or after it went away, from the firmware's thread between two
slices of the main loop, while the firmware runs on without sound.

**Replug**
When the surface runner looks for the Push 2's display or MIDI port, and when it lets one go (`surface::Replug`,
`unit/surface/replug.h`): at once, then every second while it isn't there; a device that is gone is closed and looked
for again. On the surface runner's thread.

**Codec ring**
The SSI's DMA rings as the firmware has them, the buffer the engine renders into and everything counted on it
(`unit/firmware/codec_ring.h`): the DMA position the engine sees (bunched periods), late periods, underruns and the
peak, the fade to silence of a firmware freeze, and what was played handed on to the master recorder. Its **player**, a
thread at SCHED_FIFO 80, offers the ring to the card, 32 frames (a **period**) at a time. The offline codec renders into
the same memory (the **rings' memory**, `unit/firmware/ring_memory.h`: the two rings, their sizes and alignment), and
moves the DMA through it its own way, with no player and no card.
_Avoid_: TX buffer (the ring's one half), audio buffer, ALSA player (the player is the ring's, whatever the card).

**Track ring**
Each track's frames beside the Codec ring's, at the same places (`host_audio::TrackRing`, `unit/firmware/track_ring.h`),
so a track and the mix leave in one write and can't slip apart. A period that isn't whole when the player comes is played
silent, and counted.

**Track pair**
The two outputs a track plays on besides the mix, on a sound card with more than four (`unit/firmware/track_pairs.h`):
the first for outputs 3 and 4. A track keeps its pair until another song is loaded.
_Avoid_: bus (upstream's multitrack USB buses, which a track is routed to and leaves the mix for).

**Card**
What takes periods from the Codec ring, at its own pace (`host_audio::Card`, one function: `take()`): the EVO 4 or
another USB interface through ALSA (`unit/firmware/host_audio_alsa.cpp`, which asks it for its outputs, sample format, rate and shortest period), the **null card**, which only keeps time (`unit/firmware/null_card.h`; the
voice benchmark's, and deluq's with no sound card), or a test's, which follows a script or takes a period when told to
(`unit/firmware/card_by_hand.h`). "Sound card" where the SD card's image, "the card" of the firmware's files, could
be meant.
_Avoid_: output, sink (that's what is handed the periods played, `master_record::PeriodSink`), device, backend.

**Card pace**
Whether the sound card takes its frames as fast as it should (`host_audio::CardPace`, `unit/firmware/card_pace.h`): at another of an
interface's rates, or off its own by more than any clock is. Measured from the periods played; neither shows as an underrun.
_Avoid_: card clock (that's when a frame is heard, fitted closely, for Link), drift (tens of ppm, and normal).

**Rate converter**
What makes the ring's 44.1 kHz 48 for a sound card that has nothing else (`host_audio::RateConverter`, `unit/firmware/rate_converter.h`), on the
player's thread, the mix and the track pairs. A card that can do 44.1 never meets it, nor does what is recorded.
_Avoid_: resampler (the engine's samples have theirs).

**Paced card**
A sound card whose shortest period is longer than the ring's 32 frames (`unit/firmware/paced_takes.h`): the ring's periods are taken for it one after
another all the same, not several at once, and its longer buffer pays for that.
_Avoid_: slow card.

**Level meter**
The sound card's underruns and recent peak as another thread reads them while the Codec ring's player plays
(`host_audio::LevelMeter`, `unit/firmware/host_audio_levels.h`): the player adds to it once a period with relaxed
atomics; a reader takes the peak, which then starts again from silence.
_Avoid_: VU meter, stats (that's `host_audio::Stats`, the figures since the start, which any thread may read too).

**Latest-value slot**
The last value one thread put, for any thread of the same process to read whole (`latest::Slot`,
`unit/firmware/latest_slot.h`): two copies of atomic words written in turn, so neither side waits for the other. The
engine status, the popup text, the engine-late counters, the load question and the card clock are read through one.
_Avoid_: sequence lock (that's the HDMI mirror's, between processes), mailbox (a value taken once).

**Engine-late counters**
What says the engine itself ran late, beside the sound card's underruns, which count only the player late
(`engine_late::Counts`, `unit/firmware/engine_late.h`; docs/audits/hardware-timing.md, M1): the engine's own late count
and headroom (`AudioEngine::renderHeadroom`), its highest direness, its culls by path (engine patch 0009) and the
player's late periods. The firmware's thread collects them after each audio routine call and publishes them through
a latest-value slot; deluq's status line and stop report and the voice benchmark read them.
_Avoid_: xruns, glitch count (say which count).

**Late period**
A 32-frame period the Codec ring's player offered the card before the engine had rendered all of it, so playing
frames from a lap of the ring (2.9 ms) before: a glitch the card's underrun count can't see. The player marks each
sample it takes; a mark still there a lap later is a late period. The host's own count, not the engine's. It can read
a little high: on armhf a sample the engine wrote just before the player's copy may not be seen yet (the sound is then
as it was before marks).
_Avoid_: underrun (that's the card running dry), engine late (that's the engine's own count).

**First late moment**
The audio routine call that most likely caused the first late period since the engine's start (`late_moment::Watch`,
`unit/firmware/late_moment.h`): the longest of the last 10 to 20 ms with the gap before it, how much of both the thread
was on the CPU, and what was going on. Kept in fixed memory by the firmware's thread, and logged once, with the next status line.
_Avoid_: late period (it may have several), worst audio call (that's the status line's, of its 300 s, late or not).

**Bunched periods**
Periods the sound card takes together after a stall (on the UNO Q three or four within about 15 us, after 2 to 3 ms with
none), its own buffer having covered the gap. The ring position (`host_audio::RingPosition`,
`unit/firmware/ring_position.h`) shows them to the engine half a period apart, never ahead of the player, so that it
doesn't cull for them.
_Avoid_: xrun (nothing ran dry), jitter.

**Engine late (count)**
The engine's own count of renders that started after the codec had played everything the render before them queued
(`renderHeadroom.underruns`), judged by the time between renders; what the Deluge's render headroom menu shows as
underruns. Reads the ring position as shown to the engine, so it can miss one just after bunched periods.
_Avoid_: underruns (on DeluQ that word is the sound card's).

**Direness**
`AudioEngine::cpuDireness`, 0 to 14: how short of time the engine judges itself, from what's queued against what the
next render will cost. Above 0 it makes oscillators, filters and interpolation cheaper; it falls one step per 1/8 s.
"Direness max" is the highest reached in a status line's period or a run.

**Cull**
The engine cutting voices to keep up (`cullVoices()`), counted by path: hard (a voice for each 16 samples over the
limit, leaving 7: killed, terminated, and one force-released), soft (one voice, force-released), under min (one, with
`MIN_VOICES` or fewer playing). A count of cull actions, and of the voices they went after; not the voice benchmark's
`culled`, which is the voices held less the fewest still held at any time in a step (a voice already releasing can be
culled again; an audio clip can be culled).
_Avoid_: voice stealing (a new note taking an old voice, which isn't a cull).

**Surface runner**
The surface link and the Push session on a thread of their own while the firmware runs (`surface::Runner`, `unit/surface/surface_runner.h`):
an ordinary thread (SCHED_OTHER), below the audio thread, that opens the Push 2 and the HDMI mirror's shared
memory and its MIDI port (each when asked), plugs the link into the PIC link if any opened, and pumps it every 5 ms,
handing each of the Push session's pictures to the Push screen and the mirror publisher. With the MIDI port open, what the
Push 2 sends wakes it between pumps too, and is played on the front panel at once (`pump_pace.h`). A missing Push 2 is one log line.
_Avoid_: surface thread (that's the thread, not the module), daemon.

**Push MIDI port**
The Push 2's User Port, the rawmidi port the surface runner talks MIDI on (`surface::MidiPort`, `midi_port.h`; the
real one opened by name, `openPush2UserPort()`, `push2_rawmidi.h`), non-blocking both ways. The runner first puts the
Push 2 in User mode (Push 2 doc, Set MIDI Mode), so its pads, buttons and encoders come out on this port only, and at
the stop hands it back to Live mode. Commands with a reply go one at a time, each after the last one's reply (or a
timeout), as the Push 2 doc asks: User mode, then the identity request, then the palette reads. What
arrives is parsed by the **MIDI in parser** (`surface::MidiInParser`, `midi_in.h`): raw bytes, split anywhere, into
three-byte messages and whole sysex messages. Env: `HEADLESS_PUSH2_MIDI=0` turns it off, `HEADLESS_PUSH2_LOG=1` prints
each message from the Push 2 but channel pressure. Messages for it wait in a bounded queue and go out whole, in order;
if it was ever full and messages were dropped, the Push 2 is shown everything again once it has emptied.
_Avoid_: MIDI thread (it has none: the runner's thread reads it), Live Port (the Push 2's other port, unused).

**USB MIDI port**
A USB MIDI port on the board other than the Push 2's two (the Midihub's A to D), found by its rawmidi name, never by
card number (`usb_midi::PortInfo`, `unit/surface/usb_midi_out.h`). Each is a hosted USB device of its own in the
engine, in a slot of its own (`host_usb_midi.h`), known by that name. Six at once; a port unplugged frees its slot.
_Avoid_: MIDI device (the engine's word for any of its MIDI outputs), Midihub (one device of several).

**MIDI writer**
USB MIDI out's own thread (`usb_midi::Out::start()`): real-time at SCHED_FIFO 30, below the firmware's thread, while
that one is real-time and where allowed (`host_realtime::becomeMidiWriter()`), else ordinary. Every half millisecond,
on absolute deadlines, it writes what the engine's side copied into each port's ring and reads what each port sent
(USB MIDI in, never waiting); with no port it sleeps. The only caller of a USB MIDI port's write and read; the firmware
thread never is. Its ports come from the **port finder**, an ordinary thread that lists, opens and closes them and keeps
the log.
_Avoid_: MIDI thread, MIDI out runner.

**USB MIDI in**
What each USB MIDI port sends, played to the engine as a Deluge's USB host port delivers it (Dex v6gzc943): the MIDI
writer reads each port into the slot's input ring; on the firmware thread the USB MIDI link parses it into USB-MIDI
packets (`usb_midi::InStream`, `unit/surface/usb_midi_in.h`), and the USB stack's stand-in, `usb_cstd_usb_task()`
(`host_usb_midi.cpp`), hands them to the engine as the hosted device's received data, which the engine's own
`checkIncomingUsbMidi()` reads. A port that goes is detached only after the engine has read a release for each note it
held. Never the Push 2's ports.
_Avoid_: MIDI input thread (there is none), MIDI thru (the engine's own setting, another thing).

**Clean stop**
How a run ends when it is asked to (Dex 59jyduv9): SIGTERM (`systemctl stop` or `restart` of the engine service, the
run scripts' board pause and their guard), SIGINT (Ctrl-C) or SIGHUP asks for it (`host_stop.h`), the firmware's main
loop returns within a tenth of a second, and the run ends as it does at the end of its time: the song stops, the sound
card stops, and the surface runner puts back the palette, blanks the Push 2 and sends it to Live mode. A second signal
while stopping ends the process at once.
_Avoid_: graceful shutdown, kill (a kill skips all of it).

**Half-grid paging**
How the Push 2's 8x8 pads show the Deluge's main grid: one half at a time, 8 of its 16 columns, with a button that
pages to the other half (ADR 0004). The Deluge's 2 sidebar columns are not part of it: audition goes to the Push's
scene-launch buttons and mute to the upper button row.
The Push 2 UX spec replaces it as the Push's model (docs/push2-ux-spec.md, section 7.1; ADR 0004's amendment of
2026-12-13): the Push's window moves 8 columns at a time in one continuous motion, and the sidebar columns go where
the spec's section 7.2 says.
_Avoid_: scrolling, zoom (the Deluge's own moves through time, not between halves).

**Deluge limits**
The real Deluge's voice and CPU limits. The port keeps them by default, so songs behave as on a Deluge. A host
setting can lift them; it is off by default (ADR 0004).
_Avoid_: voice cap, CPU budget.

**Engine patch**
One DeluQ change to the firmware under `deluge/src` or `deluge/lib`, made only where the host layer can't do the job:
a file `deluge/patches/NNNN-short-name.patch`, a header (Subject, Purpose, Why not host-side, Upstream, Files,
Ticket, Test) and a diff whose every hunk carries a `DeluQ patch NNNN` marker in the code it adds (ADR 0006).
Numbers are never reused. Generic changes go upstream as pull requests instead.
_Avoid_: fork, local change, hack, `#ifdef DELUQ` (markers are comments; the patched tree is only built as DeluQ).

**Patch series**
The engine patches in the order they apply, listed in `deluge/patches/series` (quilt's format). `deluge/src` and
`deluge/lib` are upstream at `UPSTREAM` plus the series and nothing else: the nightly sync replays it three-way, and
`scripts/engine-patches.sh check` proves it in CI.
_Avoid_: patch stack, patch queue, the patches in `docs/patches/` (parked off the tree, not applied).

**Surface API**
The one named interface through which the Push surface and the HDMI views read and change engine state
(docs/push2-ux-spec.md, section 2.3): a host task on the firmware's scheduler, registered with `addRepeatingTask()`
and the `RESOURCE_SD_ROUTINE` resource, that fills the engine-state snapshot and runs the command path. Mostly host
code calling the engine's public functions, with a few engine patches as seams (the parameter-edit seam first).
_Avoid_: engine bridge, engine API (the engine's own functions are not it), the shim.

**Engine-state snapshot**
The surface API's read side (Dex j0qwaow4): a double-buffered copy of what the surface and HDMI show (view,
transport, tracks, parameters, notes, levels and the rest), written by the surface API's task and read, latest
complete copy, by the Push screen thread and the HDMI writer. There is one, shared by both. The popup part is built
(`popup_text::slot()`, Dex 5vwxh1vv); the rest isn't yet.
_Avoid_: state cache, model mirror, the mirror (that's the firmware's output, not the engine's state).

**Repeater**
What plays held pads again and again at the note repeat rate (`unit/firmware/note_repeat.h`): the surface tells it what
is held, and the firmware's thread polls it, pressing the pads through the firmware's own `matrixDriver.padAction()` at
the velocity each was struck with (`note_repeat_engine.h`). An **adopted** pad is one pressed over the PIC link before
Repeat went on: the Repeater plays it again, but its release comes over the PIC link.
_Avoid_: arpeggiator (the Deluge has its own), note echo, stutter (Repeat held in the other views).

**Command path**
The surface API's write side (Dex p2ds0jle, miw6ia65; ADR 0011): **commands**, plain data such as "turn this strip's
volume by 3 steps" (`unit/firmware/command.h`), which the front panel module queues in order with PIC bytes and encoder pin
turns, and which one task on the firmware's scheduler does (`command_path.h`, `command_path_engine.h`). A command never
overtakes a press sent before it; a press may overtake a command. It waits while the card routine runs, and a knob's turns
add up meanwhile; one asked for on a song that has gone since is dropped. The same task says what the surface shows of the
engine (`command_path::says()`). Most of what the Push asks of the engine is on it (the list is the variant `Command` in
`command.h`: the Mix page, the touch strip, the scroll, hosted controls, drum keys, browse, delete and duplicate, quantize,
the load answer, Master, HAZE, the song and share controls); note repeat has a channel of its own still.
_Avoid_: RPC, control channel, macro (a macro is virtual Deluge presses; a command calls the engine).

**Scroll command**
The first of the surface's commands (Dex 00a6diln; `command_path::ScrollBy`, `unit/firmware/command.h`): the view that is up
scrolled a bar at any zoom (Page Left/Right) or a screen (Left/Right past the edge of the Push's window), which no Deluge
control does. What is played after it waits until it is done (0.5 s at most). The firmware says which ways the view can
scroll, for the buttons' LEDs, and which screens it didn't scroll, for the window to move back (`scroll_command.h`). The
firmware's own Shift, held or sticky, makes it nothing.
_Avoid_: page turn, X turn (stage 1's way: an X encoder detent, a screen).

**Mirror**
The front panel module's record of what the firmware sent back through the PIC link: pad colors (18x8, the sidebar
included), LEDs, the gold knobs' indicators and the latest OLED frame (`front_panel::Mirror`;
docs/push2-ux-spec.md, section 2.4). The Push layout module and the stage 1 HDMI view read it.
_Avoid_: shadow state, the snapshot (that's engine state the surface API copies).

**Macro**
A timed sequence of virtual Deluge presses and encoder turns for one Push action, sent through the PIC link and the
encoders' pins (docs/push2-ux-spec.md, section 2.7). A fallback: used before the surface API has a command for the
job, and afterwards only where the Deluge's own gesture is the only public way in. Virtual presses are
reference-counted with real ones, and a macro never leaves a Deluge button held.
_Avoid_: script, key sequence, command (the command path calls the engine directly).

**Card routine**
The time while the firmware loads or saves from the SD card and its loading loop lets other work run re-entrantly,
marked by `sdRoutineLock`. Input handlers called then answer `ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE`, and the
surface API defers every queued command until it ends.
_Avoid_: SD lock, loading state.

**Model stack**
The chain of pointers (song, clip, output, parameter set, parameter) the firmware passes to every parameter and note
function, so the function knows exactly what it edits. The firmware's own term; the command path builds one for each
command that edits.
_Avoid_: context, path, target.

**Boot guard**
The front panel module's rule that forwards no button or pad press, runs no macro and executes no command until the
firmware's start-up read loop has finished, because the select encoder's press (the Push's Master button) is also the
PIC's factory-reset response (docs/push2-ux-spec.md, section 2.8). Presses held when it opens are dropped until
released.
_Avoid_: reset lock, safe mode.

**Soft keys**
The Push's two button rows above and below the display, whose labels the display draws and whose functions change
with the view (docs/push2-ux-spec.md, section 5). The upper row (CC 102-109) chooses what the encoders control (the
bank, or the property in Mix); the lower row (CC 20-27) is the view's own options, and track select in Session and
Mix. A key marked "▸" opens a page of keys on the same row.
_Avoid_: function keys, mod buttons (the Deluge's, which leave the Push from stage 2), the upper row as the mute
column (the earlier mapping).

**Bank**
A named page of 8 controls on the Push's 8 track encoders, one control an encoder: parameters (continuous) and
settings (lists or toggles), chosen on the upper row (docs/push2-ux-spec.md, sections 6.1 and 6.3). Banks are host
tables keyed by the target's type and filled from the snapshot, so names and values are the engine's. The Deluge's
gold-knob assignments survive as one bank, [Knobs]. The Clip page and the Note page put 8 controls on the encoders
the same way, but are not banks of a sound.
_Avoid_: encoder page (for a bank), preset, mod pair (the Deluge's 2 gold knobs).

**Step lock**
A per-step parameter value written by turning an encoder while step pads are held in a clip view, on the held steps,
as a gold-knob turn does on a Deluge (`instrumentClipView.noteLocks`, docs/push2-ux-spec.md, section 6.6). With
steps held the encoders keep the current bank and write step locks ([Locks], the default); [Note] edits the held
notes instead. Step locks go through the parameter-edit seam, so they reach the engine's own code.
_Avoid_: p-lock, parameter lock (Elektron's names), step automation (the firmware's automation at a held position,
which the same turn also writes).

**Section**
The Deluge's group of clips launched together in Session; each clip belongs to one (`Clip::section`). On the Push, in Session's
grid layout, sections are the pad rows and the scene buttons launch them. A real Deluge has 24; the "more sections"
engine patch raises the limit to 64, saving clips past 23 with a `deluqSection` field (docs/push2-ux-spec.md, D11).
_Avoid_: scene (the Push's name for the same row), pattern.

**OLED dock**
The Deluge's 128x48 OLED image drawn on the Push display, at 2x in the content band (docs/push2-ux-spec.md, section
4.3). It appears only in the Deluge menu view, for a firmware popup until the screen draws the snapshot's popup text
(and after that one with no text there), and as a debug toggle in Setup; it is not part of normal play from stage 2.
_Avoid_: OLED mirror, screen copy.

**Deluge menu view**
The Push view that opens by itself whenever the firmware shows a UI with no native Push page (the settings menu, a
menu not yet ported, a setting with no native control yet), and closes with that UI (docs/push2-ux-spec.md, sections
3, 4.4 and 5.7). It shows the OLED dock, and the upper keys and encoders 1-4 drive the sound editor's horizontal
menus. It keeps every Deluge function reachable from the Push.
_Avoid_: fallback mode, OLED view, Deluge mode.

**DRUM**
DeluQ's own drum synth voice (`deluge/hosted/drum`), the fourth hosted engine: one drum sound an instance, a tone
that drops onto its pitch and a filtered noise, mixed and driven. In a file `hostedEngine="drum"`; in a kit each row
has an instance of its own. Its eight live controls are PITCH, DROP, DROPTIME, T DECAY, N FILTER, N DECAY, MIX and
DRIVE.
_Avoid_: drum machine (it is one voice; the kit is the Deluge's), sample drum.

**RXL**
DeluQ's second drum synth voice (`deluge/hosted/rxl`), the fifth hosted engine, beside DRUM: one drum sound an instance,
in one of four **types** (TONE, SNARE, CYMBAL, HAT), made of two or three oscillators that bend each other (FM), a click
and a filter. In a file `hostedEngine="rxl"`. Its live controls' names go with the type. Its settings' pages are VOICE,
COLOR and TRIM. Its voices come from the LXR-02 firmware published by Erica Synths, modified.
_Avoid_: LXR (a trademark, and not what this is), DRUM 2.

**M24**
DeluQ's synth of many sound models (`deluge/hosted/m24`), the sixth hosted engine: up to eight voices of one **model** at a time,
21 of 24 planned. In a file `hostedEngine="m24"`. The models are open source by Emilie Gillet, changed for DeluQ.
_Avoid_: the names of the module they come from and of its maker (trademarks, and not what this is), mode, patch.

**HAZE**
DeluQ's texture effect (`deluge/hosted/haze`): one for the song, which tracks send to beside the reverb. Its modes are GRANULAR and
DELAY. It holds a second of what is sent, the **memory**; **freeze** keeps that second, and nothing goes in. Not a hosted engine: it
makes no notes and belongs to no track. Its settings are the song's (`Song::haze`), a track has a **send** (`Output::hazeSend`) and a drum a
**share** of its kit's (`SoundDrum::hazeShare`); none of them is a param, so none is automated.
_Avoid_: grain (the Deluge's own mod effect, `ModFXType::GRAIN`), the names of the module it comes from and of its maker.

**Map (of a hosted engine's models)**
A live control that chooses a model by name: its places stand in groups, and a knob walks through them
(`hosted::Engine::places()`). A song keeps a model by its **number**, which never changes; its **place** is only where it stands.
_Avoid_: menu, list.

**Home (of a model)**
The values a model's controls and settings have when nobody has set them and the sound's own model is another one: a good
sound to start from. Choosing a model by hand lets go of the controls that were set by hand, so they stand at its home.
_Avoid_: default, init, preset (a file).

**Setting (of a hosted engine)**
A value of a hosted engine's sound that is not one of its eight live controls: DRUM's wave, its filter's type, its
level (`hosted::Engine::settingPages()` and on). It is the record's value and nothing else: no Deluge param, so no
automation, no value of a clip's own and none of a held step; a turn changes the sound in every clip, and a save
writes it with the record. The engine names its settings in pages of eight (DRUM's are SHAPE and TRIM). What a
reset goes back to, and what a screen marks a change against, is the **loaded sound**: the settings as the record
was read from a file, kept in memory only.
_Avoid_: param (the Deluge's, which a live control is), option, the Deluge's settings (its menu, saved in flash).

**Numbered value (of a hosted engine)**
A value of a hosted engine's record by the number that a host outside DeluQ, such as the DeluQ plugin in Ableton Live, knows it by
(`deluge/hosted/numbered_values.h`): all of them, those under the live controls and the settings too. The eight live controls have
numbers of their own, the same for every synth, and are **knobs** there. A number that has been released never changes its meaning.
_Avoid_: param id (the engine's own, from 0), parameter (the host's word for what it automates).

**The song's page, the song's compressor**
What the Push's Device page shows in a sound's place with the key SONG, or by itself in song view with no hosted engine
selected: COMP, the six knobs of `Song::globalEffectable.compressor` with a gain reduction meter, and KNOBS, the Deluge's
gold knobs on the song. The six are values of the song (`command_path::SongControl`, `engine_status::SongPage`), not params,
so none is automated.
_Avoid_: glue alone (**Master glue** is another compressor after it, the instrument's, on or off), the sidechain (a track's).

**Drum key**
A button below the display while the Device page is up over a kit with Affect Entire off: it selects one of the kit's
drums (`command_path::SelectDrum`), in the order of the clip's rows from the bottom (`engine_status::KitDrums`), and
sounds it where the song doesn't. With Shift, Mute or Solo held the same buttons are track keys.
_Avoid_: drum pad (the pads are the Deluge's grid), audition key (what is auditioned from the Deluge's column can be recorded).

**Choke (of a hosted drum)**
What a kit does to the drums of a choke group when one of them, in choke mode, is hit: the firmware fast-releases
their voices and, since engine patch 0056, calls `hosted::Engine::choke()` on a hosted one, which ends its sound at
once unless the engine has something gentler (DRUM damps within 3 ms).
_Avoid_: mute, cut group.
