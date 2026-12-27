# The sound card's buffer: 128 frames, and why not 96

DeluQ opens a sound card with a buffer of 128 frames, 4 periods of 32. A shorter one was tried on the board, for a pad heard sooner.
**It doesn't work: with 96 the EVO 4 took 39,757 frames a second in place of 44,100, for a day,** and nothing DeluQ counted showed it: 0
underruns, 0 late periods, 0 culls. At 128 it is right (+9.7 ppm).

## What was measured (the board, 2026-12-26)

| `DELUQ_CARD_FRAMES` | Frames a second | `sound card clock` | Output latency | Underruns |
| --- | --- | --- | --- | --- |
| 128, the default | 44,100 | +10 ppm | 8.3 ms | 0 |
| 96 | 39,757 (`hw_ptr` in `/proc/asound/EVO4/pcm0p/sub0/status`: +795,743 in 20.015 s) | -98,530 ppm | 7.9 ms | 0 |

Meanwhile `/proc/asound/EVO4/stream0` said `Momentary freq = 44101 Hz`: the interface asked for the right rate, and each packet it got was
the right size. So one packet in ten wasn't sent: the song lasts a tenth longer, with holes in it. Nobody has listened to it.

**Every board figure taken at 96 was taken with a tenth less to do** (loads, late periods, whether a run was settled), so none of them counts. The
pad latency table's figures are from 128.

## The cause

Read in Linux 7.0 (`sound/usb/endpoint.c`, `sound/usb/pcm.c`, `drivers/usb/host/xhci-ring.c`):

1. The driver makes a USB transfer for each period of the buffer: 3 for 96 frames, 4 for 128. A transfer that ends is filled again and
   queued behind the others.
2. The USB host's driver gives each transfer the USB frame (1 ms) it is to begin in. One due in the first frame that can still be met
   is put off to the next (`xhci_get_isoc_frame_id()`), and the bus sends nothing in between.
3. With 4 transfers, the three still under way last 2.2 ms, so the fourth is always due in a later frame. With 3, the two under way last 1.45 ms,
   and it often isn't.
4. The driver reports an underrun only if a transfer ends and there is nothing to fill it with. Here there always is. So the holes are
   counted nowhere.

`card-buffer/usb-model.py` works that through, packet by packet. For a card at 44,101 it gives **39,758 frames a second at 96 and all of
them at 128.** The board's figures are 39,757 and 44,100.

**How sure this is.** The model was made from the source, not fitted, but two things in it were taken for granted: that the board's USB host has
Contiguous Frame ID and a scheduling threshold of 0. With a threshold of 1 it gives 38,402 at 96; without Contiguous Frame ID, nothing is lost.
And the board's kernel is a build of 7.0 whose changes weren't read. These two settle it, on the board, reading only:

    sudo grep -H . /sys/kernel/debug/usb/xhci/*/reg-cap    # HCCPARAMS1 bit 11 (0x800) set, HCSPARAMS2 bits 0 to 3 zero
    cat /proc/asound/EVO4/stream0                          # "Sync Endpoint", and no implicit feedback

## The rule for any card

It isn't the EVO 4's doing, so it holds for any high-speed interface on this host: **the buffer less one period must last more than 2
ms.** By the model, 64 x 2 and 128 x 2 frames do as well as 32 x 4. At 48 kHz, 32 x 4 is exactly at the edge (96 frames are 2.0 ms): use 5 periods.
On a host with a threshold of 2 or more, 128 would lose some too; which is why the engine measures the pace of every card and doesn't take the rule's word.

What DeluQ asks for (`cardBuffer()` in `deluge/tests/unit/firmware/paced_takes.h`), in the card's own frames:

| The card | Period x periods | Heard later than on the EVO 4 by (worked out, with as much again in USB) |
| --- | --- | --- |
| 44.1 kHz, 32-frame periods | 32 x 4 = 128 | |
| 48 kHz, 32 | 32 x 5 = 160 | 1.6 ms, of which 0.73 the converter's |
| 44.1 kHz, 64 (a full-speed dongle can't do less than a millisecond) | 64 x 3 = 192 | 2.9 ms |
| 48 kHz, 64 | 64 x 3 = 192 | 2.9 ms, of which 0.73 the converter's |
| 44.1 kHz, 1024, the longest | 1024 x 3 = 3072 | 134 ms |

**Longer periods don't take the engine's time.** Such a card has room for several of the ring's periods at once, and they are taken one after another
all the same, each a sixteenth sooner than it plays. In `paced_takes_tests.cpp`, a minute of each length from 64 to 1024 with every wake of the player up to 0.2
ms late: never dry, and never a whole ring taken in less than three quarters of its time. Taken as there is room, 128-frame periods take the whole ring at once.

**The conversion to 48 kHz** (`rate_converter.h`), 64 taps a frame, by its tests:

- level to 0.001 dB up to 18 kHz, -0.017 dB at 20;
- beside a tone at -6 dBFS up to 18 kHz: -109 dB, images and rounding together; at 20 kHz -99 dB;
- a mix at full scale that comes out over it is cut there, not wrapped;
- 32 frames of delay, 0.73 ms, which the clock Ableton Link will use counts in.

What it costs, counted under qemu-user one instruction at a time (armhf, `-O3 -mtune=cortex-a53`), the writing out for the card included: 5,600
instructions a period for the mix, 50,500 for the mix and eight track pairs, the same for every period. That is 7.8 and 70 million a
second. At one a cycle it would be 0.4 % and 3.5 % of a core at 2 GHz, and 25 us in each period's 726: an estimate, not timed on the board. It is all on the
player's thread, so the engine's own load doesn't show it.

## What the engine does about it

`deluge/tests/unit/firmware/card_pace.h`: the frames the card takes, by the host's clock, over 10 s at a time.

- **More than 0.3 % off, twice on end** (20 to 30 s): the card isn't at its rate. No clock on USB may be that far off (0.05 % for a high-speed device,
  0.25 % for a full-speed one), a start's filling is 0.06 %, a stall is over in one of the two, and a stretch with an underrun doesn't count.
- **With a shorter buffer asked for,** the card is closed and opened again with 128, by itself. The log: `sound card: EVO4 plays 9.8 % slow with
  a buffer of 96 frames: 128 from now on; opened again`.
- **With 128,** the HDMI screen, the log and the status line say it: `EVO4 plays 9.8 % slow: replug it`.

`DELUQ_CARD_FRAMES=96` and `64` are still there, for a test. Anything else is refused, with a line in the log, and 128 it is. The Codec ring, the engine's
own 128 frames, isn't touched.

## What the status line says of the buffer

`card buffer 128 frames, longest wait 0.98 ms (0 over 1.45 ms, 0 over 2.18), at least 205 frames left`, each of the 300 s
since the line before:

- **longest wait**: the longest time from one period the card took to the next. 0.73 ms is the pace. A stall shows here whatever caused it.
- **over 1.45 ms, over 2.18**: how many waits were longer than two and than three periods.
- **at least ... frames left**: the fewest the card still had, buffer and USB, when the player came. Worked out by the card's own clock, to about
  10 frames. Under the buffer's own size means USB was about to run dry. It isn't known for the moment of an underrun; the underruns count is.

They cost no question to the card: the time is the ARM counter's, and the rest one clock read every fourth period, as before. None of them shows a
card off its rate.

128 also covers the board's stalls, which 96 mostly wouldn't: no transfer is made meanwhile, and what is in USB plays on, 2.9 ms of it. The
stalls measured lasted 2.1 to 2.8 ms, one about every 306 s. They were NetworkManager's scans, which the Wi-Fi tie ended ([board setup](../board-setup.md)).
