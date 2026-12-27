# Tracks on outputs of their own, and Ableton Link: a study

Dex 53qs1vl9 and 9dfi8ggz, 2026-12-25. A design on paper: nothing here was built or run.

**Build the outputs first, then Link. Neither needs an engine patch in its first version.**

- **Outputs:** the engine already hands the host every track by itself (patch 0007) and already has a call that says
  exactly which frames went to the sound card. Joining the two gives each track a pair of channels in step with the mix, to
  the sample, as host code only.
- **Link:** keep the Deluge on its own clock and steer that clock, rather than playing Link in as MIDI clock. The outside
  clock path would work and is just as exact, but the tempo knob, the count-in and the time-stretch cache stop working on it.

Marks: *read* (file and line, at master a0cc8cbd; engine paths are below `deluge/src/deluge`, host paths below
`deluge/tests/unit`), *documented* (a link), *measured* (where), *modeled*, *assumed*.

## 1. Tracks on outputs of their own

### What is there today

- The player takes 32 frames at a time from the engine's stereo ring of 128 (*read*, `firmware/ring_position.h`) and makes
  frames of 4 channels, the EVO 4's shape: left, right, and two of silence (*read*, `firmware/codec_ring.h`,
  `Period::kChannels`). The master recorder has the same 4 written into it (*read*, `firmware/master_record.h:28`).
- The card is opened by name, `hw:EVO4`, as 4 channels of S32_LE at 44.1 kHz in periods of 32 (*read*,
  `firmware/host_audio_alsa.cpp:91-104`, `hdmi-kiosk-board.sh:348`). Any other shape is refused.
- Patch 0007 calls the host after each track renders, with the mix before and after it. The difference is that track: its own
  effects, delay, volume and pan included (*read*, `model/song/song.cpp:2733-2785`). It is on whenever the Push's display or
  the HDMI screen is, since the meters use it (*read*, `headless/deluq_instance.cpp:284`).
- **The engine has multitrack USB of its own, which the host answers "no" to.** Upstream added a mode in which a Deluge sends
  a computer 8 channels: the mix, and three stereo buses, 3/4 to 7/8. A track can be routed to a bus, or to one channel of it
  in mono, and leaves the mix; the song's reverb send can be routed too. The choice is in the track's menu and is saved in the
  song (*read*, `drivers/usb/usb_audio.h:143-181`, `model/output.cpp:282`, `model/song/song.cpp:1329`,
  `gui/menu_item/usb/audio.h`). DeluQ's stand-ins for these functions are host code (*read*, `firmware/host_engine_io.cpp`,
  `firmware/unbuilt_drivers.cpp:94-120`).

### Three ways to take the tracks out

| | How | For | Against |
| --- | --- | --- | --- |
| **A. A copy, from patch 0007's tap** (chosen) | The host keeps each track's difference and plays it on its own pair | No engine change; as many tracks as the card has pairs; the mix on 1/2 stays whole; works with no setting | The player can't take a track *out* of the mix this way |
| B. Upstream's buses | The host answers "multitrack is on" and gives the engine its three buses | No engine change; upstream's own menus, saved in the song, readable by a real Deluge; a track leaves the mix; the reverb send can go out | 3 pairs or 6 mono channels, fixed in upstream code. Raising it renumbers the mono choices already saved in songs, and a check in the menu stops the build |
| C. A new patch with wider buses | Our own routing in `Song::renderAudio()` | Anything we like | Another patch in a function upstream changes often: `song.cpp` had 57 commits in a year ([multicore study](multicore.md)) |

**A first, B later on top of it.** They don't collide: A decides what happens with no setting, B obeys a choice made in the
song. C isn't needed for anything asked for so far.

### In step with the mix, to the sample

The tap runs while a window renders. The window reaches the ring a little later, sometimes in two pieces. The engine tells the
host about each piece: `usb_audio::sendToHost(frames, renderOffset)` is called right after the frames are in the ring, with
how far into the window they start, and the ring position (`AudioEngine::i2sTXBufferPos`) is already moved on (*read*,
`processing/engines/audio_engine.cpp:1939-1955`). It is only called if the host says `sendingToHost()`, which has one other
use, the reverb send's route, and that needs multitrack on (*read*, `:1460`).

```mermaid
flowchart LR
  R[Each track renders] -->|patch 0007's tap| W[Track window<br>128 frames a pair]
  R --> M[Mix: reverb, song effects,<br>compressor, glue, limiter]
  M --> X[Codec ring, stereo]
  M -->|sendToHost: these frames,<br>this offset| W
  W --> T[Track ring, same slots]
  X --> P[Player: one period]
  T --> P
  P --> C[Card: 1/2 mix, 3/4 first track, ...]
```

So a new module, the **track ring**, has a small interface: *a track rendered*, *these frames went out*, *give me this
period's channels*. It has the codec ring's slots, so a frame of the mix and the same frame of a track have the same index.
They leave in one ALSA write. Nothing can slip, and there is no clock to match.

Two details decide whether that holds:

- **Order.** The mix is in the ring some microseconds before its tracks are. A player that comes in between, on another core,
  would play the new mix with old tracks. The track ring therefore says up to which frame it is written. A period past that
  plays silence on the track channels and is counted, apart from the engine's own late count.
  *As built:* one "written up to here" doesn't survive a late engine, which writes places the player has already passed. So
  each period of the ring says which one it is, and which of its frames are written.
- **No hidden delay in the mix.** The song's effects, compressor and glue work in place, and the limiter is written to have
  zero latency (*read*, `dsp/master_bus.h:9`). If one ever looks ahead, the tracks would lead the mix by that much. A test
  should hold it: an impulse from one track lands on the same frame in both.
  *Corrected while building it (O2):* there is one, of half a sample. The song's compressor always runs, and its saturation
  works on the mean of each sample and the one before (*measured*, `HeadlessTests`, `TrackOutputs`; *read*,
  `getTanHAntialiased()`). The frames themselves are the same ones, and half a sample is 11 us, so nothing is done about it.

The latency is the mix's, with nothing added. While stems are exported the engine says so (`startRender(false)`), and the track
ring stays silent.

### What each output carries

| | In the mix, 1/2 | On a track's own pair |
| --- | --- | --- |
| Track effects, its own delay, volume, pan, mute, solo | yes | yes |
| Reverb (one for the whole song) | yes | **no**: the track is dry |
| Song effects, song volume, compressor, glue, limiter | yes | **no** (*read*, `audio_engine.cpp:1220-1234`) |
| Metronome, sample preview | yes | no |

- That is what a mixer wants: dry channels, then its own compressor and reverb. The cost is that DeluQ's reverb can only be
  heard through 1/2. A reverb return alone would need a small new patch, or version B's route of the *send* to the XR18's
  own reverb.
- Level: 4 doublings, which puts a track 1.4 dB under where it is in the mix with the song's volume at its default.
  *Corrected while building it (O2):* this study first said 5, as upstream lifts its buses (*read*,
  `drivers/usb/usb_audio_pcm.h:48`). But the mix is at full scale at 2^26.8 of the outputs' own level (*measured*,
  `readout::kMixFullScale`), so 5 would be 4.7 dB over the mix, and clip a track that doesn't clip there.
- **A kit is one track.** Its kick can't get an output of its own from the tap, which sees whole outputs. For "kick on its own
  channel", put the kick in a kit by itself. Single kit rows need a new tap inside the kit's render: a later patch.

### Which track goes where, with no setting

1. Channels 1 and 2 are the mix, on every interface.
2. Tracks that make sound (synths, kits, audio tracks) take the next pairs, in the Session grid's column order. The grid shows
   the song's *last* output first (*read*, `firmware/engine_status.h:75`), and a new track goes to the head of the list (*read*,
   `model/song/song.h:199`, `song.cpp:3618`), so **adding a track doesn't move the others**.
3. A track keeps its pair until the song is loaded again. Deleting one leaves a gap for the next new one.
4. Tracks past the last pair are in the mix only. The XR18 has room for the mix and 8 pairs.
5. Two outputs: nothing changes from today.

The Push's Mix page and the HDMI strips show each track's pair, such as `3/4`. Later, a route chosen in the track's menu
(version B) wins over the rule for that track.

### Memory and processor

- Memory: 16 track channels of 128 frames, once for the window and once for the ring: 16 KB.
- Processor, *modeled*: for 8 tracks, 512 samples to subtract, lift and store a period, and 576 to lay out for the card. At 4
  cycles a sample that is about 2 us of the 726 us period, 0.3 % of one core. Cache misses come on top. **Expect under 1 %**,
  against DEMO's 14.5 % (*measured*, `docs/benchmarks/render-lengths.md`). The mix is already copied before each track for the
  meters, about 1 us an output for a 128-frame render on a PC, meters' work included (*measured*, pull request 36).
- The laying out for 18 channels is the player's work, a thread that must never be late. It is a fixed, short loop.

### The interface: 44.1 kHz, USB, hot-plug

- **44.1 kHz only.** (Not since yv2s96zu: a card at 48 is converted for, all 18 channels, at an estimated 4 % of a core;
  one with longer periods is played too. The manual says how.) The engine can't run at another rate, and resampling 18 channels isn't worth it. The XR18
  "operates at 48 kHz by default, but can be changed to 44.1 kHz", with the main outputs muted first (*documented*,
  [its manual](https://www.adorama.com/col/productManuals/BEXR16.pdf)); the setting is in X AIR Edit under Setup, Audio/MIDI,
  Clock Rate ([a user's report](https://forum.audacityteam.org/t/asio-problems-on-xr18-solved/59033)). Left
  at 48, the open should fail with words a player can act on: "XR18 is at 48 kHz: set its clock rate to 44.1".
- **Its format is not known here.** The manual says an 18 by 18 USB interface. Whether ALSA shows S32_LE or packed 24-bit,
  and whether 32-frame periods hold, only the device can say. Linux's USB quirk tables list several Behringer interfaces and
  not the XR18 (*read*, [quirks.c](https://github.com/torvalds/linux/blob/master/sound/usb/quirks.c),
  [implicit.c](https://github.com/torvalds/linux/blob/master/sound/usb/implicit.c), today's master, not the board's kernel).
- **Bandwidth is not the worry.** 18 channels of 4 bytes at 44.1 kHz are 3.2 MB/s, 25 Mbit/s, each way. The Push 2's picture
  is 327,680 bytes (*read*, `GLOSSARY.md`, Display frame): at most 157 Mbit/s if it were sent 60 times a second. High-speed USB,
  which they would share behind one hub, is 480. Audio has reserved time on the bus and the Push's bulk transfers take what is
  left, so the Push would slow down first (*assumed*, from how USB works).
- **Interrupts are the worry.** Every USB interrupt lands on CPU 0, and the present card already stops for 2.1 to 2.8 ms about
  every 306 s, which its 128-frame buffer just covers (*measured*, `docs/benchmarks/board-tuning.md`,
  `docs/audits/hardware-timing.md`). An interface with a smaller buffer, or longer stops, would click.
- **Finding it:** look at every sound card, and keep those with playback at 44.1 kHz in 32-frame periods, a known format and at
  least 2 channels, on USB (so HDMI's audio is never picked). The one with the most outputs wins, and a name in the settings
  wins over all.
- **Hot-plug:** the sound card keeper stays as it is, and its "open" becomes "find and open". A card that plays is never left
  for a better one; it changes when it is unplugged, or at a restart. One card at a time: two would have two clocks.

## 2. Ableton Link

### License: fine

- Link is GPL version 2 "or (at your option) any later version", or a paid license (*read*,
  [LICENSE.md](https://github.com/Ableton/link/blob/master/LICENSE.md), commit fd3cc12, and `Link.hpp`'s header). DeluQ is
  under GPL version 3 (*read*, `LICENSE`; the engine's files say "version 3 or later"). Taking the "later version" makes
  Link's code GPL-3.0, so the two can ship as one program under GPL-3.0. Had it been version 2 only, they couldn't.
- Its one dependency, asio, is under the Boost Software License 1.0 (*read*), which goes with the GPL (*assumed* from the FSF's
  list). Keep both notices, and follow Ableton's guidelines (a PDF in their repository) if the Link name or badge is shown.

### Network, threads, processor

- Peers find each other by multicast on 224.76.78.75, port 20808 (*read*, Link's `discovery/IpInterface.hpp`). A router that
  keeps wireless devices apart, as guest networks do, would hide them. The board's Wi-Fi power saving is already off and its
  search for access points tied down (`docs/manual.md`), and both would have hurt Link.
- Link has a network thread of its own. The engine never waits for the network: a session's state is read and changed from
  the audio thread by calls documented as real-time safe (*read*, `Link.hpp`, `captureAudioSessionState()`,
  `commitAudioSessionState()`). The audio thread here is the **firmware's thread**, since it alone may touch the clock.
- Start Link's thread as an ordinary one. Link does so itself unless asked (*read*, `platforms/linux/ThreadFactory.hpp`;
  its own high setting is FIFO 35, just below the firmware's 40), and DeluQ's firmware thread already starts ordinary threads
  (*read*, `firmware/host_realtime.h`). A late thread makes Link learn of a tempo change late; it doesn't move the beat.
- Processor: a few packets a second for each peer. Not measured; well under 1 % (*assumed*). Memory likewise small.

### The real problem: two clocks

The Deluge counts time in samples (`AudioEngine::audioSampleTimer`). A timer tick is due at a sample, and a window is cut
short so that it starts on that sample (*read*, `audio_engine.cpp:1334-1364`). Link counts microseconds. The sound card's
crystal and the board's differ by some tens of parts in a million (*assumed*): 50 is 2 samples a second, 30 ms after ten
minutes. So **matching the tempo is not enough: the phase has to be held for as long as the song plays.**

**Way 1: play Link in as an outside clock**

- The entry is public: `startMessageReceived()`, `clockMessageReceived(time)`, `stopMessageReceived()` (*read*,
  `playback/playback_handler.h:71-74`). `time` is a place in the codec ring, so the host can put a clock on any sample of the
  next 128 (*read*, `playback_handler.cpp:1886-1896`). DeluQ's MIDI in passes 0, "now", and wobbles by when the task runs, 0.5
  to 2 ms (*read*, `firmware/host_usb_midi.cpp:86`, `docs/manual.md`). Link's clocks wouldn't.
- What it accepts: 24 clocks a beat. The tempo is the mean over the last 24; there is no limit on how uneven they are, and none
  is rejected (*read*, `:1995-2008`). But notes are placed from the *last* clock (`:1854`), so a late clock moves its notes by
  its whole error.
- The start: after Start, the first clock is tick 0, wherever it falls. So to start on the bar, send Start early and the first
  clock on the bar's sample.
- **What is lost** while the engine follows an outside clock: the tempo knob does nothing (`:2343`), so tempo can't go out;
  recording's count-in is dropped (`:1603`); restarting while playing is refused (`:254`); and time-stretched loops can't use
  their cache (`model/voice/voice_sample.cpp:2079`), which costs processor time just when a song has audio in it.
- What is won: pitched-with-speed samples are bent back into step, which only happens on this path
  (`model/sample/sample_playback_guide.cpp:130`).

**Way 2: steer the engine's own clock** (chosen)

- *Tempo in:* `Song::setBPM(tempo, false)`, public, no undo step. It keeps the place in the beat and reschedules what is
  due (*read*, `model/song/song.cpp:2840-2882, 3406`).
- *Tempo out:* compare `Song::timePerTimerTickBig` with what Link last set. If it differs, the player, a tap, an undo or tempo
  automation changed it: tell Link. No hook is needed.
- *Phase:* add the same small amount to `timeLastTimerTickBig` and `timeNextTimerTickBig` (public, in 2^-32 samples), then
  reschedule as `setTimePerTimerTick()` does. Move it, don't change the tick's length: a length that changes all the time
  would look like tempo changes to everything synced, and upset the stretch cache.
- *How fast:* at most a sample every 10 ms or so. Normal drift needs about 2 a second, one at a time, which can't be heard.
- *Start on the bar:* after a normal start the first tick is set for "now", in `timeNextTimerTickBig`, as the last thing
  `setupPlaybackUsingInternalClock()` does (*read*, `playback_handler.cpp:462`). The host then moves it to the sample of the
  next bar. Until the first tick is done, the engine takes the position as 0 (*read*, `:1322`, `:1234`). The count-in
  still works, from that bar. The move must come before the next render, so while Link is on the Push's Play goes through the
  command path (ADR 0011): one command, on the firmware's thread, calls the engine's own `playButtonPressed()` and moves the
  tick. A start that comes another way (a MIDI command, a menu) plays at once, and is off the bar.
- *Swing* is worked out inside each stretch between two timer ticks (*read*, `:1131-1158`), so it moves with them. Everyone
  else in the session hears straight beats at the same tempo.
- *Audio loops:* with speed and pitch independent, the engine lets a loop drift up to 7.8 ms, then stretches it back, on either
  clock (*read*, `model/clip/audio_clip.cpp:636-664`). With pitch tied to speed nothing pulls it back on this way. Such a
  loop could drift about 2 samples a second, unless it starts afresh as it loops (not checked). If that is heard, one line of
  patch in `sample_playback_guide.cpp:130` cures it.

| | Way 1, outside clock | Way 2, steering |
| --- | --- | --- |
| How exact | 1 sample | 1 sample |
| Tempo goes out | no | yes |
| Tempo knob, count-in, restart | lost | kept |
| Engine code | none | none |
| What upstream could break | the MIDI clock's meaning: very unlikely | the two time variables' meaning: unlikely, silent if it happens |

Way 2 leans on engine variables rather than a promised interface. That is its price. Keep it in one file, the **clock
steerer**, with one test that would catch a change: steer a playing song by 10 samples and find its next note 10 samples later.
Way 1 stays as the fallback.

If MIDI clock comes in while Link is on, the engine changes to the outside clock by itself (*read*, `:1869-1880`). Link then
stops steering and says so. MIDI clock *out* keeps working, and carries Link's tempo to the hardware.

### Beats, bars, start and stop

- Link's *quantum* is the bar: the song's bar length in quarter notes. Song position 0 is a bar line. Others with the same
  quantum are in phase with it ([Link's documentation](https://ableton.github.io/link/)).
- **Alone in a session:** Play starts at once, as today, and Link is told that this is beat 0.
- **With others:** Play waits for the next bar. The Push shows that it waits.
- **Joining while the song plays:** the session's tempo is taken, never forced on the others. The phase would need a jump of
  up to two beats. First version: don't jump, show "off the bar", and line up at the next Play.
- **Loading a song while others are connected:** the session's tempo stays (Link's own test TEMPO-3 asks for it).
- **Tempo automation** in a song goes out to everybody. That is what automation of the session's tempo means, but the manual
  has to say it.
- **Start/stop sync** is an option apart: another's Start starts DeluQ on the next bar, its Stop stops it. Joining never
  starts or stops anything.
- Link's tempo is 20 to 999 BPM (*read*, `link/ClientSessionTimelines.hpp:33`). Outside that DeluQ keeps the nearest limit.

### Compensating for the output

Link's rule: add the output's latency to the time asked about
([README](https://github.com/Ableton/link/blob/master/README.md)). For the sample that is rendered next:

> heard at = now + (frames waiting in the codec ring + frames waiting in the card) / 44100 + the interface's own delay

The first two are known: the ring's place, and ALSA's `snd_pcm_delay()`, which `framesInCard()` already reads on the player's
thread (*read*, `firmware/host_audio_alsa.cpp:61`). They come to 8.3 ms on the EVO 4 (below; this study first said 6 or 7). The third isn't
known to software. It needs one number for each interface, set once by ear or by a recording.

The card's periods sometimes come in bunches, so a single reading can be 3 ms wrong. The **card clock** module fits a line
through the last seconds' readings and answers one question: *when will this sample be heard?* Link ships such a filter
(`HostTimeFilter`, a line through 512 points, *read*), but it takes the time at each call, bunches and all. Ours should
read time once a period, on the player's thread, and leave out the ones that came late. Link's clock is
`CLOCK_MONOTONIC_RAW` (*read*, `platforms/Config.hpp`), so read that one there.

**Built** (L1): `firmware/card_clock.h` fits the line, `firmware/song_clock.h` puts the engine's samples on it, and the status line says the
output latency and the card's drift. It reads every fourth period. Of each 0.4 s it keeps the middle
reading, and fits the last 24 s of those. On a made-up card, 50 parts in a million off, asked up to 0.7 ms late and up to a millisecond behind in what it says: the
drift to 1 part in a million after 30 s, a frame's time to 0.1 ms.

**On the board** (*measured*, 2026-12-25, EVO 4, two status lines of 300 s): 8.4 and 8.3 ms on average, 9.3 at most; the card's crystal at +11.7, then
+5.8 parts in a million.

- *Where 8.3 ms comes from.* The ring just filled, 128 frames; 255 more in the card, 128 in ALSA's buffer and about as much again in USB transfers under
  way; less half a period, since the look comes at any moment: 367 frames. The 6 or 7 left out the USB part: Linux makes enough transfers to hold "an entire ALSA buffer" (*read*, Linux 7.0,
  `sound/usb/endpoint.c`), and `snd_pcm_delay()` counts them. The 255 is from [the pad latency run](../benchmarks/pad-latency.md) of 2026-12-24.
- *Why the drift moved by 6.* Most likely the reading, not the crystal. A reading *can* be early: the driver takes 44 frames off for each millisecond tick
  of the bus since it last sent, even when the tick came a moment after (*read*, `snd_usb_pcm_delay()`, `sound/usb/pcm.c`). In the pad latency run 36 of 3000 readings are 44 frames short, 1.2 %. The card
  clock kept the earliest of each 0.4 s, so it kept just those. Simulated with the driver's rule and 1 % of early readings, a steady 8 parts in a million is told as -9 to 19, and each
  frame 0.6 ms too soon, so the real latency may be up to 0.8 ms more than the line says. With the middle reading of each 0.4 s in place of the earliest: 7.8 to 8.1, and 0.1 ms. The card clock now does that.

### What the player sees

- A Link switch and a start/stop switch in the Push's Setup. Kept with the instrument, not in the song.
- While on, one small field, beside the tempo on the Mix page and in the HDMI screen's top line: `LINK`, and how many others.
  Dim with nobody there, lit when in phase, and `off the bar` or `waiting` when that is so. The Play button blinks while it waits.
- The UI/UX agents draw it (house rule), and the manual follows with the pull request that ships it.

### Testing without a second device

1. **In one test program:** a second Link object as the peer, and the engine on the null card at simulated time. Link's own
   sessions can be faked at the clock steerer's interface, which takes only "the beat at this time" and "the tempo". So drift,
   tempo changes and starts are tested in milliseconds, exactly, with no network.
2. **On one PC:** the engine on the null card and Link's example program LinkHut, on the same machine. Link enables multicast
   on the loopback address (*read*, `platforms/asio/Context.hpp`). Record both, and compare click against note: Link's test plan
   allows 3 ms.
3. **On the network:** the engine on the board and LinkHut on a PC. Phase error and Wi-Fi delays come from a log line, no ears.
4. **By ear, last:** Live on Eric's MacBook, for the interface's own delay.

---

## 3. What to build, in what order

**What they share is little.** One card means one clock, and both work on the firmware's thread through host code. But the
tracks need no clock at all, since they leave with the mix. The card clock is Link's alone, and the only gift is that it also
gives a true latency figure for any interface. So neither has to wait for the other.

**The outputs come first:** Eric has the mixer, it is all host code, it can't disturb a song's timing, and its first pull
request is useful by itself (any interface instead of only the EVO 4). Link brings a dependency, the network and a control loop.

| | Pull request | Ships alone as | Size |
| --- | --- | --- | --- |
| O1 | The card's shape is asked for, not assumed: channels, formats, found by what it can do; the recorder keeps its own shape; clear words when the rate is wrong | Any class-compliant interface plays the mix | medium |
| O2 | The track ring, and the rule for who goes where | Tracks on their own pairs | medium |
| O3 | Each track's pair on the Mix page and the HDMI strips | The player can see it | small |
| O4 | Upstream's own USB routes obeyed: 3 pairs or 6 mono channels, and the reverb send | A track taken out of the mix, saved in the song | medium |
| L1 | The card clock, and the true latency in the status line | A figure we don't have today | small |
| L2 | The Link library, tempo in and out, number of others; off by default | Tempo sync, no phase | medium |
| L3 | The clock steerer: start on the bar, hold the phase | Link as people know it | large |
| L4 | Start/stop sync | An option | small |
| L5 | The switch and the state on the Push and HDMI | No terminal needed (until then a setting of the engine service) | small |

Order: O1, O2, O3, then L1, L2, L3, L5, L4. O4 when somebody misses it. Later, each with a patch: single kit rows, a reverb
return, and the XR18's inputs as sources.

### The riskiest assumption, first

- **Outputs: that the XR18 plays 18 channels at 44.1 kHz in 32-frame periods beside the Push 2 with no underruns.** On the
  board, in a window Eric agrees to, *before O1 is written*: read `/proc/asound/card*/stream0` with the mixer plugged in, then
  30 minutes of silence with `aplay` at the engine's settings while the Push shows a moving picture. No new code. If 32 frames
  won't hold, a longer card buffer comes next (128 frames more is 2.9 ms more latency), and it is better known before the design.
  Somebody has to plug the mixer in; O1 can start meanwhile, tested on a PC with the stand-in ALSA the suites have.
- **Link: that the engine's clock can be steered from outside without anything noticing.** On a PC (omarchy-black2), in a
  throwaway test, *before L2*: move the first tick to a future sample, then move the ticks by 1 sample 20 times a second
  for 10 simulated minutes, with a synth, a kit, swing and both kinds of audio loop. Every note must land on its sample,
  and the loops must stay within the engine's own 7.8 ms. If that fails, way 1 is ready. Wi-Fi is the
  second risk, and only the board can answer it.

  **It holds** (*measured*, 2026-12-25, in simulated time and offline renders, on ARM code: `link_clock_tests.cpp`). Way 2's two
  variables are enough, with no engine patch. The first tick was put 30,011 samples after Play, then the ticks moved a sample about 20 times
  a second for 10 minutes, once later and once earlier: some 11,500 samples each way, more than an hour's drift at 50 parts in a million.

  | | How far from where it should be, in samples |
  | --- | --- |
  | 16ths straight and swung, and an arpeggio | 0, every one |
  | A synced LFO | 4 at most, of a period of 44,100 |
  | A synced delay's echoes | 1. The first echo of a delay just woken lacks up to a render (128) at its front, with or without steering: the engine changes the delay's buffers once a render |
  | One-bar audio loops, speed and pitch independent or tied | 29 to 35 at most (0.8 ms): what the ticks had moved since the loop's start. A loop starts again on the moved tick |
  | The same loop time-stretched | As with the clock left alone, to 20 samples |
  | The tempo 2 % up over a bar in 40 steps | 35 behind for good if nothing corrects it, since `setBPM()` rounds the ticks to whole samples each time; 8 at most and back to 1 with a steerer |
  | Six synths in the firmware's main loop for a minute, moved from a task | 0; no voice culled, direness 0 |

  What it asks of the steerer: don't touch a tick that is due at the very next sample (moved earlier it plays late), and correct the phase after
  each tempo step. A loop tied to its pitch is never pulled back inside its own length, so a long one drifts with the clocks: 2 samples a second at 50 parts in
  a million. Not tested: a kit (its rows go through the same ticks), recording, MIDI clock out, and moves of more than a
  sample. The tests stay in HeadlessTests, so an upstream sync that changes what the two variables mean fails there.

### Questions for Eric

1. **Tracks on the mixer: stereo pairs or single channels?**
   a) Pairs: the mix and 8 tracks on the XR18, panning kept. **Recommended.**
   b) Mono: the mix and 16 tracks, panning lost.
2. **A track that has its own output: does it stay in the mix on 1/2?**
   a) Yes. 1/2 is always the whole song, and you mute it on the mixer when you use the channels. **Recommended**: works with
   no setting, and reverb is still heard.
   b) No. 1/2 then has only the reverb and what has no output, and the compressor and glue work on that alone.
3. **EVO 4 and XR18 both plugged in: which one plays?**
   a) The one with the most outputs. **Recommended.**
   b) The EVO 4 unless it is unplugged.
   c) A choice in Setup.
4. **When Live, or another Link app, presses Play or Stop: does DeluQ start and stop with it?**
   a) Only if you switch that on, apart from Link itself. **Recommended**: it is what Link's other apps do.
   b) Yes, whenever Link is on.
