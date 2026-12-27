# Commands run in order with the presses before them

Status: accepted, 2026-12-24 (Dex miw6ia65)

The Push 2 asks the engine for things no control of the Deluge does: a scroll of a whole bar, a track's volume from the
Mix page, a pitch bend from the touch strip. Each had a channel of its own to the firmware's thread, with its own task,
its own rules and its own mistakes. GLOSSARY.md promised that a command never overtakes a press made before it, and only
the scroll kept that: a step held and the track's Mix encoder turned at once turned the whole track's volume, not the
step's, in 3 of 20 tries at different moments of the scheduler's round.

Decided: one queue (`deluge/tests/unit/firmware/command_path.h`), one task on the firmware's scheduler
(`command_path_engine.cpp`), and commands as plain data (`command.h`), each with a rule for how it is queued and one
function that does it.

- **Order.** A command carries how many PIC bytes were queued before it, and runs once the firmware has read that many.
  Waiting for an empty buffer instead, as the scroll does, would never end under a steady stream of presses.
- **Only one way.** A press may run before a command asked for just before it. Were that promised too, a turning knob
  would hold up the pads, which come first.
  A command that changes what a press means is the exception, selecting a track: what is played after it waits for it.
- **A knob's steps add up** while they wait, if nothing was pressed between them. So however long the card was busy, the
  knob goes straight to where it was turned (Eric, 2026-12-24).
- **A new song starts clean.** Commands asked for on the song before are dropped, those made while the new one loads
  among them (Eric, 2026-12-24). That a song has gone is noted as it is deleted, not told from its address: with nothing
  playing, the new song is often at the very same one. A pitch bend is one moment of a gesture that can last longer than
  the song: the touch strip held through a load leaves the new song alone until it has been let go.
- **A limit on each run.** The task's thread renders the audio. A run starts no further command once 0.2 ms have
  passed. One command can't be interrupted, so each is timed, and the engine's status line says the longest.

**The encoders' turns** (amended 2026-12-24) are ordered with the presses too, by the same position among the PIC bytes, but
both ways (`turns_in_order.h`): what is held while an encoder turns has to be held for all of its detents. Shift let go up
to 20 ms after a fast turn of 7 detents was lost for 14 to 82 % of them. So a button's press or release, and a pad's release,
is read only once the turns before it have been taken. A pad's press isn't held back. To keep the wait short, a black
encoder's detent takes one run of the encoder task, not the four its pins' changes took. The wait ends after 0.1 s whatever
happens, since the firmware takes no turns while the card is busy.

**What was played while a song loads** (amended 2026-12-24) is forgotten too, not only the commands (`song_loads.h`): the
presses of pads and buttons that the firmware hasn't read when the new song's view opens, each with its release whenever
that comes, the encoders' turns and Note view's pads. The front panel forgets those it hasn't sent yet. Before, they played into the new song. What was held
before the load and let go during it is let go.

**A command that holds what follows it** (amended 2026-12-25) does so for half a second at most, then it is given up on and
never done. The firmware may take no commands for much longer: a song loaded while another plays waits for the player, who
may be holding Browse and let it go to say when. Only the scroll had that limit.

Not chosen: commands inside the PIC byte stream itself, which orders both ways but holds up the pads, and runs engine code
inside a driver's read; and the surface saying what state it wants instead of what to do, which can't say "launch" or
"undo".

The Mix page's volumes went first, then the touch strip, then the scroll. The share sync and note repeat have their own
channels still.

**What is on it now** (amended 2026-12-26): most of what the Push asks of the engine, not only those three: hosted
controls, drum keys, browse, delete and duplicate, quantize, the load answer, Master, HAZE, and the song and share controls.
The variant `Command` in `unit/firmware/command.h` is the list. Note repeat's channel is still its own.
