#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Writes the generated images in assets/images (standard library only, no PIL).

pixels-4x2.png: known straight-alpha RGBA values for decoder tests.
icon-128.png:   a rounded square with a gradient, a ring cut out and soft edges, for the
                sandbox; its alpha exercises premultiplied blending and mipmaps.
chain-link.png, chain-link-edge.png: a steel chain link seen from the front (a ring) and
                edge-on (a bar), 64 x 32, for chains along paths (ChainVisual).
rope.png:       64 x 16 twisted rope strands, transparent top and bottom rows (smooth
                edges when bent along a path, PathImageVisual).
density.png, density@2x.png: a tile that says how many pixels it has per logical one, 48 x 48
                logical pixels (the two of a real pair show the same picture).
frame.png, frame@2x.png: a brass frame with rivets in its corners around a dark plate, 32 x 32
                logical pixels with borders of 11 for ImageVisual::slices.
quilt.png, quilt@2x.png: a band with studs in its corners and one diamond on each side around a
                dotted field, 32 x 32 logical pixels with borders of 8, whose sides and middle are
                made to repeat (ImageVisual::repeatX and repeatY).
portrait.png:   96 x 96, opaque to its corners: a head and shoulders for rounded images (avatars).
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


def stadium_distance(px, py, cx, cy, half_length, radius):
    """Signed distance to a stadium (a rounded bar along x), negative inside."""
    qx = max(abs(px - cx) - half_length, 0.0)
    return math.hypot(qx, py - cy) - radius


def steel(shade, coverage):
    shade = min(max(shade, 0.0), 1.0)
    return [int(70 + 150 * shade), int(75 + 150 * shade), int(85 + 160 * shade),
            int(round(255 * min(max(coverage, 0.0), 1.0)))]


def chain_link(edge):
    width, height = 64, 32
    rows = []
    for y in range(height):
        row = []
        for x in range(width):
            px, py = x + 0.5, y + 0.5
            if edge:
                d = stadium_distance(px, py, 32, 16, 24, 5)
                shade = 0.8 - 0.5 * abs(py - 16) / 5
            else:
                outer = stadium_distance(px, py, 32, 16, 18, 14)
                inner = stadium_distance(px, py, 32, 16, 18, 7)
                d = max(outer, -inner)
                # Lit from the top: the tube is brighter along its upper half.
                shade = 0.9 - 0.6 * min(max((-d) / 3.5, 0.0), 1.0) * (0.5 + 0.5 * (py - 16) / 16)
            row += steel(shade, 0.5 - d)
        rows.append(row)
    return width, height, rows


def rope():
    width, height = 64, 16
    rows = []
    for y in range(height):
        row = []
        for x in range(width):
            px, py = x + 0.5, y + 0.5
            # Diagonal strands, three per copy; darker in the grooves between them.
            phase = ((px + (py - 8) * 1.6) / (width / 3.0)) % 1.0
            groove = abs(phase - 0.5) * 2.0
            across = 1.0 - abs(py - 8) / 7.0
            coverage = min(max((7.0 - abs(py - 8)) + 0.5, 0.0), 1.0)
            light = 0.35 + 0.45 * (1.0 - groove ** 2) * (0.4 + 0.6 * across)
            row += [int(255 * min(1.0, light * 1.25)), int(255 * light), int(255 * light * 0.55),
                    int(round(255 * coverage))]
        rows.append(row)
    return width, height, rows


DIGITS = {"1": ("..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."),
          "2": (".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"),
          "x": (".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#")}


def rounded_rect_distance(px, py, cx, cy, half, r):
    """Signed distance to a square with rounded corners, negative inside."""
    qx, qy = abs(px - cx) - (half - r), abs(py - cy) - (half - r)
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def density(scale):
    size = 48 * scale
    text = f"{scale}x"
    fill = (62, 92, 170) if scale == 1 else (38, 140, 104)
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = (x + 0.5) / scale, (y + 0.5) / scale  # logical pixels
            d = rounded_rect_distance(px, py, 24, 24, 23, 8) * scale
            color = fill
            # Two glyphs of 5 x 7 cells, 3 logical pixels a cell.
            column, line = (px - 7.5) / 3, (py - 13.5) / 3
            if 0 <= line < 7 and 0 <= column < 11 and int(column) != 5:
                glyph = DIGITS[text[0 if column < 5 else 1]]
                if glyph[int(line)][int(column) % 6] == "#":
                    color = (255, 255, 255)
            row += [*color, int(round(255 * min(max(0.5 - d, 0.0), 1.0)))]
        rows.append(row)
    return size, size, rows


def frame(scale):
    size = 32 * scale
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = (x + 0.5) / scale, (y + 0.5) / scale  # logical pixels

            def inside(half, r):
                d = rounded_rect_distance(px, py, 16, 16, half, r) * scale
                return min(max(0.5 - d, 0.0), 1.0)

            # Lit from above: the frame's outer edge and the plate's inner one differ.
            depth = min(px, py, 32 - px, 32 - py) / 8
            color = [214 - 70 * depth, 170 - 62 * depth, 92 - 40 * depth]
            for cx in (5.5, 26.5):
                for cy in (5.5, 26.5):
                    d = (math.hypot(px - cx, py - cy) - 2.2) * scale
                    t = min(max(0.5 - d, 0.0), 1.0)
                    shine = 40 if px + py < cx + cy else 0
                    color = [c + (v + shine - c) * t for c, v in zip(color, (96, 70, 34))]
            plate = inside(8, 3)
            color = [c + (v - c) * plate for c, v in zip(color, (38, 42, 54))]
            row += [*(int(round(min(max(c, 0), 255))) for c in color), int(round(255 * inside(15.5, 7)))]
        rows.append(row)
    return size, size, rows


def portrait():
    size = 96
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = x + 0.5, y + 0.5
            color = [70 + 50 * py / size, 128 + 40 * py / size, 168 + 30 * py / size]
            shoulders = (math.hypot((px - 48) / 1.25, py - 98) - 28)
            neck = max(abs(px - 48) - 8, abs(py - 62) - 12)
            hair = math.hypot(px - 48, (py - 36) / 1.05) - 22
            face = math.hypot(px - 48, (py - 43) / 1.15) - 17
            for d, over in ((hair, (74, 48, 40)), (neck, (214, 160, 126)), (shoulders, (232, 176, 74)),
                            (face, (240, 188, 152))):
                t = min(max(0.5 - d, 0.0), 1.0)
                color = [c + (v - c) * t for c, v in zip(color, over)]
            row += [*(int(round(c)) for c in color), 255]
        rows.append(row)
    return size, size, rows


def quilt(scale):
    size = 32 * scale
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = (x + 0.5) / scale, (y + 0.5) / scale  # logical pixels
            edge = min(px, py, 32 - px, 32 - py)  # how far inside the band
            color = [36, 74, 92] if edge < 8 else [24, 32, 44]

            def paint(distance, over):
                t = min(max(0.5 - distance * scale, 0.0), 1.0)
                return [c + (v - c) * t for c, v in zip(color, over)]

            color = paint(max(0.0 - edge, edge - 1), (222, 196, 140))
            color = paint(max(7 - edge, edge - 8), (222, 196, 140))
            for cx, cy in ((16, 4), (16, 28), (4, 16), (28, 16)):
                color = paint((abs(px - cx) + abs(py - cy) - 3) / math.sqrt(2), (236, 122, 92))
            for cx in (4, 28):
                for cy in (4, 28):
                    color = paint(math.hypot(px - cx, py - cy) - 2, (222, 196, 140))
            color = paint(math.hypot(px - 16, py - 16) - 1.5, (92, 120, 140))
            row += [*(int(round(c)) for c in color), 255]
        rows.append(row)
    return size, size, rows


if __name__ == "__main__":
    out = Path(__file__).resolve().parent.parent / "assets" / "images"
    write_png(out / "pixels-4x2.png", 4, 2, pixels_4x2())
    size, rows = icon_128()
    write_png(out / "icon-128.png", size, size, rows)
    for name, image in (("chain-link.png", chain_link(False)), ("chain-link-edge.png", chain_link(True)),
                        ("rope.png", rope()), ("density.png", density(1)), ("density@2x.png", density(2)),
                        ("frame.png", frame(1)), ("frame@2x.png", frame(2)),
                        ("portrait.png", portrait()),
                        ("quilt.png", quilt(1)), ("quilt@2x.png", quilt(2))):
        write_png(out / name, *image)
