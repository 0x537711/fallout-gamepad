#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Rasterises data/glyphs/src/**.svg into the checked-in atlas.

    tools/build_glyphs.py            write data/glyphs/atlas@{1,2,3}x.png and atlas.json
    tools/build_glyphs.py --check    regenerate in memory and fail if the files differ (CI)
    tools/build_glyphs.py --contact-sheet OUT.png   preview of every glyph (needs Pillow)

Needs `pip install resvg-py==0.5.0` (pinned; see requirements-glyphs.txt). The output is a pure
function of the SVG sources and that rasteriser: the PNGs are written by this script (filter 0,
zlib level 9), not by an imaging library.

Atlas layout: rectangles are in 1x logical pixels (UX 6.1 sizes); atlas@Nx.png is the 1x layout
scaled by exactly N, so a glyph's pixels are (x*N, y*N, w*N, h*N). Mono glyphs are white with
alpha (tint at draw time); coloured glyphs carry their own colours.
"""
import argparse
import json
import os
import re
import struct
import sys
import zlib

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
SRC = os.path.join(ROOT, "data", "glyphs", "src")
OUT = os.path.join(ROOT, "data", "glyphs")
SCALES = (1, 2, 3)
ATLAS_W = 160  # 1x pixels
GUTTER = 1  # 1x pixels around every glyph, so linear filtering never bleeds
SETS = ("mono", "coloured")
FAMILIES = ("common", "xbox", "playstation", "nintendo", "deck", "generic")


def load_sources():
    items = []
    for st in SETS:
        for fam in FAMILIES:
            d = os.path.join(SRC, st, fam)
            if not os.path.isdir(d):
                continue
            for fn in sorted(os.listdir(d)):
                if fn.endswith(".svg"):
                    svg = open(os.path.join(d, fn), encoding="utf-8").read()
                    m = re.search(r'viewBox="0 0 (\d+) (\d+)"', svg)
                    vw, vh = int(m.group(1)), int(m.group(2))
                    if vw % 4 or vh % 4:
                        sys.exit(f"{st}/{fam}/{fn}: viewBox must be a multiple of 4 (1x = viewBox/4)")
                    items.append({"set": st, "family": fam, "id": fn[:-4], "svg": svg,
                                  "w": vw // 4, "h": vh // 4})
    # same-size glyphs sit together so shelves stay tight
    items.sort(key=lambda i: (i["h"], i["w"], SETS.index(i["set"]), FAMILIES.index(i["family"]), i["id"]))
    return items


def pack(items):
    x = y = row = 0
    for it in items:
        cw, ch = it["w"] + 2 * GUTTER, it["h"] + 2 * GUTTER
        if x + cw > ATLAS_W:
            x, y, row = 0, y + row, 0
        it["x"], it["y"] = x + GUTTER, y + GUTTER
        x += cw
        row = max(row, ch)
    h = y + row
    return h


def decode_png(data):
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos, idat, ihdr = 8, b"", None
    while pos < len(data):
        n, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if typ == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif typ == b"IDAT":
            idat += body
        pos += 12 + n
    w, h, depth, ctype, _, _, interlace = ihdr
    if (depth, ctype, interlace) != (8, 6, 0):
        sys.exit(f"unexpected PNG format from the rasteriser: {ihdr}")
    raw = zlib.decompress(idat)
    bpp, stride = 4, w * 4
    out = bytearray()
    prev = bytearray(stride)
    p = 0
    for _ in range(h):
        f = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        out += line
        prev = line
    return w, h, bytes(out)


def encode_png(w, h, rgba):
    def chunk(t, b):
        c = struct.pack(">I", len(b)) + t + b
        return c + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)

    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def rasterise(svg, w, h):
    import resvg_py

    png = bytes(resvg_py.svg_to_bytes(svg_string=svg, width=w, height=h))
    return decode_png(png)


def build():
    items = load_sources()
    height = pack(items)
    files = {}
    for n in SCALES:
        W, H = ATLAS_W * n, height * n
        buf = bytearray(W * H * 4)
        for it in items:
            gw, gh = it["w"] * n, it["h"] * n
            w, h, px = rasterise(it["svg"], gw, gh)
            if (w, h) != (gw, gh):
                sys.exit(f"{it['id']}: rasteriser returned {w}x{h}, wanted {gw}x{gh}")
            ox, oy = it["x"] * n, it["y"] * n
            for r in range(gh):
                o = ((oy + r) * W + ox) * 4
                buf[o:o + gw * 4] = px[r * gw * 4:(r + 1) * gw * 4]
        files[f"atlas@{n}x.png"] = encode_png(W, H, bytes(buf))
    sets = {}
    for it in items:
        sets.setdefault(it["set"], {}).setdefault(it["family"], {})[it["id"]] = \
            [it["x"], it["y"], it["w"], it["h"]]
    lines = ['{', ' "doc": "Glyph atlas (tools/build_glyphs.py, do not edit). Rects are [x, y, w, h] in 1x logical px; '
             'atlas@Nx.png is the 1x layout scaled by N. Look a glyph up in sets.<set>.<family>, then sets.<set>.common. '
             'Mono glyphs are white with alpha (tint at draw time). Art: original, CC0.",',
             ' "version": 1,',
             f' "scales": {json.dumps(list(SCALES))},',
             f' "size": [{ATLAS_W}, {height}],',
             ' "sets": {']
    sn = []
    for st in SETS:
        fam_txt = []
        for fam in FAMILIES:
            g = sets[st][fam]
            rows = ",\n".join(f'    "{k}": {json.dumps(g[k])}' for k in sorted(g))
            fam_txt.append(f'   "{fam}": {{\n{rows}\n   }}')
        sn.append(f'  "{st}": {{\n' + ",\n".join(fam_txt) + '\n  }')
    lines.append(",\n".join(sn))
    lines += [' }', '}', '']
    files["atlas.json"] = "\n".join(lines).encode()
    return files, items


def contact_sheet(items, out):
    from PIL import Image, ImageDraw

    S = 5
    fams = [f for f in FAMILIES if f != "common"]
    order = ["a", "b", "x", "y", "lb", "rb", "lt", "rt", "view", "menu", "ls", "rs", "ls_click",
             "rs_click", "ls_up", "ls_down", "ls_left", "ls_right", "rs_up", "rs_down", "dpad", "dpad_up",
             "dpad_down", "dpad_left", "dpad_right", "dpad_lr", "dpad_ud"]
    by = {(i["set"], i["family"], i["id"]): i for i in items}
    cell, lab = 14 * S, 90
    rows = [(st, fam) for fam in fams for st in SETS] + [(st, "common") for st in SETS]
    W = lab + cell * (len(order) + 2)
    img = Image.new("RGBA", (W, (cell) * len(rows) + 24), (26, 28, 24, 255))
    dr = ImageDraw.Draw(img)
    for c, gid in enumerate(order):
        dr.text((lab + c * cell + 2, 6), gid, fill=(180, 180, 180, 255))
    tint = (0x7a, 0xd0, 0x48)
    for r, (st, fam) in enumerate(rows):
        y0 = 24 + r * cell
        dr.text((6, y0 + cell // 2 - 5), f"{fam} {st}", fill=(220, 220, 220, 255))
        ids = order if fam != "common" else ["arrow_up", "arrow_down", "arrow_left", "arrow_right",
                                              "mark_tap", "mark_release"]
        for c, gid in enumerate(ids):
            it = by.get((st, fam, gid))
            if not it:
                continue
            w, h, px = rasterise(it["svg"], it["w"] * S, it["h"] * S)
            g = Image.frombytes("RGBA", (w, h), px)
            if st == "mono":
                # tint like the overlay does: colour from the tint, alpha from the glyph
                a = g.getchannel("A")
                g = Image.new("RGBA", (w, h), tint + (255,))
                g.putalpha(a)
            # 1 px dark rim, as the overlay draws it (here a dilated alpha silhouette)
            rim = Image.new("RGBA", (w + 2 * S // 2 * 2, h + 2 * S // 2 * 2), (0, 0, 0, 0))
            x = lab + c * cell + (cell - w) // 2
            y = y0 + (cell - h) // 2
            img.alpha_composite(g, (x, y))
    img.convert("RGB").save(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--contact-sheet")
    a = ap.parse_args()
    try:
        import resvg_py  # noqa: F401
    except ImportError:
        print("resvg-py is not installed (pip install -r tools/requirements-glyphs.txt)", file=sys.stderr)
        return 77 if a.check else 1
    files, items = build()
    if a.contact_sheet:
        os.makedirs(os.path.dirname(os.path.abspath(a.contact_sheet)), exist_ok=True)
        contact_sheet(items, a.contact_sheet)
        print("wrote", a.contact_sheet)
        return 0
    bad = 0
    for name, data in files.items():
        path = os.path.join(OUT, name)
        if a.check:
            cur = open(path, "rb").read() if os.path.exists(path) else None
            if cur != data:
                print(f"DIFF: {name} differs from a fresh build", file=sys.stderr)
                bad += 1
        else:
            with open(path, "wb") as f:
                f.write(data)
            print(f"wrote {name} ({len(data)} bytes)")
    if a.check:
        print("glyph atlas up to date" if not bad else "run tools/build_glyphs.py and commit the result")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
