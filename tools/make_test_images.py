#!/usr/bin/env python3
"""Writes the generated images in assets/images (standard library only, no PIL).

pixels-4x2.png: known straight-alpha RGBA values for decoder tests.
icon-128.png:   a rounded square with a gradient, a ring cut out and soft edges, for the
                sandbox; its alpha exercises premultiplied blending and mipmaps.
"""
import math
import struct
import zlib
from pathlib import Path


def write_png(path, width, height, rgba_rows):
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    raw = b"".join(b"\x00" + bytes(row) for row in rgba_rows)  # filter type 0 per row
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9))
           + chunk(b"IEND", b""))
    Path(path).write_bytes(png)


def pixels_4x2():
    return [
        [255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255],
        [255, 0, 0, 128, 0, 0, 0, 0, 10, 20, 30, 40, 200, 100, 50, 255],
    ]


def icon_128():
    size = 128
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = x + 0.5, y + 0.5
            # Rounded square: distance outside a square inset by the corner radius.
            r, half = 24.0, 60.0
            qx, qy = abs(px - 64) - (half - r), abs(py - 64) - (half - r)
            outside = math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r
            # Ring cut out of the middle.
            ring = abs(math.hypot(px - 64, py - 64) - 30) - 7
            coverage = min(max(0.5 - outside, 0.0), 1.0) * min(max(ring + 0.5, 0.0), 1.0)
            t = (px + py) / (2 * size)
            red = int(255 * (0.95 - 0.55 * t))
            green = int(255 * (0.45 + 0.35 * t))
            blue = int(255 * (0.55 + 0.4 * (1 - t)))
            row += [red, green, blue, int(round(255 * coverage))]
        rows.append(row)
    return size, rows


if __name__ == "__main__":
    out = Path(__file__).resolve().parent.parent / "assets" / "images"
    write_png(out / "pixels-4x2.png", 4, 2, pixels_4x2())
    size, rows = icon_128()
    write_png(out / "icon-128.png", size, size, rows)
