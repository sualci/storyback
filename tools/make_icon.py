#!/usr/bin/env python3
"""Draws the StoryBack launcher icon: an open book with a curved arrow turning
back above it ("back to the story so far"), as thin outlines like the
firmware's own icons (line width: STROKE). Pure Python, no dependencies.

Outputs (paths relative to the repository root):
  assets/launcher/storyback.bmp     normal icon, 94 px  (black glyph on white)
  assets/launcher/storyback_f.bmp   focused icon, 94 px (white glyph on a black disc)
  assets/launcher/preview.png       2x preview of every size, for humans
  src/ui/inkview/storyback_icons.h  every size as C arrays (embedded in the app)
  docs/images/logo.png              README logo, 256 px (focused style, transparent corners)

Format: 8-bit indexed BMP with a 16-level grey palette, square, in each size
of the firmware's own app icons (desktop_app_* in the SDK themes): 66 (758x1024),
74 (825x1200), 94 (300 dpi: Verse Pro, Verse Pro Color), 110 (1264x1680) and
122 (1872x1404). One binary runs on every model, so the app measures an app
icon of the current theme and installs the size that matches it: with another
size the launcher puts the app name lower or higher than the other apps' names.
As in those icons, the focused one is a black disc filling the whole icon, and
the drawing has the same size and place in both.

Usage: python3 tools/make_icon.py
"""
import math
import os
import struct
import zlib

SIZES = (66, 74, 94, 110, 122)  # icon sizes in pixels, one per theme resolution
BASE_SIZE = 94  # the design size (and the fallback in the app); others are scaled
LOGO_SIZE = 256  # README logo (docs/images/logo.png), shown at half size for sharp HiDPI
GLYPH_W = 106   # width of the space the glyph coordinates below are drawn in
SS = 4  # supersampling per axis (anti-aliasing)
LEVELS = 16
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


# ---------- geometry ----------

def bezier(p0, c, p1, n=24):
    return [((1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * c[0] + t * t * p1[0],
             (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * c[1] + t * t * p1[1])
            for t in (i / n for i in range(n + 1))]


def mirror(poly):
    return [(GLYPH_W - x, y) for x, y in reversed(poly)]


# Line-art style, like the firmware's own launcher icons: only outlines.
STROKE = 3.0    # line width in pixels of the 94 px icon
DISC_PAD = 4.0  # 94 px icon: white space between the glyph and the edge of the focused disc

# Open book: two pages with arched top edges, slightly apart at the spine.
LEFT_PAGE = (bezier((51, 80), (30, 66), (11, 72)) + [(11, 106)] +
             bezier((11, 106), (30, 100), (51, 113)))


def text_lines():
    """Two 'lines of text' per page, following the page curve."""
    lines = []
    for k in (1, 2):
        top = [(x, y + 10.0 * k) for x, y in bezier((51, 80), (30, 66), (11, 72), 20)]
        line = [(x, y) for x, y in top if 18 <= x <= 44]
        lines += [line, mirror(line)]
    return lines


def with_bbox(points, closed):
    xs, ys = [p[0] for p in points], [p[1] for p in points]
    return points, closed, (min(xs), min(ys), max(xs), max(ys))


def back_arrow():
    """Half circle over the book, running from right to left over the top
    (anticlockwise, "going back"), with the arrowhead pointing down at its
    left end."""
    cx, cy, r, n = 53.0, 56.0, 24.0, 48
    arc = [(cx + r * math.cos(math.pi * i / n), cy - r * math.sin(math.pi * i / n))
           for i in range(n + 1)]
    head = [(cx - r - 9, cy - 9), (cx - r, cy + 1), (cx - r + 9, cy - 9)]
    return [arc, head]


# (points, closed, bounding box) of every stroke of the glyph.
STROKES = ([with_bbox(LEFT_PAGE, True), with_bbox(mirror(LEFT_PAGE), True)] +
           [with_bbox(l, False) for l in text_lines()] +
           [with_bbox(l, False) for l in back_arrow()])


def near_segment(x, y, ax, ay, bx, by, r):
    dx, dy = bx - ax, by - ay
    t = 0.0 if dx == dy == 0 else max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
    ex, ey = ax + t * dx - x, ay + t * dy - y
    return ex * ex + ey * ey <= r * r


def near_stroke(stroke, x, y, r):
    points, closed, (x0, y0, x1, y1) = stroke
    if x < x0 - r or x > x1 + r or y < y0 - r or y > y1 + r:
        return False
    pairs = zip(points, points[1:] + points[:1] if closed else points[1:])
    return any(near_segment(x, y, a[0], a[1], b[0], b[1], r) for a, b in pairs)


def glyph_is_black(x, y, half):
    """Outlines of width 2*half (round ends and joins): the book and the arrow,
    which do not touch."""
    return any(near_stroke(s, x, y, half) for s in STROKES)


# ---------- rendering ----------
# Every size is the 94 px design scaled: line width, disc padding and glyph.

def glyph_fit(size):
    """Centre of the glyph and the scale at which it (lines included) fits in
    the focused disc of an icon `size` px wide. Both icons use that scale and
    centre, so the drawing has the same size and place with and without focus."""
    k = size / BASE_SIZE
    points = [p for s in STROKES for p in s[0]]
    xs, ys = [p[0] for p in points], [p[1] for p in points]
    gcx, gcy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    reach = max(math.hypot(x - gcx, y - gcy) for x, y in points)
    return gcx, gcy, (size / 2 - (DISC_PAD + STROKE / 2) * k) / reach


def render(size, focused):
    """Grey levels 0 (black) .. LEVELS-1 (white), row-major, top row first.
    Focused: a white glyph on a black disc that fills the whole icon."""
    c = size / 2
    gcx, gcy, scale = glyph_fit(size)
    half = STROKE * size / BASE_SIZE / 2 / scale  # line width, in glyph units
    out = []
    for py in range(size):
        row = []
        for px in range(size):
            white = 0
            for sy in range(SS):
                for sx in range(SS):
                    x = px + (sx + 0.5) / SS
                    y = py + (sy + 0.5) / SS
                    ink = glyph_is_black(gcx + (x - c) / scale, gcy + (y - c) / scale, half)
                    if focused:
                        is_white = ink or (x - c) ** 2 + (y - c) ** 2 > c * c
                    else:
                        is_white = not ink
                    white += is_white
            row.append(round(white / (SS * SS) * (LEVELS - 1)))
        out.append(row)
    return out


def render_logo(size):
    """The focused icon for the README: white glyph on a black disc, with a
    transparent background (grey + alpha rows), so it reads on light and dark
    pages alike."""
    c = size / 2
    gcx, gcy, scale = glyph_fit(size)
    half = STROKE * size / BASE_SIZE / 2 / scale
    out = []
    for py in range(size):
        row = []
        for px in range(size):
            disc = white = 0
            for sy in range(SS):
                for sx in range(SS):
                    x = px + (sx + 0.5) / SS
                    y = py + (sy + 0.5) / SS
                    if (x - c) ** 2 + (y - c) ** 2 > c * c:
                        continue
                    disc += 1
                    white += glyph_is_black(gcx + (x - c) / scale, gcy + (y - c) / scale, half)
            row += [round(white * 255 / disc) if disc else 0, round(disc * 255 / (SS * SS))]
        out.append(row)
    return out


def bmp_bytes(img):
    h, w = len(img), len(img[0])
    stride = (w + 3) & ~3
    palette = b"".join(bytes((v, v, v, 0)) for v in (round(i * 255 / (LEVELS - 1)) for i in range(LEVELS)))
    pixels = b"".join(bytes(row) + b"\0" * (stride - w) for row in reversed(img))  # bottom-up
    offset = 14 + 40 + len(palette)
    header = struct.pack("<2sIHHI", b"BM", offset + len(pixels), 0, 0, offset)
    info = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 8, 0, len(pixels), 2835, 2835, LEVELS, LEVELS)
    return header + info + palette + pixels


def png_bytes(rows, alpha=False):
    """8-bit grey PNG; with alpha, each row alternates grey and alpha values."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    h, w = len(rows), len(rows[0]) // (2 if alpha else 1)
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 4 if alpha else 0, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def preview(pairs, zoom=2, gap=16):
    """Every size side by side, normal icons above and focused ones below,
    bottom-aligned on a light grey background."""
    tallest = max(len(n) for n, _ in pairs)
    rows = []
    for which in (0, 1):
        for y in range(tallest * zoom):
            row = []
            for pair in pairs:
                img = pair[which]
                top = (tallest - len(img)) * zoom
                row += [235] * gap
                for x in range(len(img) * zoom):
                    inside = y >= top
                    row.append(round(img[(y - top) // zoom][x // zoom] * 255 / (LEVELS - 1)) if inside else 235)
            rows.append(row + [235] * gap)
        rows += [[235] * len(rows[-1]) for _ in range(gap)]
    return png_bytes(rows)


def c_array(name, data):
    lines = [", ".join("0x%02x" % b for b in data[i:i + 16]) for i in range(0, len(data), 16)]
    return "static const unsigned char %s[%d] = {\n    %s\n};\n" % (name, len(data), ",\n    ".join(lines))


def c_header(bmps):
    out = ["/* Generated by tools/make_icon.py - do not edit. Launcher icons (8-bit grey\n"
           " * BMP), one pair per size of the firmware's own app icons; the app writes the\n"
           " * pair matching the current theme to /mnt/ext1/applications/icons/. */\n"
           "#ifndef STORYBACK_ICONS_H\n#define STORYBACK_ICONS_H\n\n#include <stddef.h>\n\n"
           "typedef struct {\n    int size; /* width = height, in pixels */\n"
           "    const unsigned char *normal, *focused;\n    size_t normal_len, focused_len;\n"
           "} storyback_icon_set;\n\n"
           "#define STORYBACK_ICON_DEFAULT_SIZE %d /* when the theme size is unknown */\n\n" % BASE_SIZE]
    for size, (normal, focused) in bmps:
        out.append(c_array("storyback_icon_%d" % size, normal) + "\n")
        out.append(c_array("storyback_icon_%d_f" % size, focused) + "\n")
    out.append("static const storyback_icon_set storyback_icon_sets[] = {\n")
    for size, _ in bmps:
        out.append("    {%d, storyback_icon_%d, storyback_icon_%d_f, sizeof storyback_icon_%d,"
                   " sizeof storyback_icon_%d_f},\n" % (size, size, size, size, size))
    out.append("};\n\n#endif\n")
    return "".join(out)


# The in-app icons (header, pager and list arrows) are not drawn here: they come
# from the firmware theme at run time (GetResource in recap_screen.c).


def main():
    images = [(size, (render(size, False), render(size, True))) for size in SIZES]
    bmps = [(size, (bmp_bytes(n), bmp_bytes(f))) for size, (n, f) in images]
    base = dict(bmps)[BASE_SIZE]
    assets = os.path.join(ROOT, "assets", "launcher")
    os.makedirs(assets, exist_ok=True)
    for name, data in (("storyback.bmp", base[0]), ("storyback_f.bmp", base[1]),
                       ("preview.png", preview([pair for _, pair in images]))):
        with open(os.path.join(assets, name), "wb") as f:
            f.write(data)
    with open(os.path.join(ROOT, "src", "ui", "inkview", "storyback_icons.h"), "w", newline="\n") as f:
        f.write(c_header(bmps))
    images_dir = os.path.join(ROOT, "docs", "images")
    os.makedirs(images_dir, exist_ok=True)
    with open(os.path.join(images_dir, "logo.png"), "wb") as f:
        f.write(png_bytes(render_logo(LOGO_SIZE), alpha=True))
    print("icons: sizes %s, %d bytes -> assets/launcher/, src/ui/inkview/storyback_icons.h,"
          " docs/images/logo.png"
          % (", ".join(str(s) for s in SIZES), sum(len(n) + len(f) for _, (n, f) in bmps)))


if __name__ == "__main__":
    main()
