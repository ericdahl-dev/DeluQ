# The HDMI screen's help page

The Push's controls for the view or page that is open now, on the board's 1920 x 1080 monitor (Dex n8a3drey). Eric,
2026-12-17: a Push button toggles the HDMI screen between the Mix page and help, for example Shift + Setup.
**Status: built; not yet seen by Eric, nor tried on the Push or the board.**

The pictures in [hdmi-help-page/](hdmi-help-page/) are 1920 x 1080, pixel for pixel, made by [hdmi_help.py](hdmi_help.py)
with the Mix page's renderer; `hdmi_help_test.py` checks the rules below, and SurfaceTests compares the kiosk's own drawing
with the pictures.

![Clip view](hdmi-help-page/clip.png)

## Its words are the manual's

The tables between the `hdmi-help` markers in [the manual](../manual.md#the-help-page) are the only source.
`hdmi_help.py` makes `hdmi_help_text.inc` from them, which the kiosk is built with. The `.inc` is committed, so a build needs no
Python, and `hdmi_help_test.py` fails in CI, also for a pull request that changes only the manual, when the two differ. After
changing a table: `python3 docs/ux/hdmi_help.py`, and commit what it made.

It refuses a table the screen can't show: more than 13 rows, a control over 22 characters, a text over 39, a character the font
doesn't have, or a view the kiosk doesn't know.

## Calling it up

**Shift held, Setup tapped**, shows it, and again closes it. It acts on Setup's release, as Setup's tap does, so Setup's two
combos (Record, Browse) work with Shift down too. The combination did nothing of its own before: it was Setup's tap. It leaves the
Push's page and the Deluge's view as they are, gives no hint popup, and the Deluge's Shift doesn't latch. A Push that is
unplugged closes it, as nothing else could.

## Which page

The first of these that is so:

| Open | Page |
|---|---|
| A menu, a browser or a question over the Deluge's view | `menu` |
| The Push's Mix page | `mix` |
| The Push's Device page: HAZE's, the song's, or a sound's | `haze`, `songpage`, `device` |
| The keyboard screen | `note` |
| Song view, the arranger, a clip's view, the automation view | `song`, `arranger`, `clip`, `automation` |
| Anything else (the Performance view; songs being swapped) | `any` |

## The layout

The header stays as it is ([hdmi-mix-page.md](hdmi-mix-page.md) section 5): the song, the position, and LOAD and UNDERRUNS, which
nobody should lose for help. Under it, in the strips' place:

| Element | Place | Type |
|---|---|---|
| The view | 24, 194 | scale 8 (56 px), WHITE |
| Up to 13 rows, 56 px apart from y 290: the control | x 24, 22 characters | scale 5 (35 px), WHITE |
| What it does | x 714, 39 characters | scale 5, TEXT |
| `SHIFT + SETUP: BACK TO THE TRACKS` | 24, 1034 | scale 4, DIM |

Scale 5 is what wide strips' names have: read from two meters, like them. One list, read downward, rather than two columns in
smaller type.

- **A popup** shows as the Mix page's banner, in the title's place, which it covers exactly: no row is hidden.
- **A menu** has its help in place of the Push's picture. The Push itself shows the menu.
- **No engine, or the start screen:** ENGINE STARTING and ENGINE NOT RUNNING come before help. Help ends the start screen, as a
  popup does. With no song, help shows.
- **A monitor of another size** has no help page: it mirrors the Push.

## What it costs

The kiosk draws the page once, when it opens or the view changes: one rectangle of 1920 x 918. Meanwhile no meter is drawn or
sent, so an open help page costs less than the tracks do. A popup sends the title's place alone (1872 x 92). A test counts all
three. The engine publishes one more byte ten times a second, and `engine_status::collect()`, on the firmware's thread at its
lowest priority, compares the root view with five addresses. Nothing is added to the audio.
