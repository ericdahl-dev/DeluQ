# OLED frames are copied as the firmware queues them; the OLED's select never starts on the host

Date: 2026-12-12. Decided by Eric (06:05 EST), for Dex ticket enh4atl8 (the PIC link as one serial-ports module).

## Context

On the Deluge the OLED shares an SPI bus with the CV outputs. To send a frame, the firmware queues it
(`enqueueOLEDFrame()`), then `oledRoutine()` asks the PIC chip to select the OLED: it sends SELECT_OLED (248) over the
PIC link and waits for the PIC to answer with the same byte, sends the frame by DMA, then sends DESELECT_OLED (249) and
waits again (`oledWaitingForMessage`). Meanwhile it holds back pad colors (`uartGetTxBufferSpace()` reports 0 while a
select waits to go out). The host has no SPI bus and no PIC chip: the serial ports module (`serial_ports.h`) owns the
PIC link, and whatever is plugged into it (nothing, a test peer, the Push 2 through `surface::Link`) wants the frame,
not a bus handshake. The Push 2 surface core used to answer 248 and 249 itself, which was right only if the bytes were
routed exactly so, and its tests couldn't see that.

## Decision

The serial ports module copies each OLED frame the moment the firmware queues it, into a lock-free slot the PIC's plug
takes the latest frame from (`Plug::takeFrame()`). The firmware's frame queue stays empty, the bus is never busy and
`oledWaitingForMessage` stays OLED_MESSAGE_NONE, so the 248/249 select and deselect cycle never starts on the host.
The surface core no longer answers 248 or 249.

## Consequences

- Nothing on the PIC link ever answers 248 or 249: no select is ever awaited, so there's nothing to answer. While
  `oledWaitingForMessage` is OLED_MESSAGE_NONE (256, which no byte equals) a stray 248 is not taken as an
  acknowledgement; but an adapter that echoed them unasked would have its echo taken as one if a select ever were
  awaited, so no adapter sends them.
- `OLED::freezeWithError()` (hid/display/oled.cpp) still selects the OLED its own way: it sends 248, then waits up to
  50 ms of the slow timer (`TCNT[TIMER_SYSTEM_SLOW]`) for the answer and for the frame's DMA, then waits for the
  select knob. That path predates this decision and is not routed through the module, and on the host it can't
  work: its first wait reads the DMA controller's status at the device's register address (`DMACn()`,
  dmac_iodefine.h), which is not mapped on the host, so it would crash there. Its 50 ms waits for the PIC's answer
  would now end (since host time, peuaufx3 and ADR 0002, the slow timer counts on the host clock), but after them it
  waits for a select knob press nobody makes. The headless tests never reach it.
- `uartGetTxBufferSpace()` is the firmware's formula without its wait for the OLED's select.
- `oledRoutine()` and `oledAcknowledgementReceived()` do nothing on the host; the firmware's OLED select code
  (oled_low_level.c) is not built and not exercised by these tests.
- Only the latest frame since the last take is kept: a far end that takes slowly sees fewer frames, never stale ones.
- With nothing plugged into the PIC, frames are dropped at once, as with no OLED.
