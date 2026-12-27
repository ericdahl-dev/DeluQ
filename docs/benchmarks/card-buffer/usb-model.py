#!/usr/bin/env python3
"""Which microframes carry a packet of the song: Linux 7.0's snd-usb-audio on an xHCI host, as read, not measured.

  python3 usb-model.py        the table in docs/benchmarks/card-buffer.md

What is modeled, and where it was read (torvalds/linux v7.0):
  sound/usb/endpoint.c   data_ep_set_params(): how many transfers (URBs) are made and how many packets each may hold;
                         synced_next_packet_size(): the frames in a packet, by the card's own feedback.
  sound/usb/pcm.c        prepare_playback_urb(): a transfer ends with the period it is in.
  drivers/usb/host/xhci-ring.c   xhci_queue_isoc_tx_prepare(), xhci_get_isoc_frame_id(): the USB frame a transfer is to
                         begin in, on a host with Contiguous Frame ID (HCCPARAMS1 bit 11), and that one due in the first
                         frame that can still be met is put off to the next.
Taken for granted: a high-speed card with a feedback endpoint, always enough of the song waiting (the player is prompt),
and each transfer's end seen `delay` microframes after it.
"""
import heapq
import math

PER_SECOND = 8000  # microframes


def rate_of(card_rate, buffer, period=32, ist=0, delay=0.3, packets_a_transfer=8, contiguous=True, seconds=20.0):
    """Frames a second the card is given, and how many transfers in a hundred were put off.
    ist: the host's Isochronous Scheduling Threshold, in microframes (HCSPARAMS2, bits 0 to 3)."""
    per_packet = card_rate / PER_SECOND
    smallest = int(per_packet) * 7 / 8  # "with sync from device, assume it can be 12% lower"
    packets_a_period = math.ceil(period / smallest)
    transfers_a_period = math.ceil(packets_a_period / packets_a_transfer)
    most_packets = math.ceil(packets_a_period / transfers_a_period)
    most_frames = math.ceil(period / transfers_a_period)
    transfers = min(12, 18 * 8 // most_packets, transfers_a_period * (buffer // period))

    phase = done = limit = 0.0
    under_way = []  # when each transfer's end is seen
    next_start = None
    bus_free = 0.0
    frames = put_off = made = 0

    def packets():
        nonlocal phase, done, limit
        frame_limit = limit + most_frames
        count = size = 0
        while count < most_packets:
            phase += per_packet
            in_this = int(phase)
            phase -= in_this
            size += in_this
            count += 1
            done += in_this
            ended = done >= period
            if ended:
                done -= period
                frame_limit = 0
            if ended or done >= frame_limit:
                break
        limit = frame_limit
        return count, size

    def submit(now):
        nonlocal next_start, bus_free, frames, put_off, made
        count, size = packets()
        frames += size
        made += 1
        start = now
        if contiguous:
            start = next_start if under_way else math.ceil((int(now) + ist + 10) / 8) * 8
            first_frame = math.ceil((int(now) + ist + 1) / 8)
            if start // 8 <= first_frame:
                put_off += bool(under_way)
                start = (first_frame + 1) * 8
            next_start = start + count
        bus_free = max(bus_free, math.ceil(start)) + count
        heapq.heappush(under_way, (bus_free + delay, made))

    for _ in range(transfers):
        submit(0.0)
    while under_way[0][0] <= seconds * PER_SECOND:
        now, _ = heapq.heappop(under_way)
        submit(now)
    return frames / seconds, 100 * put_off / made


if __name__ == "__main__":
    print("the card's rate, period x periods: what it is given (transfers put off)")
    for card_rate, period, buffers in ((44101, 32, (64, 96, 128, 160)), (48000.5, 32, (96, 128, 160)),
                                       (44101, 64, (128, 192)), (44101, 128, (256,))):
        for buffer in buffers:
            given, late = rate_of(card_rate, buffer, period)
            print(f"{card_rate:.0f}  {period} x {buffer // period}: {given:.0f} ({late:.0f} %)")
    print("96 at 44101 without Contiguous Frame ID:", round(rate_of(44101, 96, contiguous=False)[0]))
    for ist in (0, 1, 2, 4, 8):
        print(f"ist {ist}:", ", ".join(f"{b}: {rate_of(44101, b, ist=ist)[0]:.0f}" for b in (96, 128, 160, 192, 256)))
