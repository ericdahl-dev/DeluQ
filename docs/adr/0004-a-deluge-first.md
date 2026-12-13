# 0004: A Deluge first, with improvements and adjustments that make sense

Date: 2026-12-12. Decided by Eric. Applies to every ticket in the port.

## Context

The port runs the Deluge firmware's engine on the UNO Q, with the Push 2 as the surface. The hardware is not a
Deluge's. The Push 2 has one 8x8 pad grid, where the Deluge has a 16x8 grid plus 2 sidebar columns. The Push 2 has a
bigger display. The UNO Q has its own I/O, and HDMI. So the port must differ from a Deluge somewhere. Without a rule,
each ticket would decide on its own how far, and the port could drift into another instrument.

## Decision

**A Deluge first, with improvements and adjustments that make sense.** Wherever a player would notice, the port
behaves like a real Deluge: sound, sequencing, timing, files and workflow.

It differs only:

1. where the hardware differs: one 8x8 Push 2 instead of the Deluge's 16x8 grid plus 2 sidebar columns, a bigger
   display, the UNO Q's I/O, HDMI; or
2. where a change clearly plays better, is additive, and never changes what an existing Deluge song does.

Tests for "makes sense":

- A song, kit or synth from a real Deluge loads and sounds the same. This is non-negotiable.
- Hardware-adaptation layers (the Push surface, HDMI, the MCU shield) may differ.
- Engine features go upstream as pull requests to SynthstromAudible/DelugeFirmware, not into our copy. `deluge/src`
  stays unmodified, and we pick features up through upstream syncs (Dex ticket bhrzyix0). One local change predates
  this ADR: b537972, a 64-bit fix to `d_string.cpp`. Eric parked it with the 64-bit/Mac work (2026-12-12): the next
  upstream sync (bhrzyix0) drops it, it is kept as docs/patches/0001-d_string-refcount-4-bytes-on-64-bit.patch, and
  whether it goes upstream or is re-applied is decided when the Mac build (hwmrvprl) resumes.

Decisions under the rule:

- **Grid.** The Push shows half the Deluge grid (8 columns), with a button to page to the other half (half-grid
  paging). The surface spec (Dex ticket 7t1js4ih) makes that button the left and right arrows. The sidebar's audition column goes to the
  Push's scene-launch buttons and its mute column to the upper button row above the pads (Eric, 2026-12-12).
- **CPU.** The port keeps the Deluge limits on voices and CPU by default. A host setting can lift them. It is off by
  default, so songs behave as on a Deluge.
- **HDMI.** Stage 3, a big-screen editor (Dex ticket dfz2pbc5), is allowed as an additive extra.
- **Upstream line.** `deluge/src` tracks nightly DelugeFirmware `main` (the 1.4 nightly), the fullest community
  firmware (Eric, 2026-12-12). He first chose the v1.3.0 stable release, then reversed it the same day in favor of the
  fullest firmware. The trade-off: behavior and file formats can run ahead of released Deluges. The current
  snapshot is main fd74086. Dex ticket bhrzyix0 syncs to the newest main, and later syncs repeat it. Each sync
  records the upstream SHA and runs the five suites on the board. Upstream pull requests go against main, so a feature
  we upstream reaches the port at the next sync after it merges.
- **Reference for "a Deluge".** Eric has no Deluge. So compatibility is checked against upstream's own test songs and
  the factory SD card content, loaded and played on the UNO Q build.

## Consequences

- Every ticket is judged against this ADR.
- Reviewers flag any diff to `deluge/src`.
- A real Deluge's files are the test of sound: a change that makes one load or sound different is wrong, whatever
  else it gains.
- An improvement that is not hardware adaptation must be additive. If it would change an existing song, it doesn't
  ship.

## Amendment: engine patches (ADR 0006, 2026-12-12)

ADR 0006 replaces "`deluge/src` stays unmodified" in the tests for "makes sense": generic engine changes go upstream as
pull requests; DeluQ-specific engine changes go in the engine patch series, `deluge/patches/`, each marked in the code
and described in its header. `deluge/src` and `deluge/lib` are upstream at `UPSTREAM` plus that series, and nothing
else. The consequence "Reviewers flag any diff to `deluge/src`" becomes: a diff to `deluge/src` comes with its patch
file, and CI enforces it (`scripts/engine-patches.sh check` in pc-suites). The test that a real Deluge's song, kit or
synth loads and sounds the same still holds for every patch.

## Amendment: the Push 2 surface (UX spec, 2026-12-13)

Eric accepted the Push 2 interaction design spec on 2026-12-12 (docs/push2-ux-spec.md, section 12). It follows his
decision of 2026-12-12, 21:07: "I am not trying to interface with a real Deluge. If we can be better, be better." For
the surface, it replaces three parts of this ADR. The rule for files and sound is unchanged: a song, kit or synth from
a real Deluge still loads and sounds the same, and ADR 0006 and the amendment above still govern engine changes.

- **The panel.** "Differ only where the hardware differs" no longer means copying the Deluge's panel onto the Push
  1:1. The Push 2 is DeluQ's front panel and is played Push-natively: a Push label does what it says on a Push, the
  display and the two button rows are soft keys, and the Push does more than a Deluge panel where it can (velocity,
  pressure, 8 parameters at once). Spec sections 1 ("Design principles") and 12.1.
- **Grid.** Half-grid paging is no longer the grid model. The engine keeps its 16-column views and the Push shows 8
  columns of them, but Left and Right move the Push's window 8 columns at a time in one continuous motion, with no
  halves for the player to think about; Page Left and Right move a bar; Session has a track window. Spec section 7.1.
- **Encoders.** The 8 track encoders are named parameters in every view (Device banks, Mix properties, the Clip page,
  step locks, the Note page), never copies of the Deluge's 2 gold knobs. The Deluge's gold-knob assignments survive
  as one bank, [Knobs]. The mod buttons leave the Push from stage 2, and the swing encoder is swing. Spec sections 6
  and 12.1 (Q1, Q5, Q6).
- **Sidebar and scene buttons.** The sidebar decision above (audition on the scene buttons, mute on the upper row)
  is replaced. In Session the scene buttons launch sections and per-track mute, solo and stop are on the lower row
  while Mute, Solo or Stop Clip is held. In Arranger and the clip views the scene buttons are the audition column,
  and become the mute column while Mute is held. In Note view with Repeat on they choose repeat rates. The upper row
  chooses encoder banks. Spec sections 7.2 and 12.1 (Q3 and the Sidebar row).
- **HDMI.** The HDMI screen is optional: an extra view that follows and expands the Push's state, never holds state
  and is never required. The Push and its own display do most things alone. Spec sections 10 and 12.3.

The CPU decision above also moves: lifting the Deluge limits becomes a runtime engine setting in Setup, through the
"limits as settings" patch, with the Deluge's values as the default until a board run measures the UNO Q's headroom
(spec section 12.1, Q7, and decision D2).
