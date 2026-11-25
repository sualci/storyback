#!/usr/bin/env python3
"""Draws the StoryBack launcher icon: an open book with a map pin standing on
it ("where you are in the story"), as thin outlines like the firmware's own
icons (line width: STROKE). Pure Python, no dependencies.

Outputs (paths relative to the repository root):
  assets/launcher/storyback.bmp     normal icon   (black glyph on white)
  assets/launcher/storyback_f.bmp   focused icon  (white glyph on a black disc)
  assets/launcher/preview.png       3x preview of both, for humans
  src/ui/inkview/storyback_icons.h  both BMPs as C arrays (embedded in the app)

Format expected by the PocketBook launcher (same as nikljuel/better-stats):
106x128 px, 8-bit indexed BMP with a 16-level grey palette.

Usage: python3 tools/make_icon.py
"""
import math
import os
import struct
import zlib

W, H = 106, 128
SS = 4  # supersampling per axis (anti-aliasing)
LEVELS = 16
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


# ---------- geometry ----------

def bezier(p0, c, p1, n=24):
    return [((1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * c[0] + t * t * p1[0],
             (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * c[1] + t * t * p1[1])
            for t in (i / n for i in range(n + 1))]


def inside_poly(poly, x, y):
    inside = False
    j = len(poly) - 1
    for i in range(len(poly)):
        xi, yi = poly[i]
        xj, yj = poly[j]
        if (yi > y) != (yj > y) and x < (xj - xi) * (y - yi) / (yj - yi) + xi:
            inside = not inside
        j = i
    return inside


def mirror(poly):
    return [(W - x, y) for x, y in reversed(poly)]


# Line-art style, like the firmware's own launcher icons: only outlines.
STROKE = 3.0  # line width in pixels of the final icon
GAP = 2.5     # white space kept between the pin and the book lines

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


# (points, closed, bounding box) of every book stroke.
BOOK = ([with_bbox(LEFT_PAGE, True), with_bbox(mirror(LEFT_PAGE), True)] +
        [with_bbox(l, False) for l in text_lines()])

# Map pin: a circle head plus a cone down to the tip, which rests on the spine.
PIN_C, PIN_R, PIN_TIP, HOLE_R = (53.0, 38.0), 22.0, (53.0, 88.0), 7.5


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


def pin_contains(x, y, grow=0.0):
    cx, cy = PIN_C
    r = PIN_R + grow
    if (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
        return True
    d = PIN_TIP[1] - cy
    a = math.asin(PIN_R / d)
    tip_y = PIN_TIP[1] + grow / math.sin(a)  # tip moved so the outline grows evenly
    # Tangent points of the cone on the (grown) head circle.
    dy = tip_y - cy
    b = math.asin(min(1.0, r / dy))
    tx = r * math.cos(b)
    ty = cy + r * math.sin(b)
    return inside_poly([(cx - tx, ty), (cx + tx, ty), (cx, tip_y)], x, y)


def glyph_is_black(x, y, half):
    """Outlines of width 2*half: the pin (head, cone and hole) in front of the
    book, whose lines stop a little before reaching the pin."""
    if pin_contains(x, y, half) and not pin_contains(x, y, -half):
        return True  # pin outline
    if abs(math.hypot(x - PIN_C[0], y - PIN_C[1]) - HOLE_R) <= half:
        return True  # hole
    if pin_contains(x, y, half + GAP):
        return False  # the pin hides what is behind it
    return any(near_stroke(s, x, y, half) for s in BOOK)


# ---------- rendering ----------

def render(focused):
    """Grey levels 0 (black) .. LEVELS-1 (white), row-major, top row first."""
    cx, cy, disc_r, scale = W / 2, H / 2, W / 2 - 1, 0.78
    out = []
    for py in range(H):
        row = []
        for px in range(W):
            white = 0
            for sy in range(SS):
                for sx in range(SS):
                    x = px + (sx + 0.5) / SS
                    y = py + (sy + 0.5) / SS
                    if focused:
                        # Same line width on screen although the glyph is smaller.
                        in_disc = (x - cx) ** 2 + (y - cy) ** 2 <= disc_r ** 2
                        gx, gy = cx + (x - cx) / scale, cy + (y - cy) / scale
                        is_white = in_disc and glyph_is_black(gx, gy, STROKE / 2 / scale) or not in_disc
                    else:
                        is_white = not glyph_is_black(x, y, STROKE / 2)
                    white += is_white
            row.append(round(white / (SS * SS) * (LEVELS - 1)))
        out.append(row)
    return out


def bmp_bytes(img):
    stride = (W + 3) & ~3
    palette = b"".join(bytes((v, v, v, 0)) for v in (round(i * 255 / (LEVELS - 1)) for i in range(LEVELS)))
    pixels = b"".join(bytes(row) + b"\0" * (stride - W) for row in reversed(img))  # bottom-up
    offset = 14 + 40 + len(palette)
    header = struct.pack("<2sIHHI", b"BM", offset + len(pixels), 0, 0, offset)
    info = struct.pack("<IiiHHIIiiII", 40, W, H, 1, 8, 0, len(pixels), 2835, 2835, LEVELS, LEVELS)
    return header + info + palette + pixels


def png_bytes(rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    h, w = len(rows), len(rows[0])
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def preview(images, zoom=3, gap=24):
    rows = []
    for y in range(H * zoom):
        row = []
        for i, img in enumerate(images):
            if i:
                row += [235] * gap
            row += [round(img[y // zoom][x // zoom] * 255 / (LEVELS - 1)) for x in range(W * zoom)]
        rows.append(row)
    return png_bytes(rows)


def c_array(name, data):
    lines = [", ".join("0x%02x" % b for b in data[i:i + 16]) for i in range(0, len(data), 16)]
    return "static const unsigned char %s[%d] = {\n    %s\n};\n" % (name, len(data), ",\n    ".join(lines))


# ---------- in-app button icons (same line style) ----------

UI_SIZE = 56       # px, square
UI_STROKE = 4.0    # px


def arc(cx, cy, r, a0, a1, n=40):
    """Points of a circle arc, angles in degrees, counter-clockwise, y up."""
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
             cy - r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def cubic(p0, c1, c2, p1, n=24):
    return [((1 - t) ** 3 * p0[0] + 3 * (1 - t) ** 2 * t * c1[0] + 3 * (1 - t) * t * t * c2[0] + t ** 3 * p1[0],
             (1 - t) ** 3 * p0[1] + 3 * (1 - t) ** 2 * t * c1[1] + 3 * (1 - t) * t * t * c2[1] + t ** 3 * p1[1])
            for t in (i / n for i in range(n + 1))]


def refresh_paths():
    """The usual "rotate clockwise" refresh glyph, drawn on a 24-unit grid and
    scaled to the icon: three quarters of a circle that ends in a short curve
    towards the top right, plus a square-cornered arrowhead there."""
    k = UI_SIZE / 24.0
    sc = lambda pts: [(x * k, y * k) for x, y in pts]
    ring = arc(12, 12, 9, 0, -270, 60)                     # east -> south -> west -> north
    tail = cubic((12, 3), (14.52, 3), (16.93, 4), (18.74, 5.74)) + [(21, 8)]
    head = [(21, 3), (21, 8), (16, 8)]
    return [sc(ring + tail), sc(head)]


UI_ICONS = {
    "home": [[(9, 27), (28, 10), (47, 27)], [(14, 23), (14, 46), (42, 46), (42, 23)],
             [(24, 46), (24, 34), (32, 34), (32, 46)]],
    "menu": [[(11, 17), (45, 17)], [(11, 28), (45, 28)], [(11, 39), (45, 39)]],
    "refresh": refresh_paths(),
    "back": [[(12, 28), (44, 28)], [(25, 15), (12, 28), (25, 41)]],
    "prev": [[(34, 12), (20, 28), (34, 44)]],
    "next": [[(22, 12), (36, 28), (22, 44)]],
}


def render_ui_icon(paths):
    """8-bit grey pixels (0 black .. 255 white), row-major, for an InkView ibitmap."""
    strokes = [with_bbox(p, False) for p in paths]
    half = UI_STROKE / 2
    out = bytearray()
    for py in range(UI_SIZE):
        for px in range(UI_SIZE):
            black = 0
            for sy in range(SS):
                for sx in range(SS):
                    x, y = px + (sx + 0.5) / SS, py + (sy + 0.5) / SS
                    black += any(near_stroke(s, x, y, half) for s in strokes)
            out.append(255 - round(black / (SS * SS) * 255))
    return bytes(out)


def write_ui_icons():
    icons = {name: render_ui_icon(paths) for name, paths in UI_ICONS.items()}
    body = "".join(c_array("storyback_ui_%s" % name, data) + "\n" for name, data in icons.items())
    header = ("/* Generated by tools/make_icon.py - do not edit. In-app button icons:\n"
              " * %dx%d, 8 bits per pixel (0 = black, 255 = white). */\n"
              "#ifndef STORYBACK_UI_ICONS_H\n#define STORYBACK_UI_ICONS_H\n\n"
              "#define STORYBACK_UI_ICON_SIZE %d\n\n%s#endif\n" % (UI_SIZE, UI_SIZE, UI_SIZE, body))
    with open(os.path.join(ROOT, "src", "ui", "inkview", "storyback_ui_icons.h"), "w", newline="\n") as f:
        f.write(header)
    rows = [[0] * 0 for _ in range(UI_SIZE * 2)]
    for data in icons.values():  # 2x preview strip
        for y in range(UI_SIZE * 2):
            rows[y] += [235] * 12 + [data[(y // 2) * UI_SIZE + x // 2] for x in range(UI_SIZE * 2)]
    with open(os.path.join(ROOT, "assets", "launcher", "ui_icons_preview.png"), "wb") as f:
        f.write(png_bytes(rows))


def main():
    os.makedirs(os.path.join(ROOT, "assets", "launcher"), exist_ok=True)
    write_ui_icons()
    normal, focused = render(False), render(True)
    normal_bmp, focused_bmp = bmp_bytes(normal), bmp_bytes(focused)
    assets = os.path.join(ROOT, "assets", "launcher")
    os.makedirs(assets, exist_ok=True)
    for name, data in (("storyback.bmp", normal_bmp), ("storyback_f.bmp", focused_bmp),
                       ("preview.png", preview([normal, focused]))):
        with open(os.path.join(assets, name), "wb") as f:
            f.write(data)
    header = ("/* Generated by tools/make_icon.py - do not edit. Launcher icons (106x128,\n"
              " * 8-bit grey BMP), written to /mnt/ext1/applications/icons/ at start-up. */\n"
              "#ifndef STORYBACK_ICONS_H\n#define STORYBACK_ICONS_H\n\n" +
              c_array("storyback_icon_bmp", normal_bmp) + "\n" +
              c_array("storyback_icon_focused_bmp", focused_bmp) + "\n#endif\n")
    with open(os.path.join(ROOT, "src", "ui", "inkview", "storyback_icons.h"), "w", newline="\n") as f:
        f.write(header)
    print("icons: %d + %d bytes -> assets/launcher/, src/ui/inkview/storyback_icons.h"
          % (len(normal_bmp), len(focused_bmp)))


if __name__ == "__main__":
    main()
