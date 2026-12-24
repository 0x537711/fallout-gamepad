#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Authoring helper: writes the glyph SVG sources under data/glyphs/src/.

The SVGs are the source of truth (hand-editable); this script is how they were drawn, kept so
the whole set can be restyled consistently. All art is original geometry (circles, rounded
rectangles, stroked polylines for the letters, no fonts, no vendor art, no logos) and CC0.

    tools/make_glyph_sources.py [--out data/glyphs/src]

Layout: src/<set>/<family>/<id>.svg with set = mono | coloured and family = xbox | playstation |
nintendo | deck | generic | common. Size classes (1x logical px, UX 6.1): sq 11x11 (viewBox 44),
wide 15x9 (viewBox 60x36), mark 7x7 (viewBox 28), icon 28x28 (viewBox 112; wheel wedge icons where
the game has no art of its own: line art in the ink colour, no body). Mono glyphs are white with alpha (tinted at
draw time); the 1 px dark rim is drawn by the overlay, not baked in.
"""
import argparse
import os

SIZES = {"sq": (44, 44), "wide": (60, 36), "mark": (28, 28), "icon": (112, 112)}

# ---- stroke letters in a unit box; (x, y, w, h) places them -------------------------------
LETTERS = {
    "A": "M0,1 L.5,0 L1,1 M.2,.68 H.8",
    "B": "M0,0 V1 H.65 L1,.82 V.68 L.65,.5 H0 M.65,.5 L.95,.32 V.18 L.65,0 H0",
    "X": "M0,0 L1,1 M1,0 L0,1",
    "Y": "M0,0 L.5,.5 L1,0 M.5,.5 V1",
    "L": "M0,0 V1 H1",
    "R": "M0,1 V0 H.7 L1,.2 V.35 L.7,.55 H0 M.55,.55 L1,1",
    "T": "M0,0 H1 M.5,0 V1",
    "Z": "M0,0 H1 L0,1 H1",
    "1": "M.1,.25 L.6,0 V1",
    "2": "M0,.22 L.3,0 H.7 L1,.22 V.4 L0,1 H1",
    "3": "M0,.1 L.3,0 H.7 L1,.18 V.35 L.7,.5 L1,.65 V.85 L.7,1 H.3 L0,.9 M.4,.5 H.7",
    "+": "M0,.5 H1 M.5,0 V1",
    "-": "M0,.5 H1",
}


def text(s, x, y, w, h, gap, paint, sw):
    """Stroked text: each char w x h, `gap` apart, centred in the box starting at x."""
    n = len(s)
    total = n * w + (n - 1) * gap
    out = []
    cx = x - total / 2
    for ch in s:
        d = LETTERS[ch]
        out.append(f'<path d="{scale_path(d, cx, y - h / 2, w, h)}" fill="none" stroke="{paint}" '
                   f'stroke-width="{sw}" stroke-linecap="round" stroke-linejoin="round"/>')
        cx += w + gap
    return "".join(out)


def pts_path(d, ox, oy, w, h):
    """d uses only M/L/H/V with unit coordinates; returns an absolute path scaled to the box."""
    import re

    toks = re.findall(r"[MLHV]|-?\d*\.?\d+", d)
    out = []
    cmd = None
    cur = [0.0, 0.0]
    i = 0
    while i < len(toks):
        t = toks[i]
        if t in "MLHV":
            cmd = t
            i += 1
            continue
        if cmd in ("M", "L"):
            x, y = float(toks[i]), float(toks[i + 1])
            i += 2
            cur = [x, y]
            out.append(f"{cmd}{ox + x * w:.2f} {oy + y * h:.2f}")
            cmd = "L" if cmd == "M" else cmd
        elif cmd == "H":
            cur[0] = float(t)
            i += 1
            out.append(f"L{ox + cur[0] * w:.2f} {oy + cur[1] * h:.2f}")
        elif cmd == "V":
            cur[1] = float(t)
            i += 1
            out.append(f"L{ox + cur[0] * w:.2f} {oy + cur[1] * h:.2f}")
    return " ".join(out)


scale_path = pts_path


def poly(pts, paint, sw, close=False, fill="none"):
    d = "M" + " L".join(f"{x:g} {y:g}" for x, y in pts) + (" Z" if close else "")
    return (f'<path d="{d}" fill="{fill}" stroke="{paint}" stroke-width="{sw}" '
            f'stroke-linecap="round" stroke-linejoin="round"/>')


# ---- bodies and styles --------------------------------------------------------------------
INK = {"mono": "#ffffff", "coloured": "#f2f2f2"}
BODY = {"coloured": "#2b2f36"}


class Ctx:
    def __init__(self, st):
        self.st = st
        self.n = 0

    def glyph(self, size, body, content, body_fill=None, ink=None):
        """body: svg shape with fill placeholder {F}; content(paint) -> svg.

        mono: body in white with the content cut out through a mask (alpha only).
        coloured: dark (or `body_fill`) body, content drawn in `ink`."""
        w, h = SIZES[size]
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" '
                f'viewBox="0 0 {w} {h}">')
        if self.st == "mono":
            self.n += 1
            m = f"m{self.n}"
            s = (f'<mask id="{m}" maskUnits="userSpaceOnUse" x="0" y="0" width="{w}" height="{h}">'
                 f'<rect width="{w}" height="{h}" fill="#fff"/>{content("#000")}</mask>'
                 f'<g mask="url(#{m})">{body.replace("{F}", "#fff")}</g>')
        else:
            s = body.replace("{F}", body_fill or BODY["coloured"]) + content(ink or INK["coloured"])
        return head + s + "</svg>\n"


def disc():
    return '<circle cx="22" cy="22" r="20" fill="{F}"/>'


def rrect(w, h, r, inset=1.5):
    return f'<rect x="{inset}" y="{inset}" width="{w - 2 * inset}" height="{h - 2 * inset}" rx="{r}" fill="{{F}}"/>'


# ---- face buttons -------------------------------------------------------------------------
FACE_COL = {
    "xbox": {"a": "#3fae4a", "b": "#d9453b", "x": "#3f7fd8", "y": "#e8b92e"},
    "deck": {"a": "#6fbf73", "b": "#e0665c", "x": "#6aa0e6", "y": "#e6c35a"},
    "generic": {"a": "#4fa86a", "b": "#c8564e", "x": "#4f86c6", "y": "#c9a64a"},
}
PS_SYM = {"a": "cross", "b": "circle", "x": "square", "y": "triangle"}
PS_COL = {"a": "#5b9bff", "b": "#ff5f6a", "x": "#f08ad0", "y": "#4fd6a0"}
# Nintendo prints its letters at the mirrored positions; the glyph shows the printed letter.
NIN_LETTER = {"a": "B", "b": "A", "x": "Y", "y": "X"}


def ps_symbol(sym, paint, sw=4.2):
    if sym == "cross":
        return poly([(14, 14), (30, 30)], paint, sw) + poly([(30, 14), (14, 30)], paint, sw)
    if sym == "circle":
        return f'<circle cx="22" cy="22" r="9" fill="none" stroke="{paint}" stroke-width="{sw}"/>'
    if sym == "square":
        return (f'<rect x="13.5" y="13.5" width="17" height="17" fill="none" stroke="{paint}" '
                f'stroke-width="{sw}" stroke-linejoin="round"/>')
    return poly([(22, 12.5), (31, 29.5), (13, 29.5)], paint, sw, close=True)


def face(ctx, fam, b):
    c = ctx.st == "coloured"
    if fam == "playstation":
        content = lambda p: ps_symbol(PS_SYM[b], p)  # noqa: E731
        if c:
            return ctx.glyph("sq", disc(), lambda _p: ps_symbol(PS_SYM[b], PS_COL[b]))
        return ctx.glyph("sq", disc(), content)
    letter = NIN_LETTER[b] if fam == "nintendo" else b.upper()
    content = lambda p: text(letter, 22, 22.5, 15, 17, 0, p, 4.4)  # noqa: E731
    body = rrect(44, 44, 9) if fam == "generic" else disc()
    if not c:
        return ctx.glyph("sq", body, content)
    if fam == "nintendo":
        return ctx.glyph("sq", body, content, body_fill="#d8d8d8", ink="#2a2a2a")
    return ctx.glyph("sq", body, content, body_fill=FACE_COL[fam][b], ink="#ffffff")


# ---- shoulders, view, menu ----------------------------------------------------------------
LABELS = {
    "xbox": {"lb": "LB", "rb": "RB", "lt": "LT", "rt": "RT"},
    "playstation": {"lb": "L1", "rb": "R1", "lt": "L2", "rt": "R2"},
    "nintendo": {"lb": "L", "rb": "R", "lt": "ZL", "rt": "ZR"},
    "deck": {"lb": "L1", "rb": "R1", "lt": "L2", "rt": "R2"},
    "generic": {"lb": "LB", "rb": "RB", "lt": "LT", "rt": "RT"},
}


def shoulder_body(fam, kind):
    if fam == "generic":
        return rrect(60, 36, 3, 1.5) if kind == "bumper" else (
            '<path d="M2 34 V10 Q2 2 10 2 H50 Q58 2 58 10 V34 Z" fill="{F}"/>')
    if kind == "bumper":
        return rrect(60, 36, 14 if fam != "nintendo" else 8, 1.5)
    # trigger: taller dome, flatter bottom
    return '<path d="M2 34 V14 Q2 2 16 2 H44 Q58 2 58 14 V34 Q58 34 44 34 H16 Q2 34 2 34 Z" fill="{F}"/>'


def shoulder(ctx, fam, k):
    label = LABELS[fam][k]
    kind = "bumper" if k in ("lb", "rb") else "trigger"
    n = len(label)
    lw, lh, gap, sw = (14, 18, 5, 4.0) if n == 2 else (16, 18, 0, 4.2)
    cy = 19 if kind == "bumper" else 20
    content = lambda p: text(label, 30, cy, lw, lh, gap, p, sw)  # noqa: E731
    return ctx.glyph("wide", shoulder_body(fam, kind), content)


def view_icon(fam, p):
    if fam == "nintendo":
        return poly([(20, 18), (40, 18)], p, 4.6)
    if fam == "playstation":
        return (f'<rect x="19" y="10" width="22" height="16" rx="4" fill="none" stroke="{p}" '
                f'stroke-width="3.6"/>')
    if fam == "generic":
        return (f'<rect x="20" y="10" width="20" height="16" rx="2" fill="none" stroke="{p}" '
                f'stroke-width="3.6"/>' + poly([(24, 18), (36, 18)], p, 3.2))
    # xbox / deck: two overlapping rectangles
    return (f'<rect x="19" y="9" width="14" height="12" rx="2" fill="none" stroke="{p}" stroke-width="3.4"/>'
            f'<rect x="27" y="15" width="14" height="12" rx="2" fill="none" stroke="{p}" stroke-width="3.4"/>')


def menu_icon(fam, p):
    if fam == "nintendo":
        return poly([(20, 18), (40, 18)], p, 4.6) + poly([(30, 8), (30, 28)], p, 4.6)
    if fam == "playstation":  # "options": long, short, long
        return (poly([(18, 9), (42, 9)], p, 4) + poly([(18, 18), (36, 18)], p, 4)
                + poly([(18, 27), (42, 27)], p, 4))
    return poly([(19, 9), (41, 9)], p, 4) + poly([(19, 18), (41, 18)], p, 4) + poly([(19, 27), (41, 27)], p, 4)


def small_body(fam):
    if fam in ("deck", "generic"):
        return rrect(60, 36, 6, 1.5)
    return rrect(60, 36, 17, 1.5)


def view(ctx, fam):
    return ctx.glyph("wide", small_body(fam), lambda p: view_icon(fam, p))


def menu(ctx, fam):
    return ctx.glyph("wide", small_body(fam), lambda p: menu_icon(fam, p))


# ---- sticks -------------------------------------------------------------------------------
def stick(ctx, fam, side, click=False):
    ch = "L" if side == "l" else "R"
    if click:
        ring = '<circle cx="22" cy="22" r="19.5" fill="none" stroke="{F}" stroke-width="3.5"/>'
        body = ring + '<circle cx="22" cy="22" r="13.5" fill="{F}"/>'
        content = lambda p: text(ch, 22, 22.3, 9, 11, 0, p, 3.4)  # noqa: E731
    else:
        body = disc()
        content = lambda p: text(ch, 22, 22.5, 15, 17, 0, p, 4.4)  # noqa: E731
    return ctx.glyph("sq", body, content)


ARROWS = {
    "up": [(22, 11), (22, 33), (12.5, 21.5), (22, 11), (31.5, 21.5)],
    "down": [(22, 33), (22, 11), (12.5, 22.5), (22, 33), (31.5, 22.5)],
    "left": [(11, 22), (33, 22), (21.5, 12.5), (11, 22), (21.5, 31.5)],
    "right": [(33, 22), (11, 22), (22.5, 12.5), (33, 22), (22.5, 31.5)],
}


def arrow(d, p, sw=4.2):
    pts = ARROWS[d]
    return poly(pts[0:2], p, sw) + poly(pts[2:5], p, sw)


# Stick directions: the stick's letter (L or R) beside a short arrow, so ls_up and rs_up differ.
# Up / down read "L↑", "R↓"; left / right keep the arrow on the side it points to ("←L", "L→").
# Drawn on the 1x pixel grid (11 x 11 px; pixel (c, r) has its centre at viewBox (4c + 2, 4r + 2))
# with 1 px strokes, so both stay crisp at 640x480 (1x). Letter and arrow are each 3 x 5 px in
# columns 2-4 and 6-8, rows 3-7, which leaves at least one solid pixel of disc around them.
# Per direction: arrow shaft, arrow head, top-left pixel of the letter box.
STICK_DIR = {
    "up": ([(7, 3), (7, 7)], [(6, 4), (7, 3), (8, 4)], (2, 3)),
    "down": ([(7, 7), (7, 3)], [(6, 6), (7, 7), (8, 6)], (2, 3)),
    "left": ([(2, 5), (4, 5)], [(4, 3), (2, 5), (4, 7)], (6, 3)),
    "right": ([(8, 5), (6, 5)], [(6, 3), (8, 5), (6, 7)], (2, 3)),
}


def px(pts):
    return [(4 * c + 2, 4 * r + 2) for c, r in pts]


def stick_letter(ch, c, r):
    """3 x 5 px pixel letter strokes (L or R) with the top-left pixel at (c, r)."""
    if ch == "L":
        return [[(c, r), (c, r + 4), (c + 2, r + 4)]]
    return [[(c, r + 4), (c, r), (c + 1, r), (c + 2, r + 1), (c + 1, r + 2), (c, r + 2)],
            [(c + 1, r + 2), (c + 2, r + 3), (c + 2, r + 4)]]


def stick_dir(ctx, side, d):
    shaft, head, (c, r) = STICK_DIR[d]

    def content(p):
        s = poly(px(shaft), p, 4) + poly(px(head), p, 4)
        return s + "".join(poly(px(st), p, 4) for st in stick_letter(side.upper(), c, r))
    return ctx.glyph("sq", disc(), content)


# ---- D-pad --------------------------------------------------------------------------------
ARMS = {
    "up": (16, 2, 12, 17), "down": (16, 25, 12, 17),
    "left": (2, 16, 17, 12), "right": (25, 16, 17, 12),
}


def dpad(ctx, fam, active):
    r = {"xbox": 3, "playstation": 5.5, "nintendo": 1.5, "deck": 3, "generic": 2}[fam]
    on = "#ffffff" if ctx.st == "mono" else "#f2f2f2"
    off = "#4a505b"
    allon = "all" in active
    centre = '<rect x="16" y="16" width="12" height="12" fill="{c}"/>'
    arm = lambda n, f: (f'<rect x="{ARMS[n][0]}" y="{ARMS[n][1]}" width="{ARMS[n][2]}" '  # noqa: E731
                        f'height="{ARMS[n][3]}" rx="{r}" fill="{f}"/>')
    names = list(ARMS)
    act = [n for n in names if allon or n in active]
    ina = [n for n in names if n not in act]
    if ctx.st == "mono":
        # inactive parts are one translucent group, so overlaps do not double up
        parts = ['<g opacity="0.4">' + centre.format(c=on) + "".join(arm(n, on) for n in ina) + "</g>"
                 if ina else centre.format(c=on)]
    else:
        parts = [centre.format(c=on if allon else off) + "".join(arm(n, off) for n in ina)]
    parts.append("".join(arm(n, on) for n in act))
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="44" height="44" viewBox="0 0 44 44">'
            + "".join(parts) + "</svg>\n")


# ---- common (family independent) ----------------------------------------------------------
def arrow_badge(ctx, d):
    return ctx.glyph("sq", disc(), lambda p: arrow(d, p))


def mark_tap(ctx):
    # a dot with a ring: "tap"
    body = '<circle cx="14" cy="14" r="12" fill="{F}"/>'
    return ctx.glyph("mark", body, lambda p: f'<circle cx="14" cy="14" r="4" fill="{p}"/>')


def mark_release(ctx):
    # an up arrow over a baseline: "let go"
    body = '<circle cx="14" cy="14" r="12" fill="{F}"/>'

    def c(p):
        return poly([(14, 19), (14, 8)], p, 3) + poly([(9.5, 12), (14, 7.5), (18.5, 12)], p, 3) \
            + poly([(8.5, 20.5), (19.5, 20.5)], p, 3)
    return ctx.glyph("mark", body, c)


def wheel_disk(ctx, up):
    """Quick save (arrow into a floppy disk) / quick load (arrow out of it): stroked line art."""
    w, h = SIZES["icon"]
    p = "#ffffff" if ctx.st == "mono" else INK["coloured"]
    sw = 7
    disk = poly([(14, 12), (82, 12), (98, 28), (98, 100), (14, 100)], p, sw, close=True)
    shutter = poly([(34, 12), (34, 36), (74, 36), (74, 12)], p, sw)
    y0, y1 = (90, 50) if up else (50, 90)
    head = -14 if up else 14
    arrow = poly([(56, y0), (56, y1)], p, sw) + \
        poly([(40, y1 - head), (56, y1), (72, y1 - head)], p, sw)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" '
            f'viewBox="0 0 {w} {h}">' + disk + shutter + arrow + "</svg>\n")


FAMILIES = ["xbox", "playstation", "nintendo", "deck", "generic"]


def build(out):
    count = 0

    def put(st, fam, gid, svg):
        nonlocal count
        d = os.path.join(out, st, fam)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, gid + ".svg"), "w", newline="\n") as f:
            f.write(svg)
        count += 1

    for st in ("mono", "coloured"):
        ctx = Ctx(st)
        for fam in FAMILIES:
            for b in "abxy":
                put(st, fam, b, face(ctx, fam, b))
            for k in ("lb", "rb", "lt", "rt"):
                put(st, fam, k, shoulder(ctx, fam, k))
            put(st, fam, "view", view(ctx, fam))
            put(st, fam, "menu", menu(ctx, fam))
            put(st, fam, "ls", stick(ctx, fam, "l"))
            put(st, fam, "rs", stick(ctx, fam, "r"))
            put(st, fam, "ls_click", stick(ctx, fam, "l", True))
            put(st, fam, "rs_click", stick(ctx, fam, "r", True))
            for d in ("up", "down", "left", "right"):
                put(st, fam, "ls_" + d, stick_dir(ctx, "l", d))
                put(st, fam, "dpad_" + d, dpad(ctx, fam, {d}))
            put(st, fam, "dpad", dpad(ctx, fam, {"all"}))
            put(st, fam, "dpad_lr", dpad(ctx, fam, {"left", "right"}))
            put(st, fam, "dpad_ud", dpad(ctx, fam, {"up", "down"}))
        for d in ("up", "down", "left", "right"):
            put(st, "common", "arrow_" + d, arrow_badge(ctx, d))
        put(st, "common", "mark_tap", mark_tap(ctx))
        put(st, "common", "mark_release", mark_release(ctx))
        put(st, "common", "wheel_quicksave", wheel_disk(ctx, False))
        put(st, "common", "wheel_quickload", wheel_disk(ctx, True))
        # RS steps (the dialogue's speech), added last so the other files keep their mask ids
        for fam in FAMILIES:
            for d in ("up", "down"):
                put(st, fam, "rs_" + d, stick_dir(ctx, "r", d))
        # RS left / right (the left-stick directions under swap_sticks), last for the same reason
        for fam in FAMILIES:
            for d in ("left", "right"):
                put(st, fam, "rs_" + d, stick_dir(ctx, "r", d))
    return count


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "data", "glyphs", "src"))
    a = ap.parse_args()
    print(build(a.out), "svg files written")
