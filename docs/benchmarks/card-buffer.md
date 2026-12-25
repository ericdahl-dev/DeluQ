# The sound card's buffer: 128 frames, or 96

From a pad to its sound is 9.1 ms on the board ([pad latency](pad-latency.md)). 5.8 of those are the sound card's: ALSA's buffer of
4 periods, 128 frames, and as much again in USB transfers under way, since Linux's driver makes transfers for the whole buffer
(read in Linux 7.0, `sound/usb/endpoint.c`; 127 frames measured). A period less in the buffer is a period less in both.

| `DELUQ_CARD_FRAMES` | In ALSA and USB | Sooner by | What plays on when the board stalls (USB alone) |
| --- | --- | --- | --- |
| 128, the default | 256 frames, 5.8 ms | | 2.9 ms |
| 96 | 192, 4.4 ms | 1.45 ms | 2.2 ms |
| 64, for a test only | 128, 2.9 ms | 2.9 ms | 1.45 ms |

Anything else is refused, with a line in the log, and 128 it is. The Codec ring, the engine's own 128 frames, isn't touched.

**The risk** is a stall of the board. No transfer is made meanwhile, and what is in USB plays on: when that runs out there is an
underrun, a click. The stalls measured on the board lasted 2.1 to 2.8 ms, one about every 306 s: 128 covers them, 96 mostly
wouldn't. They were NetworkManager's scans, which the Wi-Fi tie ended ([board setup](../board-setup.md)). Whether any are left is
what the trial finds out.

## What the status line says of it

`card buffer 128 frames, longest wait 0.98 ms (0 over 1.45 ms, 0 over 2.18), at least 205 frames left`, each of the 300 s
since the line before:

- **longest wait**: the longest time from one period the card took to the next. 0.73 ms is the pace. A stall shows here whatever caused it.
- **over 1.45 ms, over 2.18**: how many waits were longer than two and than three periods. Each one over 2.18 would very likely be an underrun with 96.
- **at least ... frames left**: the fewest the card still had, buffer and USB, when the player came. Worked out by the card's own clock, to about
  10 frames. Under the buffer's own size means USB was about to run dry. It isn't known for the moment of an underrun; the underruns count is.

They cost no question to the card: the time is the ARM counter's, and the rest one clock read every fourth period, as before.

## The plan for the board

The same song (DEMO) in both parts, the Push and the HDMI screen on, and in each part one file copied to the share, one song loaded and some
minutes of playing. The first status line after a start doesn't count.

1. **At 128, 8 hours or more.** Go on if no wait is over 2.18 ms and the longest is under 1.9. With one or more over 2.18, don't try 96: find the stall first, by its times in
   the log.
2. **One restart, to 96.** Save the song first. On the board:

       sudo mkdir -p /etc/systemd/system/deluq-engine.service.d
       printf '[Service]\nEnvironment=DELUQ_CARD_FRAMES=96\n' | sudo tee /etc/systemd/system/deluq-engine.service.d/card-frames.conf
       sudo systemctl daemon-reload && sudo systemctl restart deluq-engine

   The log then says `sound card buffer: 96 frames asked for`, and `card buffer 96 frames` as the card opens. If ALSA gives another number, stop: the
   trial tests nothing. `output latency` should be about 1.45 ms less.
3. **At 96, as many hours.**
4. **Keep it** with 0 underruns, and late periods and culls no more than at 128. Then a pad latency run for the figure itself: 9.1 should be
   about 7.7.

**Go back** at the second underrun that nothing done to the board explains (an unplugged card does), at one that is heard, or if late
periods or culls are clearly more than at 128. After one unexplained underrun, look at its time and at `longest wait` before going on. To go back:

    sudo rm /etc/systemd/system/deluq-engine.service.d/card-frames.conf
    sudo systemctl daemon-reload && sudo systemctl restart deluq-engine

The file stays through an install, so take it away once 96 is the default, or isn't.

**What the hours prove.** None in 8 hours means, at 95 %, fewer than about 3 in 8: enough to go on, not to promise a clean concert. Leave 96 on for
some days before it becomes the default.
