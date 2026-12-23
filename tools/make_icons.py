#!/usr/bin/env python3
"""Turns the SVG icons in tools/icons/ into src/icons.c.

Each icon becomes an 8-bit alpha mask (the UI picks the colour). Plain Python, no packages:
it reads <path> and <rect> elements, flattens their curves and fills or strokes them with smoothing.
Handles the path commands these icons use (M L H V C S A Z, either case); not a general SVG reader.

Most icons are Google's Material Icons, Apache License 2.0 (see tools/icons/LICENSE.txt).
print.svg and nfc.svg are the outline icons from the 480 home mockup.

Run from anywhere:  python3 tools/make_icons.py
"""
import math
import re
from pathlib import Path

SAMPLES = 4    # supersampling per axis, for smooth edges
CURVE_STEPS = 16

ROOT = Path(__file__).resolve().parent.parent
# Each icon is drawn once per screen scale a board has, so the panel never stretches one:
# stretched bitmaps come out soft and stepped. Suffix in the code: pixels per unit.
SCALES = {"": 1.0, "_x133": 4 / 3}  # 320x240, and 480x320 (boards/README.md)

# name in the code: (file in tools/icons, size in units, square)
ICONS = {
    "icon_thumb_up": ("thumb_up.svg", 84),
    "icon_thumb_down": ("thumb_down.svg", 84),
    "icon_wrench": ("build.svg", 14),
    "icon_spool": ("spool.svg", 20),
}

# Native 480x272 mockup pixels. One size only: this UI is not stretched.
ICONS_NATIVE = {
    "icon_warn": ("warning.svg", 32),
    "icon_power": ("power.svg", 28),
    "icon_wifi_off": ("wifi_off.svg", 28),
    "icon_sliders": ("sliders.svg", 28),
    "icon_hold": ("hold.svg", 18),
    "icon_play": ("play.svg", 16),
    "icon_pause": ("pause.svg", 16),
    "icon_thumb_up_sm": ("thumb_up.svg", 24),
    "icon_thumb_down_sm": ("thumb_down.svg", 24),
    "icon_print": ("print.svg", 32),
    "icon_nfc": ("nfc.svg", 32),
}

TOKEN = re.compile(r"[MmLlHhVvCcSsAaZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")
ARGS = {"M": 2, "L": 2, "H": 1, "V": 1, "C": 6, "S": 4, "A": 7, "Z": 0}


def cubic(p0, p1, p2, p3):
    for i in range(1, CURVE_STEPS + 1):
        t = i / CURVE_STEPS
        u = 1 - t
        yield tuple(u**3 * a + 3 * u * u * t * b + 3 * u * t * t * c + t**3 * d
                    for a, b, c, d in zip(p0, p1, p2, p3))


def arc_points(p0, rx, ry, phi_deg, large, sweep, p1):
    """SVG elliptical arc as a polyline, endpoint parameterization (SVG spec F.6.5)."""
    x1, y1 = p0
    x2, y2 = p1
    if rx == 0 or ry == 0 or (x1 == x2 and y1 == y2):
        return [p1]
    rx, ry = abs(rx), abs(ry)
    phi = math.radians(phi_deg % 360.0)
    cos_phi, sin_phi = math.cos(phi), math.sin(phi)
    dx, dy = (x1 - x2) / 2.0, (y1 - y2) / 2.0
    x1p = cos_phi * dx + sin_phi * dy
    y1p = -sin_phi * dx + cos_phi * dy
    lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry)
    if lam > 1:
        s = math.sqrt(lam)
        rx, ry = rx * s, ry * s
    rx2, ry2 = rx * rx, ry * ry
    num = rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p
    den = rx2 * y1p * y1p + ry2 * x1p * x1p
    coef = math.sqrt(max(0.0, num / den)) if den else 0.0
    if bool(large) == bool(sweep):
        coef = -coef
    cxp = coef * (rx * y1p) / ry
    cyp = coef * -(ry * x1p) / rx
    cx = cos_phi * cxp - sin_phi * cyp + (x1 + x2) / 2.0
    cy = sin_phi * cxp + cos_phi * cyp + (y1 + y2) / 2.0

    def angle(ux, uy, vx, vy):
        n = math.hypot(ux, uy) * math.hypot(vx, vy)
        if n == 0:
            return 0.0
        c = max(-1.0, min(1.0, (ux * vx + uy * vy) / n))
        a = math.acos(c)
        return -a if ux * vy - uy * vx < 0 else a

    theta1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry)
    dtheta = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry)
    if not sweep and dtheta > 0:
        dtheta -= 2 * math.pi
    elif sweep and dtheta < 0:
        dtheta += 2 * math.pi
    steps = max(8, int(abs(dtheta) / (math.pi / 16)))
    pts = []
    for i in range(1, steps + 1):
        t = theta1 + dtheta * i / steps
        x = rx * math.cos(t)
        y = ry * math.sin(t)
        pts.append((cos_phi * x - sin_phi * y + cx, sin_phi * x + cos_phi * y + cy))
    pts[-1] = p1
    return pts


def flatten(d):
    """SVG path data -> list of (points, closed)."""
    tokens = TOKEN.findall(d)
    polys, poly = [], []
    closed = False
    pos = start = (0.0, 0.0)
    prev_ctrl = None
    cmd = None
    i = 0
    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
        elif cmd in ("M", "m"):  # further pairs after a move are lines
            cmd = "L" if cmd == "M" else "l"
        up = cmd.upper()
        rel = cmd.islower()
        n = ARGS[up]
        a = [float(t) for t in tokens[i:i + n]]
        i += n
        ox, oy = pos if rel else (0.0, 0.0)
        ctrl = None
        if up == "M":
            if poly:
                polys.append((poly, closed))
            pos = start = (a[0] + ox, a[1] + oy)
            poly = [pos]
            closed = False
        elif up == "L":
            pos = (a[0] + ox, a[1] + oy)
            poly.append(pos)
        elif up == "H":
            pos = (a[0] + ox, pos[1])
            poly.append(pos)
        elif up == "V":
            pos = (pos[0], a[0] + oy)
            poly.append(pos)
        elif up in ("C", "S"):
            if up == "C":
                c1 = (a[0] + ox, a[1] + oy)
                a = a[2:]
            else:  # smooth: first control point mirrors the previous one
                c1 = (2 * pos[0] - prev_ctrl[0], 2 * pos[1] - prev_ctrl[1]) if prev_ctrl else pos
            c2 = (a[0] + ox, a[1] + oy)
            end = (a[2] + ox, a[3] + oy)
            poly.extend(cubic(pos, c1, c2, end))
            pos, ctrl = end, c2
        elif up == "A":
            rx, ry, rot, large, sweep, x, y = a
            end = (x + ox, y + oy)
            poly.extend(arc_points(pos, rx, ry, rot, large, sweep, end))
            pos = end
        elif up == "Z":
            closed = True
            if poly:
                polys.append((poly, True))
            poly = []
            pos = start
            closed = False
        prev_ctrl = ctrl
    if poly:
        polys.append((poly, closed))
    return polys


def rounded_rect(x, y, w, h, rx):
    """Closed polygon for a rect, with quarter-circle corners when rx is set."""
    rx = max(0.0, min(rx, w / 2.0, h / 2.0))
    if rx == 0:
        return [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]
    pts = [(x + rx, y), (x + w - rx, y)]
    pts += arc_points((x + w - rx, y), rx, rx, 0, 0, 1, (x + w, y + rx))
    pts += [(x + w, y + h - rx)]
    pts += arc_points((x + w, y + h - rx), rx, rx, 0, 0, 1, (x + w - rx, y + h))
    pts += [(x + rx, y + h)]
    pts += arc_points((x + rx, y + h), rx, rx, 0, 0, 1, (x, y + h - rx))
    pts += [(x, y + rx)]
    pts += arc_points((x, y + rx), rx, rx, 0, 0, 1, (x + rx, y))
    return pts


def attr(tag, name, default=None):
    m = re.search(rf'\b{name}="([^"]+)"', tag)
    return m.group(1) if m else default


def read_svg(path):
    """Returns (viewbox size, polygons, stroke width or None) for a square icon."""
    text = path.read_text()
    box = [float(v) for v in re.search(r'viewBox="([^"]+)"', text).group(1).split()]
    svg = re.search(r"<svg\b[^>]*>", text).group(0)
    stroke = None
    if attr(svg, "fill") == "none" and attr(svg, "stroke"):
        stroke = float(attr(svg, "stroke-width", "1"))
    polys = []
    for tag in re.findall(r"<path\b[^>]*>", text):
        if 'fill="none"' in tag and stroke is None:
            continue
        polys += flatten(re.search(r'\bd="([^"]+)"', tag).group(1))
    for tag in re.findall(r"<rect\b[^>]*>", text):
        x = float(attr(tag, "x", "0"))
        y = float(attr(tag, "y", "0"))
        w = float(attr(tag, "width", "0"))
        h = float(attr(tag, "height", "0"))
        rx = float(attr(tag, "rx", attr(tag, "ry", "0")))
        polys.append((rounded_rect(x, y, w, h, rx), True))
    return box[2], polys, stroke


def rasterise(view, polys, SIZE):
    """Non-zero fill, one scanline per sample row."""
    scale = SIZE / view
    edges = []
    for poly, _closed in polys:
        pts = [(x * scale, y * scale) for x, y in poly]
        for (x0, y0), (x1, y1) in zip(pts, pts[1:] + pts[:1]):
            if y0 != y1:
                edges.append((x0, y0, x1, y1))

    rows = []
    for py in range(SIZE):
        hits = [0] * SIZE
        for sy in range(SAMPLES):
            y = py + (sy + 0.5) / SAMPLES
            crossings = sorted(
                (x0 + (y - y0) * (x1 - x0) / (y1 - y0), 1 if y1 > y0 else -1)
                for x0, y0, x1, y1 in edges
                if min(y0, y1) <= y < max(y0, y1)
            )
            for px in range(SIZE):
                for sx in range(SAMPLES):
                    x = px + (sx + 0.5) / SAMPLES
                    winding = sum(w for cx, w in crossings if cx <= x)
                    hits[px] += winding != 0
        rows.append([round(255 * h / SAMPLES**2) for h in hits])
    return rows


def dist_point_seg(px, py, x0, y0, x1, y1):
    dx, dy = x1 - x0, y1 - y0
    length2 = dx * dx + dy * dy
    if length2 == 0:
        return math.hypot(px - x0, py - y0)
    t = max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy) / length2))
    return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy))


def rasterise_stroke(view, polys, SIZE, stroke_width):
    """Round-capped stroke: a sample is ink when it is within half the stroke of any segment."""
    scale = SIZE / view
    radius = stroke_width * scale / 2.0
    segs = []
    for poly, closed in polys:
        pts = [(x * scale, y * scale) for x, y in poly]
        pairs = list(zip(pts, pts[1:] + (pts[:1] if closed else [])))
        segs.extend(pairs)

    rows = []
    for py in range(SIZE):
        hits = [0] * SIZE
        for sy in range(SAMPLES):
            y = py + (sy + 0.5) / SAMPLES
            for px in range(SIZE):
                for sx in range(SAMPLES):
                    x = px + (sx + 0.5) / SAMPLES
                    if any(dist_point_seg(x, y, x0, y0, x1, y1) <= radius
                           for (x0, y0), (x1, y1) in segs):
                        hits[px] += 1
        rows.append([round(255 * h / SAMPLES**2) for h in hits])
    return rows


def c_array(name, rows):
    SIZE = len(rows)
    body = ",\n".join("  " + ", ".join(f"0x{v:02x}" for v in row) for row in rows)
    return (
        f"static const uint8_t {name}_map[] = {{\n{body}\n}};\n\n"
        f"const lv_image_dsc_t {name} = {{\n"
        f"  .header = {{.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, "
        f".w = {SIZE}, .h = {SIZE}, .stride = {SIZE}}},\n"
        f"  .data_size = sizeof({name}_map),\n"
        f"  .data = {name}_map,\n"
        f"}};\n"
    )


def main():
    parts = [
        "// Generated by tools/make_icons.py from tools/icons/*.svg. Do not edit.\n"
        "// Icons: Google Material Icons (thumb_up, thumb_down, build, warning, power, wifi_off,\n"
        "// tune, pan_tool, play_arrow, pause), Apache License 2.0, see tools/icons/LICENSE.txt.\n"
        "// Modified: the SVG paths are rasterised into 8-bit alpha masks.\n"
        "// spool: drawn for this project. print and nfc: outline icons from the 480 home mockup.\n"
        '#include "icons.h"\n'
    ]
    for name, (file, size) in ICONS.items():
        view, polys, stroke = read_svg(ROOT / "tools" / "icons" / file)
        for suffix, scale in SCALES.items():
            px = round(size * scale)
            rows = rasterise_stroke(view, polys, px, stroke) if stroke else rasterise(view, polys, px)
            parts.append(c_array(name + suffix, rows))
    for name, (file, size) in ICONS_NATIVE.items():
        view, polys, stroke = read_svg(ROOT / "tools" / "icons" / file)
        rows = rasterise_stroke(view, polys, size, stroke) if stroke else rasterise(view, polys, size)
        parts.append(c_array(name, rows))
    out = ROOT / "src" / "icons.c"
    out.write_text("\n".join(parts))
    print(f"wrote {out}")


if __name__ == "__main__":
    main()
