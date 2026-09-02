#!/usr/bin/env python3
"""Generates the Sequence Editor app icon (AppIcon.png -> AppIcon.icns).

Stdlib only, same rule as server.py: no pip install, no design tool in the
loop. Run it only when the icon should change; the resulting AppIcon.icns is
committed so installing never depends on this script:

    python3 make_icon.py && \\
      mkdir -p /tmp/i.iconset && \\
      for s in 16 32 64 128 256 512; do
        sips -z $s $s AppIcon.png --out /tmp/i.iconset/icon_${s}x${s}.png
      done && iconutil -c icns /tmp/i.iconset -o AppIcon.icns

(install.sh does exactly this for you if AppIcon.icns is missing.)

The mark is five slices in a row with a light travelling across them and
decaying behind it -- the plugin's Echoes envelope, drawn.
"""
import math
import struct
import zlib

SIZE = 1024

BG_TOP = (0x1B, 0x1E, 0x26)
BG_BOTTOM = (0x0E, 0x10, 0x15)
BAR_OFF = (0x33, 0x3A, 0x47)
BAR_ON = (0x6E, 0xE7, 0xFF)

BAR_COUNT = 5
BAR_W = 108.0
BAR_GAP = 52.0
BAR_H = 430.0
BAR_RADIUS = 26.0
CORNER_RADIUS = 190.0

# Brightness per bar: the head is full, the tail decays -- Echoes.
BAR_LEVEL = [1.0, 0.55, 0.28, 0.12, 0.05]


def rounded_rect_coverage(px, py, cx, cy, half_w, half_h, radius):
    """Analytic anti-aliased coverage of a rounded rectangle at a pixel
    centre. Cheaper and cleaner than supersampling, and exact enough at
    1024px that the downscaled 16px icon still reads."""
    radius = min(radius, half_w, half_h)
    dx = abs(px - cx) - (half_w - radius)
    dy = abs(py - cy) - (half_h - radius)
    dx = max(dx, 0.0)
    dy = max(dy, 0.0)
    dist = math.hypot(dx, dy) - radius
    # dist < -0.5 fully inside, > 0.5 fully outside, linear across the edge.
    return min(max(0.5 - dist, 0.0), 1.0)


def blend(dst, src, alpha):
    return tuple(int(round(d + (s - d) * alpha)) for d, s in zip(dst, src))


def build_pixels():
    total_w = BAR_COUNT * BAR_W + (BAR_COUNT - 1) * BAR_GAP
    first_cx = (SIZE - total_w) / 2.0 + BAR_W / 2.0
    bar_cy = SIZE / 2.0
    centre = SIZE / 2.0

    rows = []
    for y in range(SIZE):
        py = y + 0.5
        # Vertical gradient background, so the flat colour doesn't look dead
        # at large sizes.
        t = y / (SIZE - 1)
        bg = tuple(int(round(a + (b - a) * t)) for a, b in zip(BG_TOP, BG_BOTTOM))

        row = bytearray()
        row.append(0)  # PNG filter type 0 (None) for this scanline
        for x in range(SIZE):
            px = x + 0.5

            bg_a = rounded_rect_coverage(px, py, centre, centre, centre, centre, CORNER_RADIUS)
            if bg_a <= 0.0:
                row.extend((0, 0, 0, 0))
                continue

            colour = bg
            for i in range(BAR_COUNT):
                cx = first_cx + i * (BAR_W + BAR_GAP)
                # Cheap reject: most pixels are nowhere near this bar.
                if abs(px - cx) > BAR_W / 2.0 + 1.0 or abs(py - bar_cy) > BAR_H / 2.0 + 1.0:
                    continue
                a = rounded_rect_coverage(px, py, cx, bar_cy, BAR_W / 2.0, BAR_H / 2.0, BAR_RADIUS)
                if a <= 0.0:
                    continue
                level = BAR_LEVEL[i]
                bar_colour = blend(BAR_OFF, BAR_ON, level)
                colour = blend(colour, bar_colour, a)

            row.extend((colour[0], colour[1], colour[2], int(round(bg_a * 255))))
        rows.append(bytes(row))
    return b"".join(rows)


def chunk(tag, data):
    return (
        struct.pack(">I", len(data))
        + tag
        + data
        + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    )


def write_png(path, raw):
    ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)  # 8-bit RGBA
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", ihdr))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))


if __name__ == "__main__":
    import os

    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "AppIcon.png")
    write_png(out, build_pixels())
    print("wrote", out)
