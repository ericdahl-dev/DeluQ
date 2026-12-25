# A paced player with a host buffer: is it worth building?

Dex tttetvsh, 2026-12-24. A design on paper: nothing here was built. Marks: *measured*, *read* (from the source), *modeled*.

**No.** What it was for, 64-frame renders, `DELUQ_WHOLE_PERIODS=1` already gives, with no new player. It would add 1.5 ms
or more to every note played, and it wouldn't give the engine more time.

## The idea

The player takes 32 frames from the engine's 128-frame ring whenever the sound card asks, so the engine sees its room grow
in lumps. A paced player would take frames by the clock, as the Deluge's DMA does, into a host buffer of 64 to 256 frames, and
steer its pace to the card's clock. The ticket expected 64-frame renders from it, 15 to 25 % less work, for 0.7 ms.

## What it would win

| Expected | What we know now |
| --- | --- |
| 64-frame renders, 15 to 25 % less work | Whole periods do that: DEMO's audio load went from 18.9 % to 14.5 %, 23 % less (*measured*, board, 25 minutes each). |
| Larger renders because the room grows smoothly | The other way round. The engine renders once more than 10 frames are free, about twice the room (`getRenderSize()`, *read*). With a smooth ring and time to spare that is about 16 frames, at 1.8 times the cost a frame of 64 (*modeled*). It would need a rule like whole periods' as well. |
| The card's stalls absorbed | Already so. They last 2.1 to 2.8 ms, about every 306 s; the card's own buffer of 128 frames (2.9 ms) covers them, and `ring_position.h` spreads the periods that then come together. No underruns in the board runs of 2026-12-24 (*measured*). |
| Fewer late periods and culls | None left to win in DEMO: 35 minutes with 0 of each (*measured*, `docs/benchmarks/board-tuning.md`). |

It also can't help an engine that is late. The paced player empties the ring at the same average speed, so the engine
still has the ring's 128 frames, 2.9 ms, to come back in. The host buffer sits after the ring, and protects only the card.

## What it would cost

- **Latency:** the whole host buffer, on top of today's: 1.5 ms for 64 frames, 2.9 ms for 128, 5.8 ms for 256. The ticket's
  0.7 ms is a buffer of 32 frames, too small to cover a stall. A played note now takes 3.6 ms on average to leave the ring, and
  2.9 ms with whole periods and notes at once (*modeled*, `docs/benchmarks/render-lengths.md`): 64 frames would take back more than twice
  what those two switches win.
- **A clock to steer:** the pace has to follow the card's clock for hours without running dry, filling up or being heard.
  This is the hard part, and a new way to fail.
- **Timer wake-ups** on a real-time thread, more often than the card's 1,378 a second if the ring is to move more finely
  than now.
- **Work redone:** late periods, the peak, the freeze's silence, the recorder and unplugging all hang on "the card took this
  period" (`codec_ring.cpp`, *read*).

What it could remove is small: `ring_position.h`, 55 lines and its tests.

## Instead

1. Whole periods together with notes at once: 14.5 % load, no culls in 25 minutes, notes sooner than today (*measured*, but for the
   notes, which are *modeled*). Whether they become the default is Eric's to decide.
2. Close the ticket.

## What would reopen it

- **Underruns or late periods that come with the card's stalls,** on this card or another. Try a larger card buffer first:
  one number in `host_audio_alsa.cpp`, for the same latency.
- **A song that is late with whole periods on.** That needs a longer ring, not a paced player: room for 128-frame renders, 12
  to 13 % less work than 64 (*modeled*), for more latency. The ring's length is the engine's own constant, so that is an engine
  patch.

The model behind the figures: 42 % of a 32-frame render's instructions in DEMO, and 38 % in a dense song, don't depend on its
length (*measured* under qemu, `docs/studies/multicore.md`), and the rest grows with it.
