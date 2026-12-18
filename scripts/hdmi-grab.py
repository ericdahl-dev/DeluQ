#!/usr/bin/env python3
"""A picture of the board's HDMI screen, with the Python standard library and libX11 only (nothing to install).

  python3 hdmi-grab.py              on the board, with DISPLAY and XAUTHORITY set: the X screen as a PPM on stdout.
  python3 hdmi-grab.py png IN OUT   anywhere: the PPM IN as the PNG OUT.

scripts/hdmi-shot.sh runs both: the grab on the board (read-only: it reads the screen, it doesn't stop the sound or
take the board's lock), the PNG on this machine, so the board does no compressing. Tests: scripts/hdmi_grab_test.py.
"""
import re
import struct
import sys
import zlib


def to_ppm(raw, width, height, bytes_per_line, bits_per_pixel, byte_order):
    """An X ZPixmap's rows (32 bits a pixel; byte_order 0 is LSBFirst: B, G, R, X in memory) as a binary PPM."""
    if bits_per_pixel != 32:
        sys.exit("hdmi-grab: %d bits a pixel; only 32 is read" % bits_per_pixel)
    r, g, b = (2, 1, 0) if byte_order == 0 else (1, 2, 3)
    out = bytearray(width * height * 3)
    for y in range(height):
        row = raw[y * bytes_per_line:y * bytes_per_line + width * 4]
        at = y * width * 3
        line = bytearray(width * 3)
        line[0::3] = row[r::4]
        line[1::3] = row[g::4]
        line[2::3] = row[b::4]
        out[at:at + width * 3] = line
    return b"P6 %d %d 255\n" % (width, height) + bytes(out)


def to_png(ppm):
    """A binary PPM (P6, 8 bits a channel) as an RGB PNG."""
    # P6, then width, height and the top value, each after white space or comment lines, then one white space.
    m = re.match(rb"P6(?:(?:\s|#[^\n]*\n)+(\d+)){3}\s", ppm)
    if not m:
        sys.exit("hdmi-grab: not a binary PPM")
    width, height, top = (int(f) for f in re.findall(rb"\d+", re.sub(rb"#[^\n]*\n", b" ", ppm[2:m.end()])))
    pixels = ppm[m.end():]
    if top != 255 or len(pixels) < width * height * 3:
        sys.exit("hdmi-grab: the PPM is cut short or not 8 bits a channel")
    stride = width * 3
    rows = b"".join(b"\x00" + pixels[y * stride:(y + 1) * stride] for y in range(height))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def grab():
    """The X root window's pixels, as the board's X server holds them: (raw, width, height, bpl, bpp, byte order)."""
    import ctypes
    import ctypes.util

    x = ctypes.cdll.LoadLibrary(ctypes.util.find_library("X11") or "libX11.so.6")
    x.XOpenDisplay.restype = ctypes.c_void_p
    x.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x.XDefaultScreen.argtypes = [ctypes.c_void_p]
    x.XDisplayWidth.argtypes = [ctypes.c_void_p, ctypes.c_int]
    x.XDisplayHeight.argtypes = [ctypes.c_void_p, ctypes.c_int]
    x.XDefaultRootWindow.restype = ctypes.c_ulong
    x.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
    x.XGetImage.restype = ctypes.c_void_p
    x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_uint,
                            ctypes.c_uint, ctypes.c_ulong, ctypes.c_int]

    class XImage(ctypes.Structure):  # its first fields, as Xlib.h has them
        _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int), ("xoffset", ctypes.c_int),
                    ("format", ctypes.c_int), ("data", ctypes.POINTER(ctypes.c_ubyte)), ("byte_order", ctypes.c_int),
                    ("bitmap_unit", ctypes.c_int), ("bitmap_bit_order", ctypes.c_int), ("bitmap_pad", ctypes.c_int),
                    ("depth", ctypes.c_int), ("bytes_per_line", ctypes.c_int), ("bits_per_pixel", ctypes.c_int)]

    d = x.XOpenDisplay(None)
    if not d:
        sys.exit("hdmi-grab: no X display (DISPLAY=:0 and XAUTHORITY set? is the kiosk's X session up?)")
    screen = x.XDefaultScreen(d)
    width, height = x.XDisplayWidth(d, screen), x.XDisplayHeight(d, screen)
    image = x.XGetImage(d, x.XDefaultRootWindow(d), 0, 0, width, height, 0xFFFFFFFF, 2)  # 2: ZPixmap
    if not image:
        sys.exit("hdmi-grab: XGetImage failed")
    im = ctypes.cast(image, ctypes.POINTER(XImage)).contents
    raw = ctypes.string_at(im.data, im.bytes_per_line * height)
    return raw, width, height, im.bytes_per_line, im.bits_per_pixel, im.byte_order


def main(args):
    if args[:1] == ["png"] and len(args) == 3:
        with open(args[1], "rb") as f:
            png = to_png(f.read())
        with open(args[2], "wb") as f:
            f.write(png)
    elif not args:
        sys.stdout.buffer.write(to_ppm(*grab()))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
