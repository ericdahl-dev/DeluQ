#!/usr/bin/env python3
"""Checks hdmi-grab.py's two pure steps without a display: an X image's rows to PPM, and PPM to PNG.

Usage: python3 scripts/hdmi_grab_test.py (standard library only).
"""
import importlib.util
import os
import struct
import sys
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("hdmi_grab", os.path.join(HERE, "hdmi-grab.py"))
grab = importlib.util.module_from_spec(spec)
spec.loader.exec_module(grab)


def png_pixels(png):
    """Decodes an 8-bit RGB, non-interlaced PNG with filter 0 rows (what to_png writes): (width, height, rows)."""
    assert png[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    at, idat, chunks = 8, b"", []
    while at < len(png):
        length, kind = struct.unpack(">I4s", png[at:at + 8])
        body = png[at + 8:at + 8 + length]
        crc, = struct.unpack(">I", png[at + 8 + length:at + 12 + length])
        assert crc == zlib.crc32(kind + body), "bad CRC in " + kind.decode()
        chunks.append(kind)
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            assert (depth, color, interlace) == (8, 2, 0)
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    assert chunks[0] == b"IHDR" and chunks[-1] == b"IEND"
    raw = zlib.decompress(idat)
    stride = 1 + 3 * width
    rows = []
    for y in range(height):
        line = raw[y * stride:(y + 1) * stride]
        assert line[0] == 0, "filter type"
        rows.append(bytes(line[1:]))
    return width, height, rows


class ToPpm(unittest.TestCase):
    def test_bgrx_little_endian_rows_with_padding(self):
        # 2 x 2, 32 bits a pixel, each row padded to 12 bytes (an X server may pad bytes_per_line).
        raw = bytes([0x03, 0x02, 0x01, 0x00, 0x30, 0x20, 0x10, 0xFF, 0xEE, 0xEE, 0xEE, 0xEE,
                     0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xEE, 0xEE, 0xEE, 0xEE])
        self.assertEqual(grab.to_ppm(raw, 2, 2, 12, 32, 0),
                         b"P6 2 2 255\n" + bytes([1, 2, 3, 0x10, 0x20, 0x30, 0, 0, 0xFF, 0, 0xFF, 0]))

    def test_big_endian_byte_order(self):
        # MSBFirst: X, R, G, B in memory.
        raw = bytes([0x00, 0x01, 0x02, 0x03])
        self.assertEqual(grab.to_ppm(raw, 1, 1, 4, 32, 1), b"P6 1 1 255\n" + bytes([1, 2, 3]))

    def test_refuses_other_depths(self):
        with self.assertRaises(SystemExit):
            grab.to_ppm(bytes(6), 1, 1, 6, 16, 0)


class ToPng(unittest.TestCase):
    def test_a_ppm_becomes_the_same_pixels_in_a_png(self):
        pixels = bytes([1, 2, 3, 4, 5, 6, 7, 8, 9, 250, 251, 252])
        width, height, rows = png_pixels(grab.to_png(b"P6 2 2 255\n" + pixels))
        self.assertEqual((width, height), (2, 2))
        self.assertEqual(rows, [pixels[:6], pixels[6:]])

    def test_reads_the_header_as_netpbm_writes_it(self):
        # Newlines between fields and a comment line are allowed in a PPM header.
        width, height, rows = png_pixels(grab.to_png(b"P6\n# a comment\n1\n1\n255\n" + bytes([9, 8, 7])))
        self.assertEqual((width, height, rows), (1, 1, [bytes([9, 8, 7])]))

    def test_refuses_what_is_not_a_full_ppm(self):
        for bad in (b"", b"P5 1 1 255\n\x00", b"P6 2 2 255\n" + bytes(5)):
            with self.assertRaises(SystemExit):
                grab.to_png(bad)


if __name__ == "__main__":
    sys.exit(unittest.main())
