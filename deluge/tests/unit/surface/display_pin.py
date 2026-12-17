#!/usr/bin/env python3
"""The literals in display_pin.h, from the Push 2 display's documented format alone (Ableton's "Push 2 MIDI and Display
Interface Manual", Display Interface Protocol), not from the C++: run it and compare when the pin is in question.

A frame on the wire: the 16-byte header, then 160 lines of 2048 bytes: 960 RGB565 pixels (little-endian) and 128 filler
bytes, XORed with E7 F3 E7 FF repeating. The OLED image (128x48, 6 rows of 128 bytes, bit n of a byte the nth pixel
down) is drawn white on black at 3x, centered.
"""
import struct


def fnv1a64(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def noise():
    """768 bytes of Knuth's MMIX generator from seed 1, each the state's top byte."""
    state, out = 1, []
    for _ in range(768):
        state = (state * 6364136223846793005 + 1442695040888963407) & 0xFFFFFFFFFFFFFFFF
        out.append(state >> 56)
    return out


def pixels(image):
    lit = lambda x, y: image[y // 8 * 128 + x] >> (y % 8) & 1
    left, top = (960 - 128 * 3) // 2, (160 - 48 * 3) // 2
    return [[0xFFFF if 0 <= x - left < 384 and 0 <= y - top < 144 and lit((x - left) // 3, (y - top) // 3) else 0
             for x in range(960)] for y in range(160)]


def wire(rows):
    plain = b"".join(struct.pack("<960H", *row) + bytes(128) for row in rows)
    mask = bytes([0xE7, 0xF3, 0xE7, 0xFF])
    return bytes([0xFF, 0xCC, 0xAA, 0x88]) + bytes(12) + bytes(b ^ mask[i % 4] for i, b in enumerate(plain))


for name, image in (("blank", [0] * 768), ("full", [0xFF] * 768), ("noise", noise())):
    rows = pixels(image)
    print(f"{name}: wire 0x{fnv1a64(wire(rows)):016X}, "
          f"pixels 0x{fnv1a64(b''.join(struct.pack('<960H', *row) for row in rows)):016X}")
